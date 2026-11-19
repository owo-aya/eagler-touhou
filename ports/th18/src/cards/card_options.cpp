#include "cards/card_options.h"

#include <cmath>
#include <cstdint>

#include "cards/ability_card.h"
#include "cards/card_manager.h"
#include "player/player.h"
#include "presentation/anm.h"
#include "stage/enemy.h"
#include "stage/stage.h"

namespace {
constexpr float kPi = 3.1415927410125732f;
constexpr float kTwoPi = 6.2831854820251465f;
constexpr float kOrbitStep = 0.03490658476948738f;

enum OptionMotion : uint32_t {
    SakuyaMotion = 0x45dd10,
    YoumuMotion = 0x45dde0,
    AliceMotion = 0x40b6d0,
    NueMotion = 0x40bd50,
    MagatamaMotion = 0x40c080,
};

// Player+0xa30, twelve 0xf0-byte slots. Card+0x54/+0x58 own their slots.
struct CardOption {
    int active;                       // +0x00
    uint8_t unknown_004[0x50];
    int target_x, target_y;            // +0x54
    int x, y;                         // +0x5c, 1/128 pixel
    int normal_x, normal_y;            // +0x64
    int focus_x, focus_y;              // +0x6c
    uint8_t unknown_074[0x34];
    float angle, radius;              // +0xa8
    AnmVm* vm;                        // +0xb0, port holds the VM directly
    AnmVm* full_vm;                   // +0xb4
    uint8_t unknown_0b8[0x14];
    int previous_focus;               // +0xcc
    int owner_number;                 // +0xd0
    int snap;                         // +0xd4
    uint32_t flags;                   // +0xd8, bit 1: own target position
    int death_notified;                // +0xdc
    float side;                       // +0xe0
    int target_enemy;                 // +0xe4
    uint32_t motion_callback;          // +0xe8
    uint32_t unknown_0ec;
};

bool has_options(const AbilityCard* card) {
    return (card->id >= ReimuOp && card->id <= NueOp) || card->id == Magatama;
}

CardOption* first_option(const AbilityCard* card) {
    return reinterpret_cast<CardOption*>(static_cast<uintptr_t>(static_cast<uint32_t>(card->extra_54)));
}

CardOption* second_option(const AbilityCard* card) {
    return reinterpret_cast<CardOption*>(static_cast<uintptr_t>(static_cast<uint32_t>(card->extra_58)));
}

float wrap_angle(float angle) {
    int wraps = 0;
    while (angle > kPi) {
        angle -= kTwoPi;
        if (wraps++ > 0x20) break;
    }
    while (angle < -kPi) {
        angle += kTwoPi;
        if (wraps++ > 0x20) break;
    }
    return angle;
}

void polar_position(float angle, float radius, float* xy) {
    // 413290: round each component after multiplication in x87.
    __asm {
        fld angle
        fsincos
        fmul radius
        mov eax, xy
        fstp dword ptr [eax]
        fmul radius
        fstp dword ptr [eax+4]
    }
}

// 0040a790: first free slot, fixed normal/focused offsets, ability.anm layer 14.
CardOption* create_option(AbilityCard* card, int y, int script) {
    auto* slots = reinterpret_cast<CardOption*>(g_player->option_b);
    CardOption* option = nullptr;
    for (int i = 0; i < 12; ++i) {
        if (slots[i].active == 0) {
            option = &slots[i];
            break;
        }
    }
    if (option == nullptr) return nullptr;

    option->active = 2;
    anm_lock();
    if (option->vm != nullptr) {
        anm_vm_delete(option->vm);
        anm_manage_vm(option->vm, nullptr);
        option->vm = nullptr;
    }
    anm_unlock();
    option->owner_number = card->slot_index;
    option->normal_x = option->focus_x = 0;
    option->normal_y = option->focus_y = y * 128;
    option->target_x = option->x = g_player->x_sub;
    option->target_y = option->y = g_player->y_sub + y * 128;
    AnmResource* ability = card_manager_ability();
    anm_lock();
    option->vm = anm_vm_alloc(ability);
    anm_vm_bind_script(option->vm, ability, script);
    option->vm->draw_layer = 14;
    option->vm->flags3 = (option->vm->flags3 & ~0x200000u) | 0x101000u;
    option->vm->extra_x = 0.0f;
    option->vm->extra_y = 0.0f;
    option->vm->extra_z = 0.0f;
    option->vm->rot_z = 0.0f;
    anm_vm_update_self(option->vm);
    const uint32_t handle=anm_queue_add(option->vm);
    anm_manage_vm(option->vm, &option->vm);
    anm_unlock();
    card->unk_1c = static_cast<int32_t>(handle);
    option->vm->extra_y = -999.0f; // 40a999: C479C000, after publication/unlock.
    option->target_enemy = 0;
    return option;
}

// 0040b6e0: retain the selected enemy until it disappears or becomes untargetable.
void alice_follow(CardOption* option) {
    if (stage::g_enemy_manager == nullptr) {
        option->target_enemy = 0;
        return;
    }
    stage::Enemy* target = nullptr;
    const float x = option->x / 128.0f;
    const float y = option->y / 128.0f;
    if (option->target_enemy == 0) {
        float nearest = 512.0f * 512.0f;
        for (auto* node = stage::g_enemy_manager->enemy_head; node; node = node->next) {
            stage::Enemy* enemy = node->self;
            if ((enemy->flag & 0xc000021u) != 0) continue;
            const float dx = enemy->x - x;
            const float dy = enemy->y - y;
            const float distance = dx * dx + dy * dy;
            if (distance < nearest) {
                nearest = distance;
                target = enemy;
            }
        }
        if (target == nullptr) return;
        option->target_enemy = target->id;
    } else {
        target = stage::find_enemy(option->target_enemy);
        if (target == nullptr || (target->flag & 0xc000021u) != 0) {
            option->target_enemy = 0;
            return;
        }
    }

    const float dx = target->x - x;
    const float dy = target->y - y;
    const float distance = std::sqrt(dx * dx + dy * dy);
    float speed;
    if (distance >= 64.0f) speed = distance < 128.0f ? 2.0f : 5.0f;
    else if (distance < 48.0f) return;
    else speed = -2.0f;
    const float angle = static_cast<float>(std::atan2(double(dy), double(dx)));
    float xy[2];
    polar_position(angle, speed, xy);
    option->target_x = static_cast<int>((x + xy[0]) * 128.0f);
    option->target_y = static_cast<int>((y + xy[1]) * 128.0f);
    option->normal_x = option->focus_x = option->target_x;
    option->normal_y = option->focus_y = option->target_y;
}

// 45bc90 dispatches the slot's +e8 even after an ordinary option reuses it.
void move_option(CardOption* option) {
    if (option->active == 0) return;
    if ((g_player->flags_4779c & 2u) != 0) {
        option->target_x = g_player->x_sub;
        option->target_y = g_player->y_sub;
        if (g_player->follow_stun > 29) {
            option->active = 0;
            if (option->vm != nullptr) anm_set_label(option->vm, 1);
            if (option->full_vm != nullptr) anm_set_label(option->full_vm, 1);
            return;
        }
    } else {
        if ((option->flags & 2u) == 0) {
            option->target_x = g_player->x_sub + (g_player->focus_mode ? option->focus_x : option->normal_x);
            option->target_y = g_player->y_sub + (g_player->focus_mode ? option->focus_y : option->normal_y);
        }
        switch (option->motion_callback) {
        case SakuyaMotion:
            player_sakuya_option_update(option);
            break;
        case YoumuMotion:
            if (g_player->focus_mode == 0) {
                option->normal_x = g_player->trail[16][0] - g_player->x_sub;
                option->normal_y = g_player->trail[16][1] - g_player->y_sub;
            }
            option->target_x = g_player->x_sub + option->normal_x;
            option->target_y = g_player->y_sub + option->normal_y;
            option->previous_focus = g_player->focus_mode;
            break;
        case AliceMotion: alice_follow(option); break;
        case NueMotion:
        case MagatamaMotion: {
            const bool nue = option->motion_callback == NueMotion;
            float xy[2];
            polar_position(option->angle, nue ? 96.0f : 8.0f, xy);
            option->target_x = g_player->x_sub - static_cast<int>((nue ? xy[0] : option->side) * -128.0f);
            option->target_y = g_player->y_sub - static_cast<int>(xy[1] * -128.0f);
            // 40bd50 and 40c080 both normalize three times before the store.
            option->angle = wrap_angle(wrap_angle(wrap_angle(option->angle + kOrbitStep)));
            break;
        }
        }
    }

    if (option->snap != 0) {
        option->snap = 0;
        option->x = option->target_x;
        option->y = option->target_y;
    } else if (g_player->follow_factor > 29) {
        const int dx = (option->target_x - option->x) * g_player->follow_factor / 100;
        const int dy = (option->target_y - option->y) * g_player->follow_factor / 100;
        if (dx == 0 && dy == 0) {
            option->x = option->target_x;
            option->y = option->target_y;
        } else {
            option->x += dx;
            option->y += dy;
        }
    }
    AnmVm* visuals[] = {option->vm, option->full_vm};
    for (AnmVm* vm : visuals) {
        if (vm == nullptr) continue;
        vm->extra_x = option->x / 128.0f;
        vm->extra_y = option->y / 128.0f;
        vm->extra_z = 0.0f;
    }
}

// 0040a9c0: card shots use the current character's SHT and ability.anm.
void fire_option(CardOption* option, int script, int timer_a, int timer_b) {
    if (option == nullptr) return;
    const auto* sht = static_cast<const PlayerSht*>(g_player->sht);
    const auto* instruction = reinterpret_cast<const ShtInstruction*>(sht->sub_offset[script]);
    const float position[3] = {option->x / 128.0f, option->y / 128.0f, 0.0f};
    for (int index = 0; static_cast<int8_t>(instruction->timer_count) >= 0; ++index, ++instruction) {
        const bool fire = instruction->timer_b_count == 0
            ? timer_a % instruction->timer_count == instruction->timer_slot
            : timer_b % instruction->timer_b_count == instruction->timer_b_slot;
        if (fire)
            player_attack_spawn(g_player, instruction, (script << 8) | index,
                                static_cast<float>(timer_a), position, option, card_manager_ability());
    }
}
} // namespace

