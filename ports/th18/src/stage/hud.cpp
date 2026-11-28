#include "stage/hud.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>

#include "cards/card_manager.h"
#include "cards/card_passive.h"
#include "cards/card_profile.h"
#include "core/game_session.h"
#include "core/app.h"
#include "player/player.h"
#include "platform/app.h"
#include "presentation/anm.h"
#include "presentation/text.h"
#include "presentation/sound.h"
#include "gameplay/spell.h"
#include "stage/stage.h"
#include "stage/session.h"
#include "stage/enemy.h"
#include "stage/ecl_vm.h"
#include "gameplay/score_data.h"
#include "replay/replay.h"

namespace stage {
namespace {
AnmVm* g_frame;
AnmVm* g_rank;
AnmVm* g_character;
AnmVm* g_demo;
AnmVm* g_lives[7];
AnmVm* g_bombs[7];
AnmVm* g_timer_positions[2]; // Stage+84/+88, ASCII2/3 countdown digits.
int g_previous_lives[3];
int g_previous_bombs[3];
AnmVm* g_boss_rings[2][7];
AnmVm* g_boss_stars[10];
int g_boss_spell_count;
AnmVm* g_boss_name; // Stage+0xc8, advanced by the first ANM queue.
AnmVm* g_boss_marker; // Stage+0x8c, front100 in the first ANM queue.

AnmVm* create(AnmResource* resource, int script, bool second_queue) {
    anm_lock();
    AnmVm* vm = anm_vm_alloc(resource);
    anm_vm_bind_script(vm, resource, script);
    vm->flags3 |= 0x1000u;
    vm->rot_z = 0;
    anm_vm_update_self(vm);
    vm->node_flags = second_queue ? 4u : 0u;
    anm_queue_add(vm);
    if(second_queue)vm->flags3&=~0x30000u;
    anm_unlock();
    return vm;
}

AnmVm* create_card_icon(CardManager* manager, int script, float x, float y) {
    auto* resource = reinterpret_cast<AnmResource*>(manager->anm_abcard);
    anm_lock();
    AnmVm* vm = anm_vm_alloc(resource);
    anm_vm_bind_script(vm, resource, script);
    vm->flags3 |= 0x1000u;
    vm->extra_x = x;
    vm->extra_y = y;
    vm->extra_z = vm->rot_z = 0.0f;
    anm_vm_update_self(vm);
    vm->node_flags = script == 5 ? 4u : 0u;
    anm_queue_add(vm);
    if (script == 5) vm->flags3 &= ~0x30000u;
    anm_manage_vm(vm, nullptr);
    anm_unlock();
    return vm;
}

void retire_hud_handle(uint32_t& handle) {
    anm_vm_delete(anm_vm_from_handle(handle));
    handle = 0;
}

void clear_card_icons(CardManager* manager) {
    for (uint32_t& handle : manager->icon_handles) retire_hud_handle(handle);
}

void set_gauge(AnmVm** cells, int value, int fragments, int maximum) {
    if (cells[0] == nullptr) return; // 441f10/4420e0 accept stock writes before A10 creates the cells.
    // 0x441f10 / 0x4420e0：写 label（494），七格中的已取得/碎片/空格/超过上限四种中断。
    for (int i = 0; i < 7; ++i) {
        cells[i]->extra_x = static_cast<float>(7 - maximum) * 28.0f;
        int label = i < value ? 2 : (i == value && i < maximum ? 7 + fragments : 3);
        if (i >= maximum)
            label = 5;
        anm_set_label(cells[i], label);
    }
}

void assign_icon(AnmVm* root, int first, int second, int sprite) {
    for (int script : {first, second}) {
        if (AnmVm* vm = anm_find_child(root, script)) {
            if (AnmResource* resource = anm_manager()->resources[vm->anm_table_index])
                anm_set_sprite(vm, resource, sprite);
        }
    }
}

void active_card_visible(AnmVm* vm, bool visible) {
    if (visible) vm->flags2 |= 2u; else vm->flags2 &= ~2u;
    for (AnmVm* child = vm->child_head; child; child = child->sibling_next)
        active_card_visible(child, visible);
}

void cooldown_visual(AnmVm* root, int front_script, int back_script, const AbilityCard* card, bool rotated) {
    AnmVm* front = anm_find_child(root, front_script);
    AnmVm* back = anm_find_child(root, back_script);
    float progress = 1.0f - card->count_f / card->param_48;
    uint32_t rgb;
    if (card->flags_50 & 0x20u) {
        progress = 1.0f;
        rgb = card_manager()->visual_frame % 4 < 3 ? 0xff0000u : 0xffffffu;
        anm_set_label(root, 2);
    } else if (card->count == 0) {
        anm_set_label(root, 2);
        rgb = 0x40ff40u;
    } else {
        anm_set_label(root, 3);
        const float shade = progress * 64.0f;
        const uint32_t red_blue = static_cast<int32_t>(shade) & 0xff;
        const uint32_t green = static_cast<int32_t>(shade + 128.0f) & 0xff;
        rgb = red_blue << 16 | green << 8 | red_blue;
    }
    front->color = (front->color & 0xff000000u) | rgb;
    if (rotated) {
        // 4089af rotates (0, offset) by the front child's inherited angle
        // once, then copies the same position to both halves of the icon.
        const double angle = anm_vm_rotation_z(front);
        const float sine = static_cast<float>(std::sin(angle));
        const float cosine = static_cast<float>(std::cos(angle));
        const float offset = (1.0f - progress) * 40.0f;
        front->pos_x = back->pos_x = cosine * 0.0f - offset * sine;
        front->pos_y = back->pos_y = offset * cosine + sine * 0.0f;
        front->pos_z = back->pos_z = 0.0f;
    }
    const float uv_offset = 0.625f - progress * 0.625f;
    for (AnmVm* vm : {front, back}) {
        vm->scale_y = vm->uv_scale_v = progress;
        vm->uv_offset_v = uv_offset;
        vm->flags2 |= 0x18u;
    }
}

void number_string(char* output, uint64_t number) {
    char digits[32];
    const int length = std::sprintf(digits, "%llu", static_cast<unsigned long long>(number));
    int write = 0;
    for (int i = 0; i < length; ++i) {
        if (i && (length - i) % 3 == 0)
            output[write++] = ',';
        output[write++] = digits[i];
    }
    output[write] = 0;
}

void text(float x, float y, float size, uint32_t color, uint32_t secondary,
          int align, const char* value) {
    TextManager* manager = text_manager();
    uint8_t* raw = reinterpret_cast<uint8_t*>(manager);
    *reinterpret_cast<int32_t*>(raw + 0x19250) = align;
    *reinterpret_cast<int32_t*>(raw + 0x19254) = 1;
    text_set_life(0);
    text_set_size(size, size);
    const TextPos pos{x * 2.0f, y * 2.0f, 0.0f};
    text_set_style(11);
    text_set_color(secondary);
    text_queue_add(manager, &pos, value);
    text_set_style(10);
    text_set_color(color);
    text_queue_add(manager, &pos, value);
}

void update_boss_hud() {
    // 43bb70: the circular gauges use the original front378..381 scripts.
    AnmResource* front=anm_get(5,"front.anm");
    for(int slot=0;slot<2;++slot) {
        Enemy* boss=find_enemy(g_enemy_manager->boss_id[slot]);
        auto* block=g_stage->hud_blocks+slot*0x54;
        float& shown=*reinterpret_cast<float*>(block);
        if(boss==nullptr) {
            shown=0;
            for(int segment=0;segment<4;++segment)*reinterpret_cast<float*>(block+0x10+segment*8)=0;
            if(slot==0 && g_boss_name) {
                // 43c7fe -> 488cf0: retire at the ANM pass, without label 1.
                g_boss_name->flags3=(g_boss_name->flags3&~0x100u)|0x80u;
                anm_manage_vm(g_boss_name,nullptr);
            }
        }
        const bool visible=boss && boss->health<100000 && !(boss->flag&0x31) &&
            boss->state6320<1 && !g_stage->dialog_active;
        if(!visible) {
            for(auto*& vm:g_boss_rings[slot]){anm_vm_free(vm);vm=nullptr;}
            *reinterpret_cast<int32_t*>(block+0x4c)=0;
            continue;
        }
        const float target=float(boss->health)/float(boss->health_max);
        if(shown<target)shown+=0.025f;
        if(shown>target)shown=target;
        *reinterpret_cast<float*>(block+4)=target;
        *reinterpret_cast<int32_t*>(block+8)=boss->health;
        if(g_boss_rings[slot][0]==nullptr) {
            for(int n=0;n<7;++n)g_boss_rings[slot][n]=create(front,n<3?0x17a+n:0x17d,false);
            *reinterpret_cast<int32_t*>(block+0x4c)=1;
        }
        hud_boss_name();
        for(auto* vm:g_boss_rings[slot])anm_vm_update(vm);
        auto* ring=g_boss_rings[slot][0];ring->flags2|=4;ring->rot_a=-shown*6.283185307f;
        for(int n=0;n<3;++n) {
            auto* vm=g_boss_rings[slot][n];vm->extra_x=boss->x*2;vm->extra_y=boss->y*2;vm->extra_z=boss->z;
        }
        for(int n=0;n<4;++n) {
            const float ratio=*reinterpret_cast<float*>(block+0x10+n*8);
            auto* vm=g_boss_rings[slot][n+3];const bool show=ratio!=0 && ratio<shown;
            vm->flags2=(vm->flags2&~2u)|(show?2u:0u);
            if(show) {
                vm->rot_z=std::remainder(-3.14159265f-ratio*6.283185307f,6.283185307f);vm->flags2|=4;
                vm->extra_x=boss->x*2-std::sin(vm->rot_z)*112;
                vm->extra_y=boss->y*2+std::cos(vm->rot_z)*112;vm->extra_z=boss->z;
            }
        }
        const float dx=boss->x-g_player->x,dy=boss->y-g_player->y;
        int32_t& player_near=*reinterpret_cast<int32_t*>(block+0x50);
        if((!player_near && dx*dx+dy*dy<6400) || (player_near && dx*dx+dy*dy>=9216)) {
            player_near=!player_near;for(auto* vm:g_boss_rings[slot])anm_set_label(vm,player_near?3:2);
        }
    }
    for(int n=0;n<10;++n) {
        if(n<g_boss_spell_count) {
            if(g_boss_stars[n]==nullptr)g_boss_stars[n]=create(front,0x3a+n,false);
        } else if(g_boss_stars[n]) {
            anm_set_label(g_boss_stars[n],1);anm_manage_vm(g_boss_stars[n],nullptr);g_boss_stars[n]=nullptr;
        }
        if(g_boss_stars[n])anm_vm_update(g_boss_stars[n]);
    }
}

bool countdown_visible() {
    // 43d515 / 43bde6: the retained GUI also runs between enemy managers.
    return g_enemy_manager!=nullptr && g_stage->field1b8>=0 && find_enemy(g_enemy_manager->boss_id[0]) &&
        !(g_enemy_manager->flags88&1) && !g_stage->dialog_active &&
        !(stage_session_flags()&0x10000u);
}

void update_countdown() {
    // 43bb70: visibility, player proximity, seconds pulses and digit sprites.
    if(!countdown_visible()) {
        for(auto* vm:g_timer_positions)vm->flags2&=~2u;
        g_stage->flags=(g_stage->flags&~0x200u)|0x400u;
        return;
    }
    for(auto* vm:g_timer_positions)vm->flags2|=2u;
    const uint32_t state=g_stage->flags&0x600u;
    const bool bottom=(spell_manager()->flags&0x100)!=0;
    if(state==0) {
        if((!bottom && g_player->y<128) || (bottom && g_player->y>320)) {
            g_stage->flags=(g_stage->flags&~0x400u)|0x200u;
            for(auto* vm:g_timer_positions)anm_set_label(vm,5);
        }
    } else if(state==0x200) {
        if((!bottom && g_player->y<160) || (bottom && g_player->y>288)) {
            for(auto* vm:g_timer_positions)anm_set_label(vm,4);
            g_stage->flags&=~0x600u;
        }
    } else {
        for(auto* vm:g_timer_positions) {
            anm_interrupt(vm,(spell_manager()->flags&1)?2:3);
            anm_interrupt(vm,4);
        }
        g_stage->flags&=~0x600u;
    }
    const int seconds=g_stage->field1b8,previous=g_stage->field1c0;
    if(seconds<previous && seconds<5) {
        for(auto* vm:g_timer_positions)anm_set_label(vm,seconds<2?9:8);
        sound_play_se(seconds<2?12:11);
    } else if(seconds>previous) {
        for(auto* vm:g_timer_positions)anm_set_label(vm,7);
    }
    if(seconds!=previous) {
        auto* ascii=anm_manager()->resources[2];
        anm_set_sprite(g_timer_positions[0],ascii,239+seconds/10);
        anm_set_sprite(g_timer_positions[1],ascii,239+seconds%10);
    }
    g_stage->field1c0=seconds;
}
} // namespace

void hud_boss_segment(int boss,int index,float ratio,uint32_t color) {
    auto* entry=g_stage->hud_blocks+boss*0x54+0x10+index*8;
    *reinterpret_cast<float*>(entry)=ratio;*reinterpret_cast<uint32_t*>(entry+4)=color;
}
void hud_boss_spells(int count) {g_boss_spell_count=count;}

void hud_update_boss_marker() {
    // 43c93b..43cc6e runs after MSG. Only boss slot 0 owns this marker;
    // unlike the circular gauge, dialog and enemy-manager bit 0 do not hide it.
    if(g_enemy_manager==nullptr)return;
    const int boss_id=g_enemy_manager->boss_id[0];
    Enemy* boss=boss_id!=0?find_enemy(boss_id):nullptr;
    const bool visible=boss && !(boss->flag&0x21u);
    active_card_visible(g_boss_marker,visible);
    if(!visible)return;

    // Stage+194 bits 1/2 retain the flash phase across boss/attack changes.
    // 6228 is HP above the current interrupt boundary, not total boss HP.
    const bool spell=(spell_manager()->flags&1u)!=0;
    const int hp=boss->health_previous;
    switch(g_stage->flags&6u) {
    case 0:
        if(hp<(spell?2000:700)) {
            anm_set_label(g_boss_marker,7);
            g_stage->flags=(g_stage->flags&~4u)|2u;
        }
        break;
    case 2:
        if(hp<(spell?1000:400)) {
            anm_set_label(g_boss_marker,8);
            g_stage->flags=(g_stage->flags&~2u)|4u;
        }
        break;
    case 4:
        if(hp<(spell?400:200)) {
            anm_set_label(g_boss_marker,9);
            g_stage->flags|=6u;
        }
        break;
    case 6:
        if(hp>(spell?400:200)) {
            anm_set_label(g_boss_marker,10);
            g_stage->flags&=~6u;
        }
        break;
    }
    g_boss_marker->extra_x=(boss->x+32.0f+192.0f)*2.0f;
    g_boss_marker->extra_y=960.0f;
    const float distance=std::fabs(boss->x-g_player->x);
    uint32_t alpha=distance<64.0f?static_cast<uint32_t>(distance*191.0f*0.015625f)+64u:255u;
    if(boss->x<-192.0f || boss->x>192.0f)alpha=0;
    g_boss_marker->color=(g_boss_marker->color&0x00ffffffu)|(alpha<<24);
}

void hud_boss_name() {
    // 4422c0: descriptor 4c9410 + stage*0xd4, +0x58 (boss) / +0x80 (midboss).
    // ECL524 -> 439e80 produces DAT_004ccce4 (g_status.unk_008).
    static constexpr int names[7][2] = {
        {0,-1}, {1,-1}, {2,-1}, {3,-1}, {5,-1}, {6,4}, {7,4}
    };
    if(g_boss_name!=nullptr)return;
    const int name=names[session().stage-1][static_cast<int32_t>(g_status.unk_008)<0x29?1:0];
    if(name<0)return; // The original descriptor explicitly disables these midboss names.
    g_boss_name=create(anm_get(5,"front.anm"),0x9a+name,false);
    anm_manage_vm(g_boss_name,&g_boss_name);
}

void hud_refresh_lives() {
    set_gauge(g_lives,g_status.lives,g_status.unk_070,g_status.lives_max);
    g_previous_lives[0]=g_status.lives;g_previous_lives[1]=g_status.unk_070;g_previous_lives[2]=g_status.lives_max;
}
void hud_refresh_bombs() {
    set_gauge(g_bombs,g_status.unk_07c,g_status.unk_080,g_status.unk_088);
    g_previous_bombs[0]=g_status.unk_07c;g_previous_bombs[1]=g_status.unk_080;g_previous_bombs[2]=g_status.unk_088;
}

namespace {
void show_stock_notice(int script) {
    retire_hud_handle(g_stage->stock_notice_handle);
    auto* front = static_cast<AnmResource*>(g_stage->front_anm);
    anm_lock();
    AnmVm* vm=anm_vm_alloc(front);
    anm_vm_bind_script(vm,front,script);
    vm->flags3|=0x1000u;
    vm->rot_z=0;
    vm->extra_x=0;vm->extra_y=0;vm->extra_z=0;
    anm_vm_update_self(vm);
    vm->node_flags=0;
    const uint32_t handle = anm_queue_add(vm);
    anm_manage_vm(vm, nullptr);
    anm_unlock();
    g_stage->stock_notice_handle = handle;
}
}

void hud_show_extend() {
    show_stock_notice(53);
}

void hud_show_full_power() {
    show_stock_notice(51);
}

void hud_show_stage_title() {
    // 441ed0 (ECL554): demo and the pending app state 8 suppress the title.
    if (app_context()->next_state == 8 || app_context()->demo_playback) return;
    auto* logo = static_cast<AnmResource*>(g_stage->logo_anm);
    anm_manage_vm(create(logo, 0, false), nullptr);
}

void hud_create(int difficulty, int player) {
    // 43a8b0 enables the GUI tasks before constructing its first VM.
    g_stage->task_logic->flags |= 2;
    g_stage->task_bg->flags |= 2;
    g_stage->task_hud->flags |= 2;
    g_boss_spell_count=0;
    // 0x43a8b0：front框、七命/七Bomb、难度及人物标识均由原ANM脚本生成。
    AnmResource* front = anm_get(5, "front.anm");
    if (g_frame == nullptr) g_frame = create(front, 0, false);
    if (g_lives[0] == nullptr) {
        for (int i = 0; i < 7; ++i) {
            g_lives[i] = create(front, 32 + i, true);
            anm_manage_vm(g_lives[i], &g_lives[i]);
        }
        for (int i = 0; i < 7; ++i) {
            g_bombs[i] = create(front, 40 + i, true);
            anm_manage_vm(g_bombs[i], &g_bombs[i]);
        }
        AnmResource* ascii = *reinterpret_cast<AnmResource**>(reinterpret_cast<uint8_t*>(text_manager()) + 0x19260);
        for (int i = 0; i < 2; ++i) {
            g_timer_positions[i] = create(ascii, 2 + i, false);
            g_timer_positions[i]->flags2 &= ~2u;
            g_timer_positions[i]->flags3 &= ~0x300000u;
        }
    }
    hud_refresh_lives();hud_refresh_bombs();
    // 43acaa: the music banner also checks the stage's spell-practice mode.
    const bool spell_practice = session().mode == GameMode::SpellPractice ||
        (replay_mode() == ReplayMode::Playback && (replay_info().mode_flags & 3) == 2);
    if (app_context()->next_state != 8 && !app_context()->demo_playback && !spell_practice) {
        auto* logo = static_cast<AnmResource*>(g_stage->logo_anm);
        anm_manage_vm(create(logo, 1, false), nullptr);
    }
    // 43ad77: follows the countdown VMs, before the boss marker.
    if (app_context()->demo_playback) {
        if (g_demo) anm_manage_vm(g_demo, nullptr);
        g_demo = create(front, 0x6e, false);
        anm_manage_vm(g_demo, &g_demo);
    }
    // 43ae2d: created once with the retained GUI; normal stage transfers
    // preserve this VM and its flash script. hud_destroy releases it on exit.
    if (g_boss_marker == nullptr) {
        g_boss_marker=create(front,100,false);
        anm_manage_vm(g_boss_marker,&g_boss_marker);
    }
    // 43aeeb..43b090: the first live stage or ItemLine's pending hint.
    if ((g_status.current_stage == 1 && stage_session_parameter() == 0 &&
         g_status.continues == 0) || (g_stage->flags & 0x2000u) != 0) {
        AnmVm* hint = create(front, 0x39, false);
        const float line_y = *reinterpret_cast<const float*>(
            reinterpret_cast<const uint8_t*>(g_player) + 0x47998);
        hint->extra_x = 0.0f;
        hint->extra_y = line_y + line_y - 80.0f;
        hint->extra_z = 0.0f;
        // A22 owns this temporary tree; script57 ends without a GUI owner slot.
        anm_manage_vm(hint, nullptr);
        g_stage->flags &= ~0x2000u;
    }
    if (app_context()->game_flag != 0) {
        AnmVm* intro = create(front, 0x45 + difficulty, false);
        g_stage->difficulty_intro_handle = intro->handle;
        anm_manage_vm(intro, nullptr);
        anm_set_label(intro, 3);
    }
    if (g_rank) anm_manage_vm(g_rank, nullptr);
    if (g_character) anm_manage_vm(g_character, nullptr);
    g_rank = create(front, 75 + difficulty, false);
    g_character = create(front, 101 + player, false);
    // Card VMs are replaced by stage_session_start (443e60/4443c0 -> 407f10),
    // after the background transition rather than during resource loading.
}

void hud_start_cards() {
    CardManager* manager = card_manager();
    static_cast<Thread*>(manager->thread_a)->flags |= 2; // 407f10 enables A16/B33.
    static_cast<Thread*>(manager->thread_b)->flags |= 2;
    retire_hud_handle(manager->active_hud_handle);
    manager->active_hud_handle = create_card_icon(manager, 0, 0.0f, 0.0f)->handle;
    card_manager_remove_null_cards(); // 407f10: after publishing script0, before 408c30/408d00.
    hud_select_card();
    hud_refresh_cards(true);
}

void hud_clear_cards() {
    // 407da0 has destroyed the Card instances before clearing their handles.
    CardManager* manager = card_manager();
    retire_hud_handle(manager->active_hud_handle);
    if(anm_manager()->resources[31]!=nullptr)anm_mark_resource_vms(31);
    clear_card_icons(manager);
}

void hud_end_cards() {
    // 408020 retains the card instances, selected card and A16/B33 flags.
    CardManager* manager = card_manager();
    retire_hud_handle(manager->active_hud_handle);
    clear_card_icons(manager);
    for(int resource:{30,31,32})anm_mark_resource_vms(resource);
}

void hud_forget_card_icons() {
    // 4080e0 has already marked resources 30/31 and updated the active icon.
    std::fill_n(card_manager()->icon_handles, 256, 0u);
}

void hud_hide_cards() {
    CardManager* manager = card_manager();
    for (int i = 0; i < manager->count; ++i) {
        for (uint32_t handle : {manager->icon_handles[i], manager->active_icon_handles[i]})
            if (AnmVm* vm = anm_vm_from_handle(handle)) anm_set_tree_visible(vm, false);
    }
    if (AnmVm* vm = anm_vm_from_handle(manager->active_hud_handle))
        anm_set_tree_visible(vm, false);
}

void hud_refresh_cards(bool animate) {
    CardManager* manager = card_manager();
    clear_card_icons(manager);
    // 408d75 gates creation on Session, including Extra's pre-GUI grant.
    if (stage_session() == nullptr) return;
    const int category_count[] = {manager->count_kind8, manager->count_kind40, manager->count_other};
    for (int category = 0; category < 3; ++category) {
        if (category_count[category] == 0) continue;
        const int intervals = category_count[category] - 1;
        const float span = std::min(intervals * 80.0f, 304.0f);
        const float spacing = intervals * 80.0f > 304.0f ? 304.0f / intervals : 80.0f;
        float x = span * 0.5f;
        int index = 0, active_index = 0;
        for (CardNode* node = manager->list.next; node; node = node->next, ++index) {
            AbilityCard* card = node->card;
            const CardInfo* info = card->info;
            const int kind = card->flags_50 & 8u ? 0 : (card->flags_50 & 0x40u ? 1 : 2);
            if (kind != category || (category == 2 && info->unk_28 == 0)) continue;
            AnmVm* icon = create_card_icon(manager, 5, x, category * 130.0f);
            manager->icon_handles[index] = icon->handle;
            anm_vm_update_self(icon); // 408f62 advances just the published root.
            assign_icon(icon, 6, 7, info->text_desc);
            if (card->id == Mukade) card->extra_58 = static_cast<int32_t>(icon->handle);
            if (!animate) anm_set_label(icon, 4);
            if (category == 0) {
                manager->active_icon_handles[active_index] = icon->handle;
                manager->active_icon_cards[active_index++] = card;
            }
            x -= spacing;
        }
    }
}

void hud_render_cards() {
    // 408ab0 / slot18 (4110a0), at B0x33 after the ordinary HUD text.
    for (CardNode* node = card_manager()->list.next; node; node = node->next) {
        AbilityCard* card = node->card;
        if (card->id != Mukade) continue;
        AnmVm* icon = anm_vm_from_handle(static_cast<uint32_t>(card->extra_58));
        if (icon == nullptr) {
            card->extra_58 = 0;
            continue;
        }
        float position[3];
        anm_vm_scene_position(icon, position);
        // 4110a0: (native screen position + (-32,+32)) / screen scale.
        // Our scene position is already divided by that scale; the text
        // queue consumes the result doubled for the port's 1280 canvas.
        const float offset = 64.0f / platform_display_scale();
        const TextPos pos{position[0] * 2.0f - offset, position[1] * 2.0f + offset, 0.0f};
        const uint32_t alpha = anm_find_child(icon, 6)->color & 0xff000000u;
        card->extra_54 = card_passive_damage_events(); // 4110a0 refreshes the cache from DAT_004cf2d4.
        const float multiplier = std::min(1.8f, 1.0f + card->extra_54 / 20000.0f);
        auto* raw = reinterpret_cast<uint8_t*>(text_manager());
        char value[32];
        std::sprintf(value, "%.3f", static_cast<double>(multiplier));
        text_set_color(alpha | 0x00ffa000u);
        text_queue_add(text_manager(), &pos, value);
        const int count = *reinterpret_cast<int32_t*>(raw + 0x19224);
        TextItem& item = reinterpret_cast<TextItem*>(raw + 0xc24)[count - 1];
        item.style = 1; // 41a110 overrides the last item, not the global style.
        // ascii.anm's style-1 glyphs are 8x8 at 640. Convert this item's
        // geometry to the 1280 canvas without changing manager text sizes.
        item.dirty_110 *= 2.0f;
        item.dirty_114 *= 2.0f;
        text_set_color(0xffffffffu);
    }
}

void hud_update() {
    // Explicit pickup events always write labels; polling also observes the
    // port's direct stock writes in bomb use, death and continue handling.
    if(g_status.lives!=g_previous_lives[0] || g_status.unk_070!=g_previous_lives[1] || g_status.lives_max!=g_previous_lives[2])hud_refresh_lives();
    if(g_status.unk_07c!=g_previous_bombs[0] || g_status.unk_080!=g_previous_bombs[1] || g_status.unk_088!=g_previous_bombs[2])hud_refresh_bombs();
    update_boss_hud();
    update_countdown();
    anm_vm_update(g_frame);
    anm_vm_update(g_rank);
    anm_vm_update(g_character);
    for (AnmVm* vm : g_timer_positions) anm_vm_update(vm);
}

void hud_update_cards() {
    // 408640 runs at A0x16 after card effects, before the ANM tick.
    CardManager* manager = card_manager();
    AnmVm* active = anm_vm_from_handle(manager->active_hud_handle);
    if (!active) {
        manager->active_hud_handle = 0;
        return;
    }
    if (!manager->special) return;
    // 4086cc..408740: world-coordinate hysteresis, with immediate interrupts.
    if (g_player != nullptr) {
        if (manager->active_hud_near == 0) {
            if (g_player->y > 368.0f && g_player->x < -64.0f) {
                anm_interrupt(active, 5);
                manager->active_hud_near = 1;
            }
        } else if (g_player->y < 352.0f || g_player->x > -48.0f) {
            anm_interrupt(active, 4);
            manager->active_hud_near = 0;
        }
    }
    cooldown_visual(active, 2, 3, manager->special, false);
    for (int i = 0; i < manager->count_kind8; ++i) {
        AbilityCard* card = manager->active_icon_cards[i];
        if (!card) continue;
        AnmVm* icon = anm_vm_from_handle(manager->active_icon_handles[i]);
        cooldown_visual(icon, 9, 7, card, true);
        // 4087c3..40881a: clear +4e4, then lift only the selected instance.
        auto* offset = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(icon) + 0x4e4);
        offset[0] = offset[1] = offset[2] = 0.0f;
        if (card == manager->special && manager->visual_frame > 79) {
            offset[1] = -4.0f;
            AnmVm* highlight = anm_find_child(icon, 11);
            highlight->color = 0xd080c080u;
            highlight->color = (highlight->color & 0x00ffffffu) |
                (anm_find_child(icon, 6)->color & 0xff000000u);
        }
    }
}

