#include "presentation/ending.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>
#include <process.h>

#include "core/app.h"
#include "core/game_session.h"
#include "core/input.h"
#include "core/thread.h"
#include "gameplay/score_data.h"
#include "platform/gfx.h"
#include "presentation/anm.h"
#include "presentation/sound.h"
#include "presentation/text.h"
#include "resources/dat.h"
#include "stage/session.h"
#include "stage/stage.h"

namespace {
struct Ending {
    AppWorker worker;
    volatile bool loading;
    int loading_slot;
    const char* loading_name;
    Thread* logic;
    Thread* render;
    uint8_t* file;
    const uint8_t* cursor;
    AnmVm* words[5];
    AnmVm* pictures[16];
    AnmResource* resources[4];
    int line;
    int frame;
    float time;
    float wait;
    int iterations;
    uint32_t color;
    bool first_ending;
    bool first_staff;
    bool viewing;
    bool finished;
    bool staff;
};
// 42be70 creates a separate 0x40-byte ScreenEffect for each opcode 13/14.
struct EndingFade {
    Thread* logic;
    Thread* render;
    EndingFade* previous;
    EndingFade* next;
    bool fade_out;
    int duration;
    int frame;
    float time;
    uint32_t alpha;
};
Ending* g_ending;
EndingFade* g_fades;
volatile bool g_stop_fades;
ThreadStatus update_fade(void* context);
ThreadStatus draw_fade(void* context);

void delete_fade(EndingFade* fade) {
    if (fade->previous) fade->previous->next = fade->next;
    else g_fades = fade->next;
    if (fade->next) fade->next->previous = fade->previous;
    delete fade;
}

void finish_fade(void* context) {
    auto* fade = static_cast<EndingFade*>(context);
    thread_remove(fade->logic);
    thread_remove(fade->render);
    delete_fade(fade);
}

void load_message(Ending* ending, const char* name) {
    size_t size;
    auto* file = static_cast<uint8_t*>(dat_read(name, &size));
    std::free(ending->file);
    ending->file = file;
    ending->cursor = ending->file + *reinterpret_cast<const uint32_t*>(ending->file + 4);
    ending->frame = 0;
    ending->time = ending->wait = 0;
    ending->line = 0;
    ending->color = 0xffffff;
}

AnmVm* create_vm(AnmResource* resource, int script, AnmVm** owner) {
    anm_lock();
    AnmVm* vm = anm_vm_alloc(resource);
    anm_vm_bind_script(vm, resource, script);
    vm->flags3 |= 0x1000u;
    vm->extra_x = vm->extra_y = vm->extra_z = 0.0f;
    vm->rot_z = 0.0f;
    anm_vm_update_self(vm);
    anm_queue_add(vm);
    anm_unlock();
    *owner = vm;
    anm_manage_vm(vm, owner);
    return vm;
}

void retire_vm(AnmVm* vm) {
    if (vm == nullptr) return;
    anm_vm_delete(vm);
    anm_manage_vm(vm, nullptr);
}

// 4419f0: rolling XOR, with underscores replaced only outside SJIS pairs.
void decode_line(const uint8_t* input, char* output) {
    uint8_t key = 0x77;
    uint8_t step = 7;
    int length = 0;
    do {
        output[length] = static_cast<char>(input[length] ^ key);
        key += step;
        step += 0x10;
    } while (output[length++] != 0);
    for (int i = 0; output[i] != 0; ++i) {
        const uint8_t c = static_cast<uint8_t>(output[i]);
        if ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc)) ++i;
        else if (c == '_') output[i] = ' ';
    }
}

// 42be70: return true only when the script itself ends.
unsigned __stdcall load_picture_resource(void* context) {
    auto* ending = static_cast<Ending*>(context);
    ending->resources[ending->loading_slot] = anm_get(20 + ending->loading_slot, ending->loading_name);
    ending->loading = false;
    text_loading_stop();
    ending->worker.working = 0;
    ending->worker.done = 1;
    return 0;
}

