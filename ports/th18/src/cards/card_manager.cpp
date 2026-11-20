#include "cards/card_manager.h"
#include "cards/card_options.h"
#include "cards/card_passive.h"
#include "cards/card_profile.h"
#include "cards/card_active.h"

#include <cstdlib>
#include <cstring>

#include "core/input.h"
#include "core/thread.h"
#include "player/player.h"
#include "player/player_sht.h"
#include "presentation/anm.h"
#include "presentation/sound.h"
#include "stage/stage.h"
#include "stage/hud.h"
#include "stage/enemy.h"
#include "stage/session.h"

namespace {
AnmResource* g_ability;
Thread* g_task;
CardManager g_cards;
AbilityCard* g_instances[256];
int g_instance_count;
CardId g_equipped[256];
int g_count;

// 0x411460各构造分支的实际分配量；0..55是能力卡，56是装备空槽。
constexpr uint8_t kCardBytes[57] = {
    0x54,0x54,0x54,0x54,0x54,0x54,0x54,0x54,
    0x58,0x58,0x58,0x58,0x58,0x58,0x58,0x58,0x58,0x58,0x58,0x58,0x58,
    0x54,0x54,0x60,0x58,0x54,0x54,0x58,0x54,0x5c,0xb4,0x54,0x58,0x54,0x54,
    0x64,0x54,0x54,0x54,0x54,0x54,0x54,0x68,0x74,0xc4,0x68,0x68,0x6c,
    0x58,0x68,0x68,0x5c,0x54,0x54,0x5c,0x54,0x54
};
constexpr int kActiveLimit[13] = {999,2400,3600,2700,1800,1200,18000,7200,600,1500,0,1200,5400};

void unlink_instance(AbilityCard* card) {
    CardNode& node = card->node;
    if (node.next) node.next->previous = node.previous;
    if (node.previous) node.previous->next = node.next;
    node.next = node.previous = nullptr;
}

void destroy_instance(AbilityCard* card) {
    // Scalar deleting destructor: subtype cleanup, then the base unlink/free.
    card_options_destroy(card);
    card_passive_destroy(card);
    card_active_destroy(card);
    unlink_instance(card);
    std::free(card);
}

AbilityCard* construct_card(CardId id, uint32_t flags) {
    auto* card = static_cast<AbilityCard*>(std::malloc(kCardBytes[id]));
    std::memset(card, 0, 0x54); // 411460 clears the common base before the subtype initializes its fields.
    auto* raw = reinterpret_cast<uint8_t*>(card);
    const bool active = id >= Warp && id <= Riceball && id != Magatama;
    const bool option = (id >= ReimuOp && id <= NueOp) || id == Magatama;
    const bool sustained = (id >= Kozuchi && id <= Sun) || id == Bassdrum || id == Psyco;
    uint32_t kind = 4;
    if (active) {
        kind = 8;
        card->param_48 = kActiveLimit[id - Warp];
        card->unk_34 = -1;
        card->flags_44 = 1;
    } else if (option) {
        kind = 0x44;
    } else if ((id >= Extend && id <= Mokou) || id == Narumi || id == Pache) {
        kind = 2;
    } else if (id == PowerMax) {
        kind = 6;
    }
    if (sustained || id == OptionBR) {
        card->unk_20 = -1;
        card->flags_30 = 1;
    }
    if (option || sustained || id == Lily || id == SpeedQueen || id == Mukade)
        card->extra_54 = 0;
    if (id == SpeedQueen || id == Magatama || id == Mukade)
        card->extra_58 = 0;
    if (id == AutoBomb || id == Rokumon)
        std::memset(raw + 0x58, 0, 8); // The active state at +54 is first reset by slot19.
    if (id == OptionBR) {
        for (int slot = 0; slot < 4; ++slot)
            raw[0x64 + slot * 0x14] &= 0xfeu;
        std::memset(raw + 0xa4, 0, 16);
    }
    if (id == Moon) raw[0xb0] &= 0xfeu;
    card->id = id;
    card->slot_index = g_cards.count + 1;
    card->node.card = card;
    card->flags_50 = kind | (flags & 1u);
    return card;
}

ThreadStatus update(void*) {
    if (stage::shop_active()) return THREAD_CONTINUE; // 00408a90
    if (!stage_session_logic_enabled()) return THREAD_CONTINUE;
    if (!g_cards.resources_ready) return THREAD_CONTINUE;
    for (int i = 0; i < g_instance_count; ++i) {
        card_passive_update(g_instances[i]);
        card_active_update(g_instances[i]);
    }
    stage::hud_update_cards();
    // 408640 -> 405990: the flash clock belongs to the card manager and
    // advances after visual updates, including fractional game speed.
    g_cards.visual_previous=g_cards.visual_frame;
    g_cards.visual_latch=0;g_cards.visual_flags|=1;
    const float speed=stage::g_speed_scale;
    const bool unit=speed>0.99f && speed<1.01f;
    g_cards.visual_time+=unit?1.0f:speed;
    g_cards.visual_frame=unit?g_cards.visual_frame+1:int(g_cards.visual_time);
    return THREAD_CONTINUE;
}

ThreadStatus render(void*) {
    stage::hud_render_cards();
    return THREAD_CONTINUE;
}

void start_run_tasks() {
    g_task = thread_create(update);
    g_task->flags &= ~2u; // 4082b0 creates A16 disabled; 407f10 enables it.
    thread_set_priority(g_task, 0x16);
    thread_enqueue_logic(g_task);
    g_cards.thread_a = g_task;
    Thread* render_task = thread_create(render);
    render_task->flags |= 2; // 4082b0 enables the card draw task immediately.
    thread_set_priority(render_task, 0x33);
    thread_enqueue_render(render_task);
    g_cards.thread_b = render_task;
}

} // namespace

