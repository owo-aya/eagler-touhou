#include "core/thread.h"

#include <cstdlib>
#include <windows.h>

// 线程管理器（原版 DAT_004cf294，malloc 0x58）。两个升序链表：
//   A 队列（+0x14/+0x18）：主循环每帧执行，游戏逻辑线程。
//   B 队列（+0x3c/+0x40）：呈现分支执行，渲染/后台线程。
struct ThreadManager {
    Thread* logic_head;
    Thread* render_head;
    Thread* next; // 原版+0x50；回调摘掉下一个任务时同步推进。
    int32_t special;
};

static ThreadManager g_tm;
static CRITICAL_SECTION g_lock;
static uint8_t g_lock_depth;
static void lock_tasks() { EnterCriticalSection(&g_lock); ++g_lock_depth; }
static void unlock_tasks() { LeaveCriticalSection(&g_lock); --g_lock_depth; }

static void link_sorted(Thread** head, Thread* t) {
    Thread* prev = nullptr;
    Thread* cur = *head;
    while (cur && cur->priority < t->priority) {
        prev = cur;
        cur = cur->next;
    }
    t->prev = prev;
    t->next = cur;
    if (prev) {
        prev->next = t;
    } else {
        *head = t;
    }
    if (cur) {
        cur->prev = t;
    }
}

static void unlink(Thread** head, Thread* t) {
    if (g_tm.next == t) {
        g_tm.next = t->next;
    }
    if (t->prev) {
        t->prev->next = t->next;
    } else {
        *head = t->next;
    }
    if (t->next) {
        t->next->prev = t->prev;
    }
    t->prev = nullptr;
    t->next = nullptr;
}

Thread* thread_create(ThreadStatus (*step)(void* ctx)) {
    Thread* t = static_cast<Thread*>(std::malloc(sizeof(Thread)));
    t->priority = 0;
    t->flags = 3;  // Native creation followed by ordinary caller enable.
    t->step = step;
    t->on_enqueue = nullptr;
    t->on_paused = nullptr;
    t->self = t;
    t->next = nullptr;
    t->prev = nullptr;
    t->ctx = nullptr;
    return t;
}

void thread_destroy(Thread* t) {
    std::free(t);
}

void thread_set_priority(Thread* t, int32_t priority) {
    t->priority = priority;
}

void thread_set_ctx(Thread* t, void* ctx) {
    t->ctx = ctx;
}

void thread_set_enabled(Thread* t, bool enabled) {
    if (enabled) {
        t->flags |= 2;
    } else {
        t->flags &= ~2u;
    }
}

void thread_set_on_enqueue(Thread* t, void (*fn)(void)) {
    t->on_enqueue = fn;
}

void thread_enqueue_logic(Thread* t) {
    if (t->on_enqueue) {
        t->on_enqueue();
        t->on_enqueue = nullptr;
    }
    lock_tasks();
    link_sorted(&g_tm.logic_head, t);
    unlock_tasks();
}

void thread_enqueue_render(Thread* t) {
    if (t->on_enqueue) {
        t->on_enqueue();
        t->on_enqueue = nullptr;
    }
    lock_tasks();
    link_sorted(&g_tm.render_head, t);
    unlock_tasks();
}

int32_t thread_run_logic() {
    lock_tasks();
    int32_t executed = 0;
    Thread* t = g_tm.logic_head;
    while (t) {
        g_tm.next = t->next;
        const bool has_step = t->step != nullptr;
        if (has_step && (t->flags & 2)) {
            ThreadStatus result;
            for (;;) {
                if (g_tm.special != 0) {
                    if (t->on_paused) t->on_paused(t->ctx);
                    result = THREAD_CONTINUE;
                    break;
                }
                unlock_tasks();
                result = t->step(t->ctx);
                lock_tasks();
                // 40137f re-enters the same task after return 2 while enabled.
                if (result != THREAD_SPECIAL || !(t->flags & 2)) break;
            }
            switch (result) {
            case THREAD_DONE:
                unlink(&g_tm.logic_head, t);
                t->step = nullptr;
                if (t->flags & 1) std::free(t);
                break;
            case THREAD_QUIT: unlock_tasks(); return 1;
            case THREAD_STOP_ZERO:
            case THREAD_STOP_ZERO2: unlock_tasks(); return 0;
            case THREAD_STOP_NEG: unlock_tasks(); return -1;
            case THREAD_RESCAN: t = g_tm.logic_head; executed = 0; continue;
            case THREAD_PAUSED: if (t->on_paused) t->on_paused(t->ctx); break;
            default: break;
            }
        }
        if (has_step) ++executed;
        t = g_tm.next;
    }
    unlock_tasks();
    return executed;
}

int32_t thread_run_render() {
    lock_tasks();
    int32_t count = 0;
    Thread* t = g_tm.render_head;
    while (t) {
        g_tm.next = t->next;
        const bool has_step = t->step != nullptr;
        if (has_step && (t->flags & 2)) {
            ThreadStatus result;
            do {
                unlock_tasks();
                result = t->step(t->ctx);
                lock_tasks();
            } while (result == THREAD_SPECIAL && (t->flags & 2));
            switch (result) {
            case THREAD_DONE:
                unlink(&g_tm.render_head, t);
                t->step = nullptr;
                if (t->flags & 1) std::free(t);
                break;
            case THREAD_QUIT: unlock_tasks(); return 1;
            case THREAD_STOP_ZERO: unlock_tasks(); return 0;
            case THREAD_STOP_NEG: unlock_tasks(); return -1;
            default: break;
            }
        }
        if (has_step) ++count;
        t = g_tm.next;
    }
    unlock_tasks();
    return count;
}

void thread_remove(Thread* t) {
    if (t == nullptr) return; // 4015a0 accepts an empty task handle.
    lock_tasks();
    Thread** head = &g_tm.logic_head;
    Thread* current = g_tm.logic_head;
    while (current != nullptr && current != t) {
        current = current->next;
    }
    if (current == nullptr) {
        head = &g_tm.render_head;
        current = g_tm.render_head;
        while (current != nullptr && current != t) current = current->next;
    }
    if (current == nullptr) { unlock_tasks(); return; }
    unlink(head, t);
    t->step = nullptr;
    if (t->flags & 1) {
        std::free(t);
    }
    unlock_tasks();
}

void thread_manager_init() {
    InitializeCriticalSection(&g_lock);
    g_lock_depth = 0;
    g_tm.logic_head = nullptr;
    g_tm.render_head = nullptr;
    g_tm.next = nullptr;
    g_tm.special = 0;
}

void thread_manager_set_special(int32_t on) {
    g_tm.special = on;
}

void thread_manager_shutdown() {
    while (g_tm.logic_head) thread_remove(g_tm.logic_head);
    while (g_tm.render_head) thread_remove(g_tm.render_head);
    DeleteCriticalSection(&g_lock);
}
