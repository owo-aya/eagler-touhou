#include "gameplay/shop.h"

#include <algorithm>
#ifdef _WIN32
#include <intrin.h>
#include "dev/compare.h"
#endif

#include "cards/card_info.h"
#include "cards/card_manager.h"
#include "cards/card_menu.h"
#include "cards/card_profile.h"
#include "core/game_session.h"
#include "core/app.h"
#include "core/input.h"
#include "core/rng.h"
#include "core/thread.h"
#include "player/player.h"
#include "presentation/anm.h"
#include "presentation/sound.h"
#include "presentation/trophy.h"
#include "presentation/text.h"
#include "replay/replay.h"
#include "stage/session.h"
#include "stage/stage.h"

const int32_t g_card_price[14] = {
    0, 50, 80, 100, 100, 140, 180, 200, 240, 280, 300, 350, 400, 450
};

struct Shop {
    int stage;
    int state;
    int timer;
    float time;
    Thread* render_task;
    int count;
    int selected;
    int answer;
    bool blank;
    const CardInfo* goods[56];
    AnmResource* cards;
    AnmResource* menu;
    AnmResource* text;
    AnmVm* heading;
    AnmVm* preview[256];
    AnmVm* new_mark[56];
};

namespace {

uint32_t shop_random()
{
#ifdef _WIN32
    compare_visual_rng(2, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress())), 32);
#endif
    Rng& random = card_rng();
    const uint32_t a = ((random.state ^ 0x9630u) + 0x9aadu) & 0xffffu;
    const uint32_t b = ((((a >> 14) + a * 4) ^ 0x9630u) + 0x9aadu) & 0xffffu;
    random.state = static_cast<uint16_t>(((b >> 14) + b * 4) & 0xffffu);
    random.counter += 2;
    return (a << 16) | b;
}

// 00416e10 returns 0 (absent), 1 (random/common), or 2 (stage's fixed card).
int availability(const CardInfo& info, int stage)
{
    switch (info.stage_rule) {
    case 0: return 1;
    case 1: case 2: case 3: case 4: case 5:
        return stage == info.stage_rule ? 2 : card_profile_unlocked(static_cast<CardId>(info.id));
    case 6:
        return stage == 1 || stage == 2 || shop_random() % 5 == 0;
    case 7:
        return (stage >= 1 && stage <= 3) || shop_random() % 5 == 0;
    case 8:
        return (stage >= 2 && stage <= 4) || shop_random() % 5 == 0;
    case 9:
        return (stage >= 3 && stage <= 5) || shop_random() % 5 == 0;
    case 10:
        return stage == 4 || stage == 5 || shop_random() % 5 == 0;
    case 11:
        return stage >= 1 && stage <= 5 && card_profile_unlocked(static_cast<CardId>(info.id));
    case 12:
        return card_profile_unlocked(static_cast<CardId>(info.id));
    }
    return 0;
}

void pick_random(Shop* shop, int min_tier, int max_tier)
{
    const CardInfo* candidates[560];
    int count = 0;
    for (int id = 0; id < 56; ++id) {
        const CardInfo& info = g_card_info[id];
        if (card_manager_acquired(static_cast<CardId>(id)) && info.unk_1c == 0)
            continue;
        // The availability call precedes price/weight filters in 00416f50.
        if (availability(info, shop->stage) != 1 || info.tier < min_tier ||
            info.tier > max_tier || info.weight == 0 || info.weight == 6)
            continue;
        int index = 0;
        while (index < shop->count && shop->goods[index]->id != id)
            ++index;
        if (index < shop->count)
            continue;
        const int weight = info.weight + (card_profile_unlocked(static_cast<CardId>(id)) ? 0 : 5);
        for (int n = 0; n < weight; ++n)
            candidates[count++] = &info;
    }
    if (count != 0)
        shop->goods[shop->count++] = candidates[shop_random() % count];
}

void build_goods(Shop* shop)
{
    const int tiers[3][2] = {{10, 14}, {7, 9}, {1, 6}};
    for (const auto& tier : tiers) {
        pick_random(shop, tier[0], tier[1]);
        if (card_manager_owned(Maneki))
            pick_random(shop, 1, 14);
    }
    // 004171b0 scans all card IDs twice: common zero-weight cards, then fixed cards.
    for (int pass = 1; pass <= 2; ++pass) {
        for (int id = 0; id < 56; ++id) {
            const CardInfo& info = g_card_info[id];
            if (card_manager_acquired(static_cast<CardId>(id)) && info.unk_1c == 0)
                continue;
            if (availability(info, shop->stage) == pass && (pass == 2 || info.weight == 0))
                shop->goods[shop->count++] = &info;
        }
    }
    shop->blank = card_manager_owned(Blank);
}