bool execute_message(Ending* ending) {
    if (ending->loading) return false; // 42be70 +74 mask 4 blocks interpretation.
    const float speed = stage::g_speed_scale;
    const bool unit_speed = speed > 0.99f && speed < 1.01f;
    for (;;) {
        const uint8_t* instruction = ending->cursor;
        const int time = *reinterpret_cast<const uint16_t*>(instruction);
        if (ending->frame < time) {
            ending->time += unit_speed ? 1.0f : speed;
            ending->frame = unit_speed ? ending->frame + 1 : static_cast<int>(ending->time);
            return false;
        }
        const int opcode = instruction[2];
        const uint8_t* payload = instruction + 4;
        const auto* args = reinterpret_cast<const int32_t*>(payload);
        const uint8_t* next = payload + instruction[3];
        switch (opcode) {
        case 0:
            return true;
        case 3: {
            if (ending->line == 0) {
                for (AnmVm* word : ending->words) {
                    text_write_texture(word, 0xffffff, 0, 0, 0, 0, " ");
                    anm_set_label(word, 3);
                }
            }
            char text[256];
            decode_line(payload, text);
            AnmVm* word = ending->words[ending->line];
            text_write_texture(word, ending->color, 0, 0, 0, 0, text);
            anm_set_label(word, 2);
            if (++ending->line == 5) ending->line = 0;
            break;
        }
        case 4:
            for (AnmVm* word : ending->words) anm_set_label(word, 3);
            break;
        case 5:
        case 6: {
            if (static_cast<int>(ending->wait) < 1) ending->wait = static_cast<float>(args[0]);
            ending->wait -= unit_speed ? 1.0f : speed;
            if (opcode == 5 && args[0] < 0) ending->wait = 999;
            const InputState& input = input_state();
            const bool pressed = (input.pressed & (ACTION_SHOT | ACTION_MENU_OK)) != 0;
            if (!pressed && static_cast<int>(ending->wait) > 0) {
                const bool held_skip = (input.held & 0x200) != 0 ||
                    ((input.held & ACTION_SHOT) != 0 && input.extra[0] >= 20);
                if (ending->first_ending || !held_skip || static_cast<int>(ending->wait) % 6 != 0)
                    return false;
            } else sound_play_se(0);
            ending->wait = 0;
            if (opcode == 6) {
                ending->line = 0;
                ending_set_fade_stop(false); // 42c2ae
            }
            break;
        }
        case 7: {
            const int slot = args[0];
            text_loading_start(480, 392);
            anm_release_resource(20 + slot);
            ending->loading = true;
            ending->loading_slot = slot;
            ending->loading_name = reinterpret_cast<const char*>(payload + 4);
            app_join_worker(ending->worker);
            ending->worker.entry = load_picture_resource;
            ending->worker.working = 1;
            ending->worker.done = 0;
            ending->worker.handle = reinterpret_cast<void*>(_beginthreadex(nullptr, 0,
                load_picture_resource, ending, 0, &ending->worker.id));
            ending->cursor = next;
            // 42cb10 resumes the interpreter after the resource-loader step.
            return false;
        }
        case 8:
        case 15:
        case 16:
        case 17:
            if (opcode == 8 || static_cast<int>(session().difficulty) == opcode - 14) {
                retire_vm(ending->pictures[args[0]]);
                create_vm(ending->resources[args[1]], args[2], &ending->pictures[args[0]]);
            }
            break;
        case 9:
            ending->color = static_cast<uint32_t>(args[0]);
            break;
        case 10:
            // Original scripts name bgm/th18_15 (ending) or bgm/th18_16 (staff).
            bgm_play(std::strcmp(reinterpret_cast<const char*>(payload), "bgm/th18_15") == 0 ? 13 : 14);
            break;
        case 11:
            bgm_fade(speed != 0.0f && speed <= 1.0f ? 3.0f / speed : 3.0f);
            break;
        case 12: {
            if (ending->viewing) return true;
            for (AnmVm* word : ending->words) retire_vm(word);
            char name[20];
            const int difficulty = static_cast<int>(session().difficulty);
            std::sprintf(name, "staff%d.msg", difficulty >= 1 && difficulty <= 3 ? difficulty + 1 : 1);
            load_message(ending, name);
            // 42c7a2 clears the interpreter, including its completed worker's
            // handle. Slot 20 stays loaded until staff's opcode 7.
            ending->worker = AppWorker{};
            ending->loading_name = nullptr;
            ending->loading_slot = 0;
            for (AnmVm* picture : ending->pictures)
                if (picture != nullptr) anm_manage_vm(picture, nullptr);
            for (auto*& resource : ending->resources) resource = nullptr;
            ending->staff = true;
            continue;
        }
        case 13:
        case 14:
            ending_start_fade(args[0], opcode == 14, 0x5b);
            break;
        }
        ending->cursor = next;
    }
}

ThreadStatus update(void* context) {
    auto* ending = static_cast<Ending*>(context);
    if (execute_message(ending)) {
        ending->finished = true;
        if (!ending->viewing) {
            app_context()->next_state = (app_context()->runtime_flags & 0x800u) != 0 ? 2 : 0x10;
            return THREAD_CONTINUE;
        }
    }
    ++ending->iterations;
    const InputState& input = input_state();
    const bool skipping = (input.held & 0x200) != 0 ||
        ((input.held & ACTION_SHOT) != 0 && input.extra[0] >= 20);
    return ending->staff && !ending->loading && !ending->first_staff &&
        skipping && ending->iterations % 12 != 0 ? THREAD_RESCAN : THREAD_CONTINUE;
}