CardManager* card_manager_create() {
    g_cards = {};
    g_cards.flags_0 = 2;
    g_cards.list.manager = &g_cards;
    g_ability = anm_get(30, "ability.anm");
    g_cards.anm_ability = static_cast<int32_t>(reinterpret_cast<uintptr_t>(g_ability));
    g_cards.anm_abcard = static_cast<int32_t>(reinterpret_cast<uintptr_t>(anm_get(31, "abcard.anm")));
    g_cards.anm_abmenu = static_cast<int32_t>(reinterpret_cast<uintptr_t>(anm_get(32, "abmenu.anm")));
    g_cards.resources_ready = 1;
    start_run_tasks();
    return &g_cards;
}

void card_manager_remove_null_cards() {
    // 407f10 invokes Null's deleting destructor (411410), without slot19.
    for (int i = 0; i < g_instance_count;) {
        AbilityCard* card = g_instances[i];
        if (card->id != Null) {
            ++i;
            continue;
        }
        destroy_instance(card);
        for (int next = i + 1; next < g_instance_count; ++next)
            g_instances[next - 1] = g_instances[next];
        --g_instance_count;
        --g_cards.count;
        --g_cards.count_other;
    }
}

void card_manager_begin_playback() {
    // 4424e0/4615e0 retain the title's cards and acquisition history until
    // 462d20 clears the instances. Only the replay branch replaces that deck.
    g_ability = anm_get(0x1e, "ability.anm");
    g_cards.anm_ability = static_cast<int32_t>(reinterpret_cast<uintptr_t>(g_ability));
}

void card_manager_reset_initial() {
    // 4080e0 retains initial equipment; only retained cards receive slot19.
    g_cards.count_kind8 = g_cards.count_kind40 = g_cards.count_other = 0;
    g_count = 0;
    for (int i = 0; i < g_instance_count;) {
        AbilityCard* card = g_instances[i];
        if ((card->flags_50 & 1u) == 0) {
            unlink_instance(card); // 40811b..40813e precedes the scalar destructor.
            destroy_instance(card);
            for (int next = i + 1; next < g_instance_count; ++next)
                g_instances[next - 1] = g_instances[next];
            --g_instance_count;
            --g_cards.count;
            continue;
        }
        card_options_unload(card);
        card_passive_unload(card);
        card_active_unload(card);
        if (card->flags_50 & 8u) ++g_cards.count_kind8;
        else if (card->flags_50 & 0x40u) ++g_cards.count_kind40;
        else ++g_cards.count_other;
        if (card->id != Null) g_equipped[g_count++] = card_id(card);
        ++i;
    }
    anm_mark_resource_vms(30);
    anm_mark_resource_vms(31);
    g_cards.special = nullptr;
    for (int i = g_instance_count - 1; i >= 0; --i) {
        if (g_instances[i]->flags_50 & 8u) {
            g_cards.special = g_instances[i];
            break;
        }
    }
    if (g_cards.special != nullptr) stage::hud_select_card();
    stage::hud_forget_card_icons();
}