AnmVm* create_vm(AnmVm*& owner, AnmResource* resource, int script, float x, float y, uint32_t queue = 0)
{
    AnmVm* vm = anm_vm_alloc(resource);
    vm->extra_x = x;
    vm->extra_y = y;
    vm->node_flags = queue;
    anm_vm_bind_script(vm, resource, script);
    vm->flags3 |= 0x1000u;
    anm_vm_update(vm);
    anm_queue_add(vm);
    if (queue & 4u) vm->flags3 &= ~0x30000u;
    anm_manage_vm(vm, &owner);
    return vm;
}

void set_state(Shop* shop, int state)
{
    shop->state = state;
    shop->timer = 0;
    shop->time = 0.0f;
}

void show_words(Shop* shop, bool visible)
{
    card_description_visible(static_cast<CardId>(shop->goods[shop->selected]->id), visible);
}

void describe(Shop* shop)
{
    card_description_update(static_cast<CardId>(shop->goods[shop->selected]->id),
                            448.0f, 172.0f, true, true);
}

void show_goods(Shop* shop)
{
    for (int i = 0; i < shop->count; ++i) {
        const CardInfo& info = *shop->goods[i];
        if (!card_profile_unlocked(static_cast<CardId>(info.id)))
            create_vm(shop->new_mark[i], shop->menu, 14, 448.0f, 312.0f);
        create_vm(shop->preview[i], shop->cards, 13, 448.0f, 312.0f, 6);
        anm_vm_update(shop->preview[i]); // 004091a0's extra tick before assigning the card sprite.
        anm_set_sprite(shop->preview[i], shop->cards, info.text_name);
        if (g_status.money < card_price(info.tier))
            anm_interrupt(shop->preview[i], 3);
    }
    const int selected = shop->selected;
    if (selected + 1 < shop->count)
        anm_set_label(shop->preview[selected + 1], 21);
    anm_set_label(shop->preview[selected], 20);
    if (selected > 0)
        anm_set_label(shop->preview[selected - 1], 19);
    if (!shop->blank) {
        card_description_create(shop->text, shop->menu, 448.0f, 172.0f, true);
        describe(shop);
    }
}

void move_selection(Shop* shop, int direction, int previous)
{
    const int current = std::clamp(shop->selected + direction, 0, shop->count - 1);
    shop->selected = current;
    // Both directions compare with the selection at the start of this frame.
    if (current == previous)
        return;
    if (direction > 0) {
        if (current + 1 < shop->count) anm_set_label(shop->preview[current + 1], 17);
        anm_set_label(shop->preview[current], 15);
        if (current > 0) anm_set_label(shop->preview[current - 1], 11);
        if (current > 1) anm_set_label(shop->preview[current - 2], 13);
    } else {
        if (current > 0) anm_set_label(shop->preview[current - 1], 18);
        anm_set_label(shop->preview[current], 16);
        if (current + 1 < shop->count) anm_set_label(shop->preview[current + 1], 12);
        if (current + 2 < shop->count) anm_set_label(shop->preview[current + 2], 14);
    }
}

void buy(Shop* shop)
{
    sound_play_se(7);
    set_state(shop, 5);
    anm_set_label(anm_find_child(shop->heading, 6), 6);
    const CardInfo& info = *shop->goods[shop->selected];
    // 00417cc0 applies acquisition before pricing: YAMAWARO discounts itself.
    card_manager_acquire(static_cast<CardId>(info.id), CardAdd_CheckEquip);
    // 418441 records a real purchase after acquisition, before its price is read.
    if (card_profile_mark_acquired(static_cast<CardId>(info.id)))
        trophy_notify(static_cast<CardId>(info.id));
    const int price = card_price(info.tier);
    if (price <= g_status.money)
        g_status.money -= price;
    else {
        if (status_sub_power(&g_status, price - g_status.money))
            player_refresh_power_options();
        g_status.money = 0;
    }
}