void card_options_create(AbilityCard* card) {
    const auto create_first = [card](int y, int script) {
        CardOption* option = create_option(card, y, script);
        card->extra_54 = static_cast<int32_t>(reinterpret_cast<uintptr_t>(option));
        return option;
    };
    switch (card_id(card)) {
    case ReimuOp: create_first(48, 2); break;
    case ReimuOp2: create_first(-24, 2); break;
    case MarisaOp: create_first(16, 6); break;
    case MarisaOp2: create_first(32, 6); break;
    case SakuyaOp: {
        CardOption* option = create_first(16, 7);
        option->angle = 0.0f;
        option->radius = 20.0f;
        option->motion_callback = SakuyaMotion;
        break;
    }
    case SakuyaOp2: create_first(32, 7); break;
    case SanaeOp: create_first(28, 14); break;
    case SanaeOp2: create_first(-20, 14); break;
    case YoumuOp: {
        CardOption* option = create_first(28, 23);
        option->motion_callback = YoumuMotion;
        option->owner_number = 2;
        break;
    }
    case AliceOp: {
        CardOption* option = create_first(28, 16);
        option->motion_callback = AliceMotion;
        option->flags |= 2u;
        break;
    }
    case CirnoOp: create_first(-60, 20); break;
    case OkinaOp: create_first(36, 18); break;
    case NueOp: {
        CardOption* option = create_first(-60, 22);
        option->motion_callback = NueMotion;
        option->flags |= 2u;
        break;
    }
    case Magatama: {
        CardOption* option = create_first(-60, 64);
        option->motion_callback = MagatamaMotion;
        option->flags |= 2u;
        option->side = -60.0f;
        option = create_option(card, 60, 65);
        card->extra_58 = static_cast<int32_t>(reinterpret_cast<uintptr_t>(option));
        option->motion_callback = MagatamaMotion;
        option->flags |= 2u;
        option->side = 60.0f;
        break;
    }
    // MAGATAMA2 has the base vtable and no option; its EX acquisition is external.
    default: break;
    }
}