void hud_spell_start() {
    for (AnmVm* vm : g_timer_positions) anm_interrupt(vm, 2);
}

void hud_spell_end() {
    for (AnmVm* vm : g_timer_positions) anm_interrupt(vm, 3);
}

void hud_select_card() {
    CardManager* manager = card_manager();
    AnmVm* active = anm_vm_from_handle(manager->active_hud_handle);
    if (active) {
        anm_set_tree_visible(active, manager->special != nullptr);
        if (manager->special) assign_icon(active, 4, 3, manager->special->info->text_desc);
    } else if (manager->special) {
        manager->active_hud_handle = 0; // 489230 clears an expired handle while looking up script 4.
    }
}

void hud_render() {
    // 43cd00: fractional seconds follow ASCII2's animated position and alpha.
    if(countdown_visible() && !(stage_session_flags()&0x10u)) {
        auto* vm=g_timer_positions[0];
        const float x=vm->pos_x+16,y=vm->pos_y-7;
        TextPos pos{x*2,y*2,0};
        text_set_life(0);text_set_group(2);text_set_style(4);
        text_set_alignment(1,1);text_set_color(vm->color);text_set_size(1,1);
        text_draw_fmt(text_manager(),&pos,".");
        pos.x=(x+8)*2;pos.y=(y+6)*2;text_set_size(.6f,.6f);
        text_draw_fmt(text_manager(),&pos,"%.2d",g_stage->timer_centiseconds);
    }
    text_set_group(3);
    const uint32_t alpha = g_lives[0]->color & 0xff000000u;
    char value[64];
    const uint64_t score=uint64_t(uint32_t(g_stage->displayed_score))*10+g_status.continues;
    number_string(value,uint64_t(g_hud_high_score)*10+g_hud_high_score_continues);
    text(620, 42, 1, alpha | 0x707070u, alpha | 0xffffffu, 2, value);
    number_string(value, score);
    text(620, 64, 1, alpha | 0x001080u, alpha | 0xffffffu, 2, value);
    // 43d269/43d2a2 use separate origins for the count and the denominator.
    if (g_status.unk_074 < 30) {
        std::sprintf(value, "%3d", g_status.unk_070);
        text(576, 120, .6f, alpha, alpha | 0xffffffu, 1, value);
        text(597, 120, .6f, alpha, alpha | 0xffffffu, 1, "/3");
    } else {
        text(569, 120, .6f, alpha, alpha | 0xffffffu, 1, "---/---");
    }
    std::sprintf(value, "%3d", g_status.unk_080);
    text(576, 158, .6f, alpha, alpha | 0xffffffu, 1, value);
    text(597, 158, .6f, alpha, alpha | 0xffffffu, 1, "/3");
    std::sprintf(value, "%d.", g_status.power / g_status.power_step);
    text(540, 182, 1, alpha | 0x800000u, alpha | 0xffd0d0u, 1, value);
    std::sprintf(value, "%.2d", g_status.power % g_status.power_step * 100 / g_status.power_step);
    text(560, 189, .6f, alpha | 0x800000u, alpha | 0xffd0d0u, 1, value);
    std::sprintf(value, "/%d.", g_status.power_max / g_status.power_step);
    text(574, 182, 1, alpha | 0x800000u, alpha | 0xffd0d0u, 1, value);
    text(606, 189, .6f, alpha | 0x800000u, alpha | 0xffd0d0u, 1, "00");
    number_string(value, g_status.money);
    text(620, 204, 1, alpha | 0x808000u, alpha | 0xffffd0u, 2, value);
    uint8_t* raw = reinterpret_cast<uint8_t*>(text_manager());
    *reinterpret_cast<int32_t*>(raw + 0x19250) = 1;
    text_set_style(0);
    text_set_color(0xffffffffu);
    text_set_size(1, 1);
    text_set_group(0);
}