void draw_prices(Shop* shop)
{
    if (stage_session_flags() & 0x10u) return;
    if (shop->state != 2 && shop->state != 6 && shop->state != 7 && shop->state != 8)
        return;
    static const uint32_t colors[14] = {
        0xffffffff, 0xfff0a080, 0xfff0a080, 0xfff0a080, 0xffffb000, 0xffffb000,
        0xffffb000, 0xffffd000, 0xffffd000, 0xffffd000, 0xffffff50, 0xffffff50,
        0xffffff50, 0xffffff50
    };
    text_set_life(0);
    text_set_size(1.0f, 1.0f);
    text_set_style(6);
    text_set_alignment(0, 1);
    text_set_color(0xffd0d0d0);
    text_set_secondary_color(0xff000000);
    // 00418990 -> 00419b90: native 640 positions in the port's 1280 canvas.
    const TextPos money_pos{448.0f, 118.0f, 0.0f};
    text_draw_fmt(text_manager(), &money_pos, "Money %d  (+%d)", g_status.money, g_status.power - 100);
    const int tier = shop->goods[shop->selected]->tier;
    const int price = card_price(tier);
    text_set_color(g_status.money < price ? 0xff606060 : colors[tier]);
    const TextPos price_pos{448.0f, 444.0f, 0.0f};
    text_draw_fmt(text_manager(), &price_pos, "Cost %d", price);
    text_set_color(0xffffffff);
    text_set_style(0);
    text_set_alignment(1, 1);
}

ThreadStatus render(void* context)
{
    draw_prices(static_cast<Shop*>(context));
    return THREAD_CONTINUE;
}

void sync_new_marks(Shop* shop)
{
    for (int i = 0; i < shop->count; ++i) {
        if (shop->new_mark[i]) {
            AnmVm* mark = shop->new_mark[i];
            AnmVm* card = shop->preview[i];
            mark->extra_x = card->pos_x + card->extra_x + (card->scale_x - 1.0f) * mark->pos_x;
            mark->extra_y = card->pos_y + card->extra_y + (card->scale_x - 1.0f) * mark->pos_y;
            mark->rot_z = card->rot_z - 0.34906584f;
            mark->scale_x = card->scale_x;
            mark->scale_y = card->scale_y;
            mark->flags2 |= 0xcu;
            if (i < shop->selected - 1 || i > shop->selected + 1) {
                mark->extra_x = -900.0f;
                mark->extra_y = 900.0f;
            }
        }
    }
}

} // namespace

int32_t card_price(int32_t tier)
{
    const int price = g_card_price[tier];
    return card_manager_owned(Yamawaro) ? price * 5 / 10 : price;
}

Shop* shop_create(int stage)
{
    Shop* shop = new Shop{};
    shop->stage = stage;
    shop->cards = anm_get(0x1f, "abcard.anm");
    shop->menu = anm_get(0x20, "abmenu.anm");
    shop->text = anm_get(0, "text.anm");
    build_goods(shop);
    shop->render_task = thread_create(render);
    shop->render_task->flags |= 2;
    thread_set_ctx(shop->render_task, shop);
    thread_set_priority(shop->render_task, 0x51);
    thread_enqueue_render(shop->render_task);
    return shop;
}

void shop_set_paused(Shop* shop, bool paused)
{
    if (paused) {
        // 4587e7..4588dd: preserve the shop owner, goods and selection.
        anm_vm_retire(shop->heading);
        for (int i = 0; i < shop->count; ++i) {
            anm_vm_retire(shop->preview[i]);
            anm_vm_retire(shop->new_mark[i]);
        }
        card_description_clear();
    } else {
        set_state(shop, 0); // 00458e40: replay the entrance with the existing goods.
    }
}