void card_options_move_all() {
    auto* slots = reinterpret_cast<CardOption*>(g_player->option_b);
    for (int i = 0; i < 12; ++i) move_option(&slots[i]);
}

void card_options_player_update(AbilityCard* card) {
    switch (card_id(card)) {
    case OkinaOp:
        if (const CardOption* option = first_option(card)) {
            const float position[3] = {option->x / 128.0f, option->y / 128.0f, 0.0f};
            stage::cancel_ordinary_bullets_rectangle(position[0], position[1], 20.0f, 6.0f, 0.0f, 0, 1);
            player_damage_rectangle(position, 0.0f, 20.0f, 6.0f, 2, 4);
        }
        break;
    case NueOp:
        if (const CardOption* option = first_option(card))
            stage::cancel_ordinary_bullets_circle(option->x / 128.0f, option->y / 128.0f, 6.0f, 0, 1);
        break;
    case Magatama: {
        const CardOption* options[] = {first_option(card), second_option(card)};
        for (const CardOption* option : options) {
            if (option != nullptr)
                stage::cancel_one_enemy_bullet(option->x / 128.0f, option->y / 128.0f, 3.0f, 0);
        }
        break;
    }
    }
}

void card_options_shoot(AbilityCard* card, int timer_a, int timer_b) {
    if (!has_options(card)) return;
    CardOption* option = first_option(card);
    int script;
    switch (card_id(card)) {
    case ReimuOp: script = 10; break;
    case ReimuOp2: script = 18; break;
    case MarisaOp: script = 11; break;
    case MarisaOp2: script = 19; break;
    case SakuyaOp: script = 12 + (g_player->focus_mode != 0); break;
    case SakuyaOp2: script = 20; break;
    case SanaeOp: script = 14; break;
    case SanaeOp2: script = 21; break;
    case YoumuOp: script = 17; break;
    case AliceOp: {
        if (option->target_enemy == 0) return;
        stage::Enemy* target = stage::find_enemy(option->target_enemy);
        if (target == nullptr || (target->flag & 0xc000021u) != 0) {
            option->target_enemy = 0;
            return;
        }
        const float dx = target->x - option->x / 128.0f;
        const float dy = target->y - option->y / 128.0f;
        if (std::sqrt(dx * dx + dy * dy) > 128.0f) return;
        *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(g_player) + 0x479cc) = std::atan2(dy, dx);
        script = 15;
        break;
    }
    case CirnoOp: script = 16; break;
    default: return;
    }
    fire_option(option, script, timer_a, timer_b);
}

void card_options_stage_start(AbilityCard* card) {
    if (!has_options(card)) return;
    card_options_unload(card);
    card->extra_54 = 0;
    if (card_id(card) == Magatama) card->extra_58 = 0;
}

void card_options_unload(AbilityCard* card) {
    // Slot19 changes only the card flag, leaving Player's option slots intact.
    if (has_options(card)) card->flags_50 &= ~2u;
}

void card_options_destroy(AbilityCard* card) {
    // Option scalar destructors retire +1c without reading the old Player slots.
    if (!has_options(card)) return;
    const auto handle = static_cast<uint32_t>(card->unk_1c);
    if (handle != 0) {
        anm_lock();
        const AnmManager* manager = anm_manager();
        void* queues[] = {manager->queue_head, manager->queue_head2};
        for (void* head : queues) {
            for (auto* vm = static_cast<AnmVm*>(head); vm; vm = static_cast<AnmVm*>(vm->node_next)) {
                if (vm->handle == handle) {
                    anm_vm_delete(vm);
                    break;
                }
            }
        }
        anm_unlock();
    }
    card->unk_1c = 0;
}