ThreadStatus update_fade(void* context) {
    if (g_stop_fades) return THREAD_PAUSED;
    auto* fade = static_cast<EndingFade*>(context);
    const int duration = fade->duration;
    if (duration != 0) {
        const float progress = fade->time * 255.0f / duration;
        fade->alpha = fade->fade_out ?
            (fade->frame >= duration ? 255u : static_cast<uint32_t>(progress)) :
            (fade->time >= duration ? 0u : static_cast<uint32_t>(255.0f - progress));
    }
    if (fade->frame >= duration + (fade->fade_out ? 2 : 0))
        return THREAD_PAUSED;
    if (!fade->fade_out || stage_session() == nullptr || (stage_session_flags() & 5u) == 0) {
        const float speed = stage::g_speed_scale;
        const bool unit_speed = speed > 0.99f && speed < 1.01f;
        fade->time += unit_speed ? 1.0f : speed;
        fade->frame = unit_speed ? fade->frame + 1 : static_cast<int>(fade->time);
    }
    return THREAD_CONTINUE;
}

ThreadStatus draw_fade(void* context) {
    const auto* fade = static_cast<const EndingFade*>(context);
    gfx_select_camera(2);
    IDirect3DDevice9* device = gfx_device();
    struct Vertex { float x, y, z, rhw; uint32_t color; };
    const uint32_t color = fade->alpha << 24;
    const float width = 640*gfx_render_scale(), height = 480*gfx_render_scale();
    const Vertex vertices[] = {{0,0,0,1,color}, {width,0,0,1,color},
                              {0,height,0,1,color}, {width,height,0,1,color}};
    device->SetTexture(0, nullptr);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
    device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex));
    anm_manager()->cached_sprite=nullptr; // 4754e0, shared by the native fade callbacks.
    return THREAD_CONTINUE;
}
} // namespace

void ending_create(int ending_index, bool viewing) {
    auto* ending = new Ending{};
    g_ending = ending;
    ending->viewing = viewing;
    ending->logic = thread_create(update);
    thread_set_ctx(ending->logic, ending);
    thread_set_priority(ending->logic, 0x24);
    thread_enqueue_logic(ending->logic);
    // 42b650: 42bc50 is the Ending controller's empty B49.
    ending->render = thread_create([](void*) {return THREAD_CONTINUE;});
    thread_set_ctx(ending->render, ending);
    thread_set_priority(ending->render, 0x49);
    thread_enqueue_render(ending->render);
    text_loading_start(480, 392);

    uint8_t* state = score_data().state;
    if (!viewing) {
        ending->first_ending = state[0x16 + ending_index] == 0;
        ending->first_staff = state[0x22] == 0;
        const int difficulty = static_cast<int>(session().difficulty);
        state[0x16 + ending_index] |= static_cast<uint8_t>(difficulty >= 1 && difficulty <= 3 ?
            (1u << difficulty) | 1u : 1u);
        if (ending_index < 8) state[0x22] = 1;
    }
    char name[16];
    std::sprintf(name, "e%02d.msg", ending_index + 1);
    load_message(ending, name);
    AnmResource* text = anm_get(0, "text.anm");
    for (int i = 0; i < 5; ++i) {
        AnmVm* word = create_vm(text, 53 + i, &ending->words[i]);
        auto* raw = reinterpret_cast<uint8_t*>(word);
        raw[0x530] = raw[0x531] = 0x10;
        word->flags3 &= ~0x4000u;
    }
}

void ending_destroy() {
    Ending* ending = g_ending;
    thread_remove(ending->logic);
    thread_remove(ending->render);
    app_join_worker(ending->worker);
    for (AnmVm* word : ending->words) retire_vm(word);
    for (AnmVm* picture : ending->pictures)
        if (picture != nullptr) anm_manage_vm(picture, nullptr);
    for (int slot = 0; slot < 4; ++slot)
        anm_release_resource(20 + slot);
    std::free(ending->file);
    g_ending = nullptr;
    ending_set_fade_stop(false);
    delete ending;
}

void ending_start_fade(int duration, bool fade_out, int render_priority) {
    auto* fade = new EndingFade{};
    fade->next = g_fades;
    if (g_fades) g_fades->previous = fade;
    g_fades = fade;
    fade->fade_out = fade_out;
    fade->duration = duration;
    fade->logic = thread_create(update_fade);
    thread_set_ctx(fade->logic, fade);
    thread_set_priority(fade->logic, 0x14);
    thread_enqueue_logic(fade->logic);
    fade->render = thread_create(draw_fade);
    thread_set_ctx(fade->render, fade);
    thread_set_priority(fade->render, render_priority);
    thread_enqueue_render(fade->render);
    fade->logic->on_paused = finish_fade; // 476040 removes both tasks.
}

void ending_set_fade_stop(bool stop) { g_stop_fades = stop; }

void ending_finish_fade_shutdown() {
    while (g_fades) {
        finish_fade(g_fades);
    }
}

bool ending_active() {return g_ending!=nullptr;}
bool ending_finished() {return g_ending->finished;}