void card_manager_shutdown() {
    card_manager_clear_cards();
    thread_remove(g_task);
    thread_remove(static_cast<Thread*>(g_cards.thread_b));
    g_task = nullptr;
    g_cards.thread_a = g_cards.thread_b = nullptr;
}

void card_manager_handle_input() {
    const InputState& input = input_battle_state();
    const bool combat = stage::g_stage && stage::g_enemy_manager && stage::g_enemy_manager->count != 0 &&
        *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(stage::g_stage) + 0x1b0) == 0;
    if (g_cards.special && combat && (input.pressed & ACTION_CARD)) {
        card_active_activate(g_cards.special);
    }
    if ((input.pressed & ACTION_CARD_CYCLE) && card_manager_select_id(-1))
        sound_play_se(78);
}

void card_manager_on_player_move() { card_options_move_all(); }

void card_manager_on_shoot(int timer_a, int timer_b) {
    for (int i = 0; i < g_instance_count; ++i)
        card_options_shoot(g_instances[i], timer_a, timer_b);
}

void card_manager_on_hit() {
    for (int i = 0; i < g_instance_count; ++i)
        card_passive_on_hit(g_instances[i]);
}

uint32_t card_manager_on_death() {
    uint32_t handled = 0;
    for (int i = 0; i < g_instance_count; ++i) {
        handled |= card_passive_on_death(g_instances[i], handled);
        card_active_on_death(g_instances[i]);
    }
    return handled;
}

void card_manager_after_death_penalty() {
    for (int i = 0; i < g_instance_count; ++i)
        card_passive_after_death_penalty(g_instances[i]);
}

bool card_manager_owned(CardId id) { return card_manager_find(id) != nullptr; }
bool card_manager_acquired(CardId id) { return g_cards.owned[id] != 0; }
int card_manager_equipped_count() { return g_count; }
CardId card_manager_equipped_id(int index) { return g_equipped[index]; }
int card_manager_cooldown(CardId id) {
    AbilityCard* card = card_manager_find(id);
    return card ? card->count : 0;
}
bool card_manager_active(CardId id) {
    AbilityCard* card = card_manager_find(id);
    return card && (card->flags_50 & 0x20u) != 0;
}
AnmResource* card_manager_ability() { return g_ability; }
int card_manager_card_count() { return g_instance_count; }
AbilityCard* card_manager_card_at(int index) { return g_instances[index]; }
AbilityCard* card_manager_find(CardId id) {
    for (int i = 0; i < g_instance_count; ++i)
        if (g_instances[i]->id == id)
            return g_instances[i];
    return nullptr;
}

CardManager* card_manager() { return &g_cards; }

void card_manager_clear_cards() {
    for (int i = 0; i < g_instance_count; ++i)
        destroy_instance(g_instances[i]);
    g_instance_count = g_count = 0;
    g_cards.list = {};
    g_cards.list.manager = &g_cards;
    g_cards.count = g_cards.count_kind8 = g_cards.count_kind40 = g_cards.count_other = 0;
    g_cards.special = nullptr;
    g_cards.lily_multiplier = 1.0f;
    // 407e16 marks all ability VMs, including card shots owned by Player.
    if(anm_manager()->resources[30]!=nullptr)anm_mark_resource_vms(30);
    // 407e21..407ea3: active-card handle, resource 31, then the icon handles.
    // Card instances are already destroyed; this path only retires VM references.
    stage::hud_clear_cards();
    // 原407da0(0)保留+c84取得记录；407da0(1)才清前56项。
}

int32_t card_manager_acquire(CardId id, uint32_t flags) {
    if (g_cards.count >= 256 || static_cast<uint32_t>(id) > Null) return -1;
    if (id == Blank) card_manager_clear_cards();
    AbilityCard* card = construct_card(id, flags);
    if (card_passive_acquire(card, flags)) {
        destroy_instance(card);
        return g_cards.count;
    }
    // 412d3c..412d91: the HUD sees the newly linked card and category count
    // while the public total still describes the previous deck.
    g_cards.owned[id] = 1;
    CardNode* last = &g_cards.list;
    while (last->next) last = last->next;
    last->next = &card->node;
    card->node.previous = last;
    g_instances[g_instance_count++] = card;
    if (id != Null) g_equipped[g_count++] = id;
    if (card->flags_50 & 8) {
        g_cards.special = card;
        ++g_cards.count_kind8;
    } else if (card->flags_50 & 0x40) {
        ++g_cards.count_kind40;
    } else {
        ++g_cards.count_other;
    }
    card->info = card_info_by_id(id);
    if (flags != CardAdd_NoImmediate) stage::hud_refresh_cards(false);
    return ++g_cards.count;
}