bool shop_update(Shop* shop)
{
    const bool practice = session().mode == GameMode::Practice ||
        session().mode == GameMode::SpellPractice ||
        (replay_mode() == ReplayMode::Playback && (replay_info().mode_flags & 3u) != 0);
    // 00417cc0 bypasses the menu at timer 30; replay restores the saved purchase
    // state in the caller's leave-shop path (00417880), not from shopping inputs.
    if (shop->timer == 30 &&
        (session().mode == GameMode::Replay || practice || app_context()->extra_ending_view >= 0))
        return true;
    // 00417cc0: a completed purchase exits immediately on pause; other states
    // wait without advancing the timer, animation, prices or shopping input.
    if ((stage_session_flags() & 0x10u) != 0)
        return shop->state == 4 || shop->state == 5 || shop->state == 9;
    if (!card_manager()->resources_ready)
        return false;
    const FrameInput input = input_frame();
    const uint32_t movement = input.pressed | input.repeat;
    const bool confirm = (input.pressed & (ACTION_SHOT | ACTION_MENU_OK)) != 0;
    const bool cancel = (input.pressed & (ACTION_BOMB | ACTION_MENU_CANCEL)) != 0;
    switch (shop->state) {
    case 0:
        set_state(shop, 1);
        if (!practice && app_context()->extra_ending_view < 0) {
            create_vm(shop->heading, shop->menu, shop->blank ? 18 : 13, 448.0f, 32.0f);
            if (shop->blank) { shop->timer = 60; shop->time = 60.0f; }
            else anm_set_label(shop->heading, 27);
        }
        sound_play_se(15);
        break;
    case 1:
        if (shop->timer > 60) {
            set_state(shop, shop->blank ? 3 : 2);
            show_goods(shop);
        }
        break;
    case 2: {
        const int previous = shop->selected;
        if (movement & ACTION_RIGHT) move_selection(shop, 1, previous);
        if (movement & ACTION_LEFT) move_selection(shop, -1, previous);
        if (previous != shop->selected) {
            sound_play_se(10);
            describe(shop);
        }
        if (confirm) {
            const int price = card_price(shop->goods[shop->selected]->tier);
            if (g_status.money >= price) {
                sound_play_se(7);
                shop->answer = 0;
                anm_set_label(shop->heading, 7);
                set_state(shop, 6);
            } else if (g_status.power - 100 + g_status.money >= price) {
                sound_play_se(16);
                shop->answer = 1;
                anm_set_label(shop->heading, 18);
                set_state(shop, 7);
            } else {
                sound_play_se(16);
                anm_set_label(shop->heading, 37);
                set_state(shop, 8);
            }
            show_words(shop, false);
        }
        break;
    }
    case 3:
        if (confirm || (input.pressed & ACTION_BOMB)) {
            sound_play_se(7);
            anm_set_label(shop->heading, 7);
            set_state(shop, 4);
            card_manager_clear_cards();
            for (int i = 0; i < shop->count; ++i) {
                if (shop->goods[i]->unk_1c == 0) {
                    const auto id = static_cast<CardId>(shop->goods[i]->id);
                    card_manager_acquire(id, CardAdd_CheckEquip);
                    if (card_profile_mark_acquired(id)) trophy_notify(id); // 4185d1.
                }
            }
            g_status.money = 0;
        }
        break;
    case 4:
        if (confirm || (input.pressed & ACTION_BOMB))
            return true;
        break;
    case 5:
        if (shop->timer > 30)
            return true;
        break;
    case 6: case 7: {
        const int previous = shop->answer;
        if (movement & ACTION_UP) shop->answer ^= 1;
        if (movement & ACTION_DOWN) shop->answer ^= 1;
        if (shop->answer != previous) {
            sound_play_se(10);
            anm_set_label(shop->heading, shop->answer + (shop->state == 7 ? 17 : 7));
        }
        if (cancel || (confirm && shop->answer == 1)) {
            sound_play_se(9);
            set_state(shop, 2);
            anm_set_label(shop->heading, 27);
            show_words(shop, true);
        } else if (confirm)
            buy(shop);
        break;
    }
    case 8:
        if (input.pressed & (ACTION_SHOT | ACTION_BOMB | ACTION_LEFT | ACTION_RIGHT |
                             ACTION_MENU_OK | ACTION_MENU_CANCEL)) {
            show_words(shop, true);
            anm_set_label(shop->heading, 27);
            sound_play_se(9);
            set_state(shop, 2);
        }
        break;
    case 9:
        if (shop->timer > 9)
            return true;
        break;
    }
    sync_new_marks(shop);
    // 00417cc0 advances the integer and fractional Timer together.
    const float speed = stage::g_speed_scale;
    const bool unit = speed > 0.99f && speed < 1.01f;
    shop->time += unit ? 1.0f : speed;
    shop->timer = unit ? shop->timer + 1 : static_cast<int>(shop->time);
    return false;
}

void shop_destroy(Shop* shop)
{
    thread_remove(shop->render_task);
    // 4176e0 retires abmenu instances across both queues, then the shop's handles.
    anm_mark_resource_vms(0x20);
    anm_vm_retire(shop->heading);
    for (AnmVm*& preview : shop->preview) anm_vm_retire(preview);
    for (AnmVm* marker : shop->new_mark)
        if (marker) anm_manage_vm(marker, nullptr);
    delete shop;
}