void hud_destroy() {
    anm_vm_free(g_demo);g_demo=nullptr;
    anm_vm_free(g_boss_marker);g_boss_marker=nullptr;
    anm_vm_free(g_boss_name);g_boss_name=nullptr; // 43b350 clears Stage+0xc8 on stage exit.
    retire_hud_handle(g_stage->stock_notice_handle); // 43b405 marks the tree, then clears GUI+BC.
    for(auto& ring:g_boss_rings)for(auto*& vm:ring){anm_vm_free(vm);vm=nullptr;}
    for(auto*& vm:g_boss_stars){anm_vm_free(vm);vm=nullptr;}
    anm_vm_free(g_frame);
    g_frame = nullptr;
    retire_hud_handle(g_stage->difficulty_intro_handle);
    anm_vm_free(g_rank);
    g_rank = nullptr;
    anm_vm_free(g_character);
    g_character = nullptr;
    for (AnmVm*& vm : g_timer_positions) { anm_vm_free(vm); vm = nullptr; }
    for (int i = 0; i < 7; ++i) {
        anm_vm_free(g_lives[i]);
        anm_vm_free(g_bombs[i]);
        g_lives[i] = g_bombs[i] = nullptr;
    }
    // 4432c0's normal stage transfer retains the card manager and card VMs.
    // 408020 retires them on title exits; hud_start_cards replaces them after the
    // next stage's background transition, as 443e60/4443c0 -> 407f10 does.
}
} // namespace stage