void card_manager_restore_deck(int bank) {
    g_cards.deck_bank = bank;
    card_manager_clear_cards();
    // 407da0(1) clears the 56 acquisition entries, then creates every saved
    // slot with flags=1, including NULL slots; it does not attach a Player.
    std::memset(g_cards.owned, 0, size_t(Null) * sizeof(g_cards.owned[0]));
    for (int i = 0; i < card_profile_deck_count(bank); ++i)
        card_manager_acquire(card_profile_deck_id(bank, i), CardAdd_NoImmediate);
}

void card_manager_on_shot(AttackObject* shot) {
    for (int i = 0; i < g_instance_count; ++i)
        card_passive_on_shot(g_instances[i], shot);
}

void card_manager_stage_start() {
    g_cards.lily_multiplier = 1.0f;
    for (int i = 0; i < g_instance_count; ++i) {
        AbilityCard* card = g_instances[i];
        card_active_stage_start(card);
        card_passive_reset(card);
        card_options_stage_start(card);
        if (card->id == MagicScroll) g_cards.lily_multiplier = 0.8f;
    }
    for (int i = 0; i < g_instance_count; ++i)
        card_passive_stage_start(g_instances[i]);
}

void card_manager_shop_exit() {
    // 原408ad0只调slot8；装备卡该槽是基类空操作，不能销毁仍需label2恢复的option_b。
    for (int i = 0; i < g_instance_count; ++i)
        card_passive_player_reset(g_instances[i]);
}

void card_manager_options_reset() {
    for (int i = 0; i < g_instance_count; ++i) {
        card_options_create(g_instances[i]);
        card_passive_options_reset(g_instances[i]);
    }
}

void card_manager_player_update() {
    // In 45be90 state 1, slot9 follows movement in acquisition order.
    for (int i = 0; i < g_instance_count; ++i) {
        card_options_player_update(g_instances[i]);
        card_passive_player_update(g_instances[i]);
    }
}

void card_manager_on_drops(const float* position, int* drop_counts) {
    for (int i = 0; i < g_instance_count; ++i)
        card_passive_on_drops(g_instances[i], position, drop_counts);
}

int32_t card_manager_selected_id() { return g_cards.special ? g_cards.special->id : -1; }

bool card_manager_select_id(int32_t id) {
    // 408b00: explicit IDs start at the first card, cycling starts before
    // the selected card. Both walk backwards and wrap at the list head.
    CardNode* node = g_cards.list.next;
    if (id == -1)
        node = g_cards.special ? g_cards.special->node.previous : nullptr;
    for (int remaining = g_cards.count; remaining > 0; --remaining) {
        if (!node || node == &g_cards.list)
            node = &g_instances[g_instance_count - 1]->node;
        AbilityCard* card = node->card;
        if (id >= 0 ? card->id == id : (card->flags_50 & 8u) != 0) {
            if (id < 0 && card == g_cards.special) return false;
            g_cards.special = card;
            stage::hud_select_card();
            return true;
        }
        node = node->previous;
    }
    return false;
}

int32_t card_manager_value(int32_t index) {
    AbilityCard* card = g_instances[index];
    if (card->id == Mukade) return card_passive_value(card);
    if (card->id == Lily) return card->extra_54 << 16 | (card->count & 0xffff);
    return card->count;
}

void card_manager_set_value(int32_t index, int32_t value) {
    AbilityCard* card = g_instances[index];
    if (card->id == Mukade) { card_passive_set_value(card, value); return; }
    const int32_t packed = value;
    if (card->id == Lily) value &= 0xffff;
    if ((card->flags_44 & 1u) == 0) {
        card->flags_40 = 0;
        card->flags_44 |= 1u;
    }
    card->count = value;
    card->unk_34 = static_cast<int32_t>(static_cast<uint32_t>(value) - 1u);
    card->count_f = static_cast<float>(value);
    if (card->id == Lily) card->extra_54 = packed >> 16;
}
