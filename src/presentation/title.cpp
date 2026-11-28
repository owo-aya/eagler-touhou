#include "presentation/title.h"
#include "platform/app.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <chrono>

#include "core/app.h"
#include "core/input.h"
#include "core/thread.h"
#include "core/game_session.h"
#include "dev/compare.h"
#include "replay/replay.h"
#include "replay/replay_menu.h"
#include "gameplay/score_data.h"
#include "player/player.h"
#include "platform/input.h"
#include "platform/gfx.h"
#include "cards/card_profile.h"
#include "cards/card_manager.h"
#include "cards/card_select.h"
#include "presentation/anm.h"
#include "presentation/text.h"
#include "presentation/sound.h"
#include "presentation/trophy.h"
#include "presentation/music_room.h"
#include "presentation/practice_menu.h"
#include "presentation/achievement_menu.h"
#include "presentation/ending.h"
#include "presentation/pause_options.h"
#include "presentation/pause_help.h"
#include "stage/ecl_vm.h"

struct TitleScene {
    AppWorker worker;
    AnmResource* signature_resource;
    std::atomic<int> signature_ready;
    std::atomic<int> text_ready;
    AnmVm* signature;
    Thread* logic_thread;
    Thread* render_thread;
    std::atomic<int> frames;
    std::atomic<bool> ready;
    bool signature_retired;
};

enum class TitleMenuLoad {
    Pending,
    Ready,
    FailedToTitle,
    FailedToExit,
    Dispatched
};

struct TitleMenu {
    AppWorker worker;
    std::atomic<TitleMenuLoad> load_result;
    TitleScene* scene;
    AnmResource* anm;
    AnmResource* anm_v;
    AnmVm* title;
    AnmVm* logo;
    AnmVm* version;
    AnmVm* ambient;
    AnmVm* rank;
    AnmVm* rank_heading;
    AnmVm* player;
    AnmVm* player_heading;
    CardSelect* cards;
    ReplayMenu* replay;
    MusicRoom* music_room;
    SpellPracticeMenu* spell_practice;
    AchievementMenu* achievements;
    PauseOptions* options;
    PauseHelp* help;
    AnmVm* manual_heading;
    Thread* page_logic;
    Thread* page_render;
    bool page_finished;
    bool options_return;
    AnmVm* data_heading;
    AnmVm* data_choices;
    int data_selection;
    int data_page;
    int data_player;
    int data_difficulty;
    int data_spell_page;
    AnmVm* data_player_vm;
    AnmVm* data_difficulty_vm;
    AnmVm* data_controls[7];
    AnmVm* data_rows[10];
    AnmVm* practice_heading;
    int practice_selection;
    AnmVm* result_heading;
    AnmVm* result_player;
    AnmVm* result_rank;
    int ranking_index;
    int name_length;
    int character;
    char name[9];
    Thread* logic_thread;
    Thread* render_thread;
    int state;
    int substate;
    int timer;
    int return_reason = 1; // DAT_004cf438 during Practice return-page restoration.
    int selection;
    int rank_selection;
    bool extra_unlocked[4];
    int player_selection;
    int player_focus;
    int move_timer;
    int confirm_timer;
    int music_timer = -1;
    bool first_entry;
};

namespace {

int g_remembered_player = 0; // DAT_004cf42c, process lifetime.
int g_remembered_difficulty = 1; // DAT_004c9ab0; Extra does not replace it.
int g_practice_selection = -1;
int g_demo_idle_frames = 0; // DAT_004cccd4; only title state 1 advances it.
int g_demo_index = 0; // DAT_004cccd8, process lifetime, no RNG consumption.
int g_demo_saved_difficulty = 1; // DAT_004ccdd8.

constexpr const char* kMenuItems[] = {
    "Game Start", "Extra Start", "Practice", "Spell Practice", "Replay",
    "Player Data", "Music Room", "Option", "Manual", "Quit",
};
constexpr char kNameCharacters[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-=.,!?@:;[]()_/{}|~^#$%&*   ";

// First float of each 8-byte entry at 004b6208. 0041b1c0 multiplies it by
// 0.5 in 640x480 coordinates; conversion to this scene's 1280x960 cancels it.
constexpr float kMenuMoveOffsets[] = {2.0f, -1.0f, 0.0f, 3.0f, -3.0f, 2.0f, -2.0f, 0.0f, 2.0f};

AnmVm* create_vm(AnmResource* resource, int script)
{
    anm_lock();
    AnmVm* vm = anm_vm_alloc(resource);
    anm_vm_bind_script(vm, resource, script);
    vm->flags3 |= 0x1000u;
    vm->extra_x = vm->extra_y = vm->extra_z = 0.0f;
    vm->rot_z = 0.0f;
    anm_vm_update_self(vm);
    anm_queue_add(vm);
    anm_unlock();
    return vm;
}

void create_ambient(TitleMenu* menu)
{
    // 405bf0/407420: copy ASCII's initialized template, execute once, then
    // let the first ANM queue (priority 22) advance it after TitleInf (8).
    AnmResource* resource = anm_get(2, "ascii.anm");
    menu->ambient = anm_vm_alloc(resource);
    anm_vm_bind_script(menu->ambient, resource, 19);
    menu->ambient->flags3 |= 0x1000u;
    menu->ambient->extra_x = menu->ambient->extra_y = menu->ambient->extra_z = 0.0f;
    menu->ambient->rot_z = 0.0f;
    anm_vm_update_self(menu->ambient);
    anm_manage_vm(menu->ambient, &menu->ambient);
    anm_queue_add(menu->ambient);
}

void finish_ambient(TitleMenu* menu)
{
    if (menu->ambient == nullptr) return;
    anm_set_label(menu->ambient, 1);
    // The queue owns the fading subtree after the title releases its handle.
    anm_manage_vm(menu->ambient, nullptr);
    menu->ambient = nullptr;
}

void set_substate(TitleMenu* menu, int substate)
{
    menu->substate = substate;
    menu->timer = 0;
}

AnmVm* child_vm(AnmVm* parent, int script)
{
    for (int queue = 0; queue < 2; ++queue)
        for (AnmVm* vm = static_cast<AnmVm*>(queue == 0 ?
                 anm_manager()->queue_head : anm_manager()->queue_head2);
             vm != nullptr; vm = static_cast<AnmVm*>(vm->node_next))
            if (vm->parent == parent && vm->script->id == script)
                return vm;
    return nullptr;
}

void set_child_label(AnmVm* parent, int script, int label)
{
    AnmVm* child = child_vm(parent, script);
    if (child != nullptr)
        anm_set_label(child, label);
}

void show_player_clear_stamps(TitleMenu* menu, bool visible)
{
    for (int player = 0; player < 4; ++player) {
        AnmVm* stamp = child_vm(menu->player, player + 0x17);
        if (visible && card_profile_cleared(player, menu->rank_selection))
            stamp->flags2 |= 2u;
        else
            stamp->flags2 &= ~2u;
    }
}

// 00453380 requests the title menu as soon as its resources are ready. The
// menu's own task waits for the signature's 180 displayed frames (00464b80).
ThreadStatus title_logic_step(void* ctx)
{
    TitleScene* scene = static_cast<TitleScene*>(ctx);
    if (scene->ready) {
        platform_set_frame_wait_slot(1); // 453399
        gfx_prepare_game_surfaces(); // 45338d: resource-ready preparation before state 4.
        text_enable_tasks();
        app_context()->runtime_flags &= ~0x800u;
        scene->ready = false;
        app_context()->next_state = 4;
    }
    return THREAD_CONTINUE;
}

ThreadStatus title_render_step(void* ctx)
{
    TitleScene* scene = static_cast<TitleScene*>(ctx);
    if (scene->signature_ready == 1) {
        anm_lock();
        scene->signature = create_vm(scene->signature_resource, 0);
        anm_manage_vm(scene->signature, &scene->signature);
        anm_unlock();
        scene->signature_ready = 2;
    }
    if (scene->text_ready == 1) {
        text_loading_start(480.0f, 392.0f);
        scene->text_ready = 2;
    }
    ++scene->frames;
    return THREAD_CONTINUE;
}

void enter_main_menu(TitleMenu* menu)
{
    menu->state=1;
    // 465aa0 case0 restores bank0 on every Main entry, including page returns.
    card_manager_restore_deck(0);
    // 00465aa0 / 004647c0: each character unlocks Extra with a no-continue
    // clear on any of the four ordinary difficulties.
    for (int player = 0; player < 4; ++player) {
        menu->extra_unlocked[player] = false;
        for (int rank = 0; rank < 4; ++rank)
            menu->extra_unlocked[player] |= card_profile_cleared(player, rank);
    }
    if(session().mode==GameMode::Practice || session().mode==GameMode::SpellPractice) {
        menu->selection=session().mode==GameMode::SpellPractice?3:2;
        session().mode=GameMode::Full; // 465b8d -> 4630b0(mode=0).
    }
    // 00465aa0: only these two roots are created. Their op500 instructions
    // create the background, character, logo and copyright children.
    set_substate(menu,1);
    if (menu->first_entry) {
        menu->title = create_vm(menu->anm, 7);
        anm_manage_vm(menu->title,&menu->title);
        menu->logo = create_vm(menu->anm, 0x22);
        anm_manage_vm(menu->logo,&menu->logo);
        menu->first_entry = false;
    } else {
        // 464ed0 sends label 2 when Option destroys itself, one logic frame
        // before 465aa0 rebuilds the logo. Other pages send it here.
        // Native handle lookup keeps each root that is still alive.
        if(menu->title==nullptr) {
            menu->title=create_vm(menu->anm,7);anm_manage_vm(menu->title,&menu->title);
            anm_interrupt(menu->title,2);
        }
        if(menu->logo==nullptr) {
            menu->logo=create_vm(menu->anm,0x22);anm_manage_vm(menu->logo,&menu->logo);
            anm_interrupt(menu->logo,2);
        }
        if (!menu->options_return) anm_interrupt(menu->title, 2);
        menu->options_return = false;
        menu->timer = 0x78;
        if(menu->version==nullptr) {
            menu->version=create_vm(menu->anm_v,0);anm_manage_vm(menu->version,&menu->version);
        }
    }
}

void enter_rank_menu(TitleMenu* menu)
{
    // 00466280 creates ASCII 19 once at TitleInf+0x650. Its op502 instances
    // continue through character/card selection and a return to the title.
    if (menu->ambient == nullptr)
        create_ambient(menu);
    // 00466280: script 59 contains the four ordinary ranks; script 60
    // contains Extra alone, whose local selection index is zero.
    if(menu->rank) {
        anm_set_label(menu->rank,1);
        anm_manage_vm(menu->rank,nullptr);
    }
    const bool extra = menu->rank_selection == 4;
    menu->rank = create_vm(menu->anm, extra ? 0x3c : 0x3b);
    anm_manage_vm(menu->rank,&menu->rank);
    anm_interrupt(menu->rank, 3);
    anm_set_label(menu->rank, extra ? 0xd : menu->rank_selection + 0xd);
    if(menu->return_reason!=4) {
        for (int rank = extra ? 4 : 0; rank < (extra ? 5 : 4); ++rank) {
            // 00464810 shows the rank stamp after all four characters clear it.
            bool cleared = true;
            for (int player = 0; player < 4; ++player)
                cleared &= card_profile_cleared(player, rank);
            if (!cleared)
                child_vm(menu->rank, rank + 0x1b)->flags2 &= ~2u;
        }
        menu->rank_heading = create_vm(menu->anm, 0x25);
        anm_manage_vm(menu->rank_heading,&menu->rank_heading);
    }
    menu->state = 5;
    set_substate(menu, 1);
}

void enter_player_menu(TitleMenu* menu)
{
    // 466740 case 0 selects the deck bank and calls 407da0(1) before CardMenu.
    card_manager_restore_deck(menu->selection == 2 ? 2 : menu->rank_selection == 4 ? 1 : 0);
    // 00466740: normal-game bank 0; Extra bank 1. CardSelect mode 2 starts
    // collapsed, at (640,70), with the character row focused.
    if (menu->rank_selection == 4 && !menu->extra_unlocked[menu->player_selection]) {
        menu->player_selection = 0;
        while (!menu->extra_unlocked[menu->player_selection])
            ++menu->player_selection;
    }
    anm_vm_free(menu->player);
    anm_vm_free(menu->player_heading);
    menu->player = create_vm(menu->anm, menu->rank_selection == 4 ? 0x16 : 0x15);
    anm_manage_vm(menu->player, &menu->player);
    menu->player_heading = create_vm(menu->anm, 0x26);
    anm_manage_vm(menu->player_heading, &menu->player_heading);
    anm_interrupt(menu->player, 3);
    anm_set_label(menu->player, menu->player_selection + 7);
    show_player_clear_stamps(menu, true);
    menu->cards = card_select_create(menu->selection == 2 ? 2 : menu->rank_selection == 4 ? 1 : 0);
    menu->player_focus = 0;
    menu->state = 6;
    set_substate(menu, 1);
}

void enter_stage_practice(TitleMenu* menu)
{
    menu->practice_selection = std::clamp(g_practice_selection, 0, 5); // 416ba0 after count=6.
    anm_vm_free(menu->practice_heading);
    menu->practice_heading = create_vm(menu->anm, 45);
    anm_manage_vm(menu->practice_heading, &menu->practice_heading);
    card_select_stage_select(menu->cards);
    menu->state = 8;
    set_substate(menu, 1);
    if (menu->return_reason == 4)
        menu->return_reason = 1; // 46738b..46739b consumes the return reason here.
}

void update_spell_practice(TitleMenu* menu)
{
    if (menu->state == 18 && menu->substate == 0 && menu->ambient == nullptr)
        create_ambient(menu);
    if (spell_practice_update(menu->spell_practice, menu->state, menu->substate, menu->timer)) {
        spell_practice_destroy(menu->spell_practice);
        menu->spell_practice = nullptr;
        finish_ambient(menu);
        menu->state = 1;
        set_substate(menu, 0);
    }
}

void enter_spell_practice(TitleMenu* menu, bool returning_from_game)
{
    anm_interrupt(menu->title, 3);
    menu->spell_practice = spell_practice_create(g_remembered_player);
    menu->state = 18;
    set_substate(menu, 0);
    if (returning_from_game) update_spell_practice(menu); // 464ed0 reason 5 dispatches state 18 immediately.
}

void enter_player_data(TitleMenu* menu);

void create_data_vm(AnmVm*& slot,AnmResource* resource,int script)
{
    slot=create_vm(resource,script);anm_manage_vm(slot,&slot);
}

// 4694a0: normal-play spell records, filtered by rank and paged ten at a time.
void refresh_data_spells(TitleMenu* menu)
{
    int skipped=0, row=0;
    for(int spell=0;spell<97 && row<10;++spell) {
        const int difficulty=spell<84?spell%4:4;
        if(difficulty!=menu->data_difficulty)continue;
        if(skipped++<menu->data_spell_page*10)continue;
        const uint8_t* all=score_data().character[4]+0x8d0+spell*0xdc;
        const uint8_t* record=score_data().character[menu->data_player]+0x8d0+spell*0xdc;
        const int captures=*reinterpret_cast<const int32_t*>(record+0xc0);
        const int attempts=*reinterpret_cast<const int32_t*>(record+0xc8);
        char number[7], name[193], line[256];
        // The original uses fullwidth digits, suppressing leading zeroes with ideographic spaces.
        for(int digit=0;digit<3;++digit) {
            const int divisor=digit==0?100:digit==1?10:1;
            const int value=(spell+1)/divisor%10;
            number[digit*2]=(digit<2 && (spell+1)<divisor)?'\x81':'\x82';
            number[digit*2+1]=(digit<2 && (spell+1)<divisor)?'\x40':static_cast<char>(0x4f+value);
        }
        number[6]=0;
        const bool seen=*reinterpret_cast<const int32_t*>(all+0xc8)!=0;
        if(seen) {
            std::strcpy(name,reinterpret_cast<const char*>(all));
            size_t length=std::strlen(name);
            while(length<42) { name[length++]='\x81';name[length++]='\x40'; }
            name[length]=0;
        } else {
            for(int i=0;i<21;++i){name[i*2]='\x81';name[i*2+1]='\x48';}name[42]=0;
        }
        std::snprintf(line,sizeof(line),"No.%s %s %4d/%4d",number,name,captures,attempts);
        text_write_texture(menu->data_rows[row++],seen?(captures?0xffff80:0xefefef):0x808080,0,0,0,0,line);
    }
    while(row<10)text_write_texture(menu->data_rows[row++],0xffffffff,0,0,0,0," ");
}

void enter_data_records(TitleMenu* menu)
{
    // 468b10 shares character/rank filters between the score and spell pages.
    menu->data_page=menu->data_selection;
    menu->data_player=0;menu->data_difficulty=1;menu->data_spell_page=0;
    create_data_vm(menu->data_player_vm,menu->anm,0x3d);
    create_data_vm(menu->data_difficulty_vm,menu->anm,0x42);
    constexpr int scripts[]={0x49,0x4a,0x4b,0x4c,0x46,0x47,0x48};
    for(int i=0;i<7;++i)create_data_vm(menu->data_controls[i],menu->anm,scripts[i]);
    if(menu->data_page==1) {
        AnmResource* text=anm_get(0,"text.anm");
        for(int i=0;i<10;++i) {
            create_data_vm(menu->data_rows[i],text,10+i);
            menu->data_rows[i]->flags3|=0x1000u;
        }
        refresh_data_spells(menu);
    }
    create_data_vm(menu->data_heading,menu->anm,0x29);
    menu->state=11;set_substate(menu,1);
}

void close_data_vm(AnmVm*& vm)
{
    if(vm!=nullptr){anm_set_label(vm,1);anm_manage_vm(vm,nullptr);vm=nullptr;}
}

void data_secret_input()
{
    static uint8_t keys[256]{}; // DAT_00570fb0.
    static int cursor=0,time=0; // DAT_00570b94 / DAT_00570b90.
    if(input_state().pressed&0x80103u){cursor=0;time=0;}
    uint8_t previous_keys[256];
    std::memcpy(previous_keys,keys,sizeof(keys));
    const int mode=input_read_keyboard(keys); // 46904d.
    if(mode==2) {
        // 469052 retains this branch; 467740 currently returns only 0 or 1.
        constexpr uint8_t scans[]={30,48,46,32,18,33,34,35,23,36,37,38,50,
                                   49,24,25,16,19,31,20,22,47,17,45,21,44};
        uint8_t converted[256]{};
        for(int letter=0;letter<26;++letter)converted[scans[letter]]=keys['A'+letter];
        std::memcpy(keys,converted,sizeof(keys));
    }
    if(mode==1 || mode==2) {
        uint8_t edges[256];
        for(int key=0;key<256;++key)edges[key]=keys[key]&~previous_keys[key];
        constexpr uint8_t sequence[]={46,38,30,31,31,23,46,38,30,34,18,19}; // 4b7a98.
        if(cursor<12) {
            if(edges[sequence[cursor]]&0x80) {
                ++cursor;time=0;
            } else {
                uint8_t other_keys=0;
                for(int key=0;key<0x39;++key)other_keys|=edges[key];
                if(other_keys&0x80)cursor=0;
            }
        } else {
            achievement_menu_unlock_secret_records();sound_play_se(17);cursor=0;
        }
    }
    if(++time>300)cursor=time=0;
}

void update_data_records(TitleMenu* menu)
{
    if(menu->substate==0){enter_data_records(menu);return;}
    if(menu->substate==1) {if(menu->timer>6)set_substate(menu,2);return;}
    if(menu->substate==3) {
        if(menu->timer>5){close_data_vm(menu->data_heading);menu->state=10;set_substate(menu,0);}
        return;
    }
    const FrameInput input=input_frame();const uint32_t movement=input.pressed|input.repeat;
    const int old_rank=menu->data_difficulty,old_player=menu->data_player;
    if(movement&ACTION_UP){menu->data_difficulty=(menu->data_difficulty+4)%5;anm_interrupt(menu->data_controls[2],2);}
    if(movement&ACTION_DOWN){menu->data_difficulty=(menu->data_difficulty+1)%5;anm_interrupt(menu->data_controls[3],2);}
    if(old_rank!=menu->data_difficulty) {
        sound_play_se(10);close_data_vm(menu->data_difficulty_vm);
        create_data_vm(menu->data_difficulty_vm,menu->anm,0x41+menu->data_difficulty);
        menu->data_spell_page=0;
        if(menu->data_page==1)refresh_data_spells(menu);
    }
    if(movement&ACTION_LEFT){menu->data_player=(menu->data_player+3)%4;anm_interrupt(menu->data_controls[0],2);}
    if(movement&ACTION_RIGHT){menu->data_player=(menu->data_player+1)%4;anm_interrupt(menu->data_controls[1],2);}
    if(old_player!=menu->data_player) {
        sound_play_se(10);close_data_vm(menu->data_player_vm);
        create_data_vm(menu->data_player_vm,menu->anm,0x3d+menu->data_player);
        if(menu->data_page==1)refresh_data_spells(menu);
    }
    if(menu->data_page==1 && (input.pressed&(ACTION_SHOT|ACTION_MENU_OK))) {
        const int pages=menu->data_difficulty==4?2:3;
        menu->data_spell_page=(menu->data_spell_page+1)%pages;
        refresh_data_spells(menu);sound_play_se(7);
    }
    // 469005..469011: retain player 7 despite the native four-player range.
    if(menu->data_difficulty==3 && menu->data_player==7)data_secret_input();
    if(input.pressed&(ACTION_BOMB|ACTION_MENU_CANCEL)) {
        sound_play_se(9);set_substate(menu,3);
        close_data_vm(menu->data_player_vm);close_data_vm(menu->data_difficulty_vm);
        for(AnmVm*& vm:menu->data_controls)close_data_vm(vm);
        for(AnmVm*& vm:menu->data_rows)close_data_vm(vm);
    }
}

// 4698c0: rankings and the character's play count, elapsed time and rank clears.
void render_data_records(const TitleMenu* menu)
{
    if(menu->substate!=2)return;
    text_set_group(0);text_set_life(0);text_set_style(0);text_set_alignment(1,1);text_set_size(1,1);
    const uint8_t* character=score_data().character[menu->data_player];
    if(menu->data_page==0) {
        text_set_shadow(true);
        for(int rank=0;rank<10;++rank) {
            const uint8_t* record=character+0x10+menu->data_difficulty*0x140+rank*0x20;
            const auto timestamp=*reinterpret_cast<const int64_t*>(record+0x10);
            TextPos pos{96.0f,320.0f+36.0f*rank,0};text_set_color(0xffffffffu-rank*16u);
            if(timestamp==0) {
                text_draw_fmt(text_manager(),&pos,"%2d  %s  %9ld%d  ----/--/-- --:--  Stage -  ---%%",rank+1,
                    reinterpret_cast<const char*>(record+6),*reinterpret_cast<const uint32_t*>(record),record[5]);
            } else {
                // Native display uses the low signed 32-bit Unix time with gmtime32.
                const std::time_t time=static_cast<int32_t>(timestamp);const std::tm* utc=std::gmtime(&time);
                char stage[16];if(record[4]==8)std::strcpy(stage,"All    ");
                else if(record[4]==7)std::strcpy(stage,"Extra  ");else std::sprintf(stage,"Stage %d",record[4]);
                text_draw_fmt(text_manager(),&pos,"%2d  %s  %9ld%d  %.4d/%.2d/%.2d %.2d:%.2d  %s  %2.1f%%",rank+1,
                    reinterpret_cast<const char*>(record+6),*reinterpret_cast<const uint32_t*>(record),record[5],
                    utc->tm_year+1900,utc->tm_mon+1,utc->tm_mday,utc->tm_hour,utc->tm_min,stage,
                    *reinterpret_cast<const float*>(record+0x18));
            }
        }
    }
    text_set_color(0xffffffff);
    TextPos pos{656,756,0};text_draw_fmt(text_manager(),&pos,"    %5d",*reinterpret_cast<const int32_t*>(character+0x64c4));
    const uint64_t seconds=*reinterpret_cast<const uint64_t*>(character+0x64c8)/100;
    pos.y=792;text_draw_fmt(text_manager(),&pos,"%3llu:%.2llu:%.2llu",seconds/3600,seconds/60%60,seconds%60);
    pos.y=828;text_draw_fmt(text_manager(),&pos,"    %5d",*reinterpret_cast<const int32_t*>(character+0x64d0+menu->data_difficulty*4));
    text_set_shadow(false);
}

// 4686e0: Player Data's four-item parent selector.
void enter_player_data(TitleMenu* menu)
{
    if(menu->ambient==nullptr)create_ambient(menu);
    close_data_vm(menu->data_heading);close_data_vm(menu->data_choices);
    create_data_vm(menu->data_heading,menu->anm,0x2f);
    create_data_vm(menu->data_choices,menu->anm,0x6d);
    anm_interrupt(menu->data_choices,3);
    anm_set_label(menu->data_choices,menu->data_selection+7);
    menu->state=10;set_substate(menu,1);
}

void update_player_data(TitleMenu* menu)
{
    if(menu->substate==0){enter_player_data(menu);return;}
    if(menu->substate==1) {
        if(menu->timer>6)set_substate(menu,2);
    } else if(menu->substate==2) {
        const FrameInput input=input_frame();const uint32_t movement=input.pressed|input.repeat;
        const int previous=menu->data_selection;
        if(movement&(ACTION_UP|ACTION_LEFT))menu->data_selection=(menu->data_selection+3)%4;
        if(movement&(ACTION_DOWN|ACTION_RIGHT))menu->data_selection=(menu->data_selection+1)%4;
        if(previous!=menu->data_selection) {
            sound_play_se(10);anm_interrupt(menu->data_choices,3);
            anm_set_label(menu->data_choices,menu->data_selection+7);
        }
        if(input.pressed&(ACTION_BOMB|ACTION_MENU_CANCEL)) {
            sound_play_se(9);anm_set_label(menu->data_choices,1);set_substate(menu,4);
        } else if(input.pressed&(ACTION_SHOT|ACTION_MENU_OK)) {
            sound_play_se(7);anm_set_label(menu->data_choices,6);
            set_child_label(menu->data_choices,app_context()->difficulty<4?menu->data_selection+0x31:0x35,2);
            set_substate(menu,3);
        }
    } else if(menu->substate==3 && menu->timer>13) {
        close_data_vm(menu->data_heading);
        if(menu->data_selection==3) {menu->achievements=achievement_menu_create();menu->state=23;}
        else if(menu->data_selection<2){menu->state=11;set_substate(menu,0);}
        else {menu->state=24;set_substate(menu,0);}
    } else if(menu->substate==4 && menu->timer>5) {
        anm_set_label(menu->data_heading,1);
        finish_ambient(menu);
        menu->state=1;set_substate(menu,0); // 468ab9/468ad9: dispatch Main next A8.
    }
}

// 469c80: title state 15, reached after the ending or Extra clear.
void enter_clear_result(TitleMenu* menu)
{
    bgm_play(17);
    menu->title = create_vm(menu->anm, 7);
    anm_manage_vm(menu->title,&menu->title);
    anm_interrupt(menu->title, 3);
    menu->first_entry = false;
    create_ambient(menu);
    menu->result_heading = create_vm(menu->anm, 0x2b);
    anm_manage_vm(menu->result_heading, &menu->result_heading);
    menu->result_player = create_vm(menu->anm, 0x3d + session().player);
    anm_manage_vm(menu->result_player, &menu->result_player);
    menu->result_rank = create_vm(menu->anm, 0x41 + static_cast<int>(session().difficulty));
    anm_manage_vm(menu->result_rank, &menu->result_rank);
    std::memcpy(menu->name, score_data().state + 0xc, 9);
    menu->name_length = 8;
    while (menu->name_length > 0 && menu->name[menu->name_length - 1] == ' ')
        --menu->name_length;
    menu->character = menu->name_length == 0 ? 0 : 90;
    menu->ranking_index = score_insert_ranking(session().player,
        static_cast<int>(session().difficulty), g_status.score, 8, g_status.continues,
        std::time(nullptr), replay_current_slow_rate(), "        ");
    // 469c80 uses stage 8 for ranking, then leaves the title at stage 0.
    app_context()->current_stage = app_context()->start_stage = 0;
    g_status.current_stage = g_status.start_stage = session().stage = 0;
    menu->state = 15;
    set_substate(menu, 1);
}

void finish_clear_result(TitleMenu* menu)
{
    replay_close();
    app_context()->run_cleared = false;
    finish_ambient(menu);
    bgm_play(0);
    menu->state = 1;
    set_substate(menu, 0);
}

ThreadStatus update_title_page(void* context)
{
    auto* menu = static_cast<TitleMenu*>(context);
    if (menu->options != nullptr) {
        if (pause_options_update(menu->options)) {
            // 456fe0: Option owns its destruction; TitleInf observes the
            // cleared global later in this same frame, at A8.
            thread_remove(menu->page_render);
            menu->page_render = nullptr;
            pause_options_destroy(menu->options);
            menu->options = nullptr;
            menu->page_finished = true;
            menu->page_logic = nullptr;
            return THREAD_DONE;
        }
    } else {
        menu->page_finished = pause_help_update(menu->help);
    }
    return THREAD_CONTINUE;
}

ThreadStatus render_title_options(void* context)
{
    pause_options_render(static_cast<TitleMenu*>(context)->options);
    return THREAD_CONTINUE;
}

void update_option_or_manual(TitleMenu* menu)
{
    if (menu->substate == 0) {
        menu->page_finished = false;
        if (menu->state == 3) {
            menu->options = title_options_create();
            menu->page_render = thread_create(render_title_options);
            menu->page_render->flags |= 2;
            thread_set_ctx(menu->page_render, menu);
            thread_set_priority(menu->page_render, 0x50);
            thread_enqueue_render(menu->page_render);
        } else {
            if (menu->ambient == nullptr) create_ambient(menu);
            menu->manual_heading = create_vm(menu->anm, 0x2e);
            menu->help = title_help_create();
        }
        menu->page_logic = thread_create(update_title_page);
        menu->page_logic->flags |= 2;
        thread_set_ctx(menu->page_logic, menu);
        thread_set_priority(menu->page_logic, menu->state == 3 ? 7 : 0xd);
        thread_enqueue_logic(menu->page_logic);
        set_substate(menu, 1);
    } else if (menu->page_finished) {
        if (menu->state == 3) {
            anm_interrupt(menu->title, 2);
            menu->options_return = true;
        } else {
            // 464ed0 waits for Help+124, then retires both title-owned roots.
            finish_ambient(menu);
            anm_set_label(menu->manual_heading, 1);
            anm_manage_vm(menu->manual_heading, nullptr);
            menu->manual_heading = nullptr;
            thread_remove(menu->page_logic);
            menu->page_logic = nullptr;
            pause_help_destroy(menu->help);
            menu->help = nullptr;
        }
        menu->state = 1;
        set_substate(menu, 0);
    }
}

void update_clear_result(TitleMenu* menu)
{
    if (menu->substate == 1) {
        if (menu->timer > 6) set_substate(menu, 2);
        return;
    }
    if (menu->substate == 3) {
        if (menu->timer > 5) {
            anm_set_label(menu->result_heading, 1);
            anm_manage_vm(menu->result_heading, nullptr);
            anm_set_label(menu->result_player, 1);
            anm_manage_vm(menu->result_player, nullptr);
            anm_set_label(menu->result_rank, 1);
            anm_manage_vm(menu->result_rank, nullptr);
            if (g_status.continues == 0) {
                menu->state = 16;
                set_substate(menu, 0);
            } else finish_clear_result(menu);
        }
        return;
    }
    const FrameInput input = input_frame();
    if (menu->ranking_index < 0) {
        if (input.pressed & (ACTION_SHOT | ACTION_MENU_OK | ACTION_BOMB | ACTION_MENU_CANCEL)) {
            sound_play_se(7);
            set_substate(menu, 3);
        }
        return;
    }
    const uint32_t movement = input.pressed | input.repeat;
    const int previous = menu->character;
    if (movement & ACTION_UP) menu->character = (menu->character + 78) % 91;
    if (movement & ACTION_DOWN) menu->character = (menu->character + 13) % 91;
    if (movement & ACTION_LEFT) menu->character += menu->character % 13 == 0 ? 12 : -1;
    if (movement & ACTION_RIGHT) menu->character += menu->character % 13 == 12 ? -12 : 1;
    if (menu->character != previous) sound_play_se(10);
    if (input.pressed & (ACTION_SHOT | ACTION_MENU_OK)) {
        if (menu->character == 90) {
            uint8_t* record = score_data().character[session().player] + 0x10 +
                static_cast<int>(session().difficulty) * 0x140 + menu->ranking_index * 0x20;
            std::memcpy(record + 6, menu->name, 9);
            std::memcpy(score_data().state + 0xc, menu->name, 9);
            set_substate(menu, 3);
        } else if (menu->character == 89) {
            if (menu->name_length == 0) return;
            menu->name[--menu->name_length] = ' ';
        } else {
            const char letter = menu->character == 88 ? ' ' : kNameCharacters[menu->character];
            if (menu->name_length == 8) menu->name[7] = letter;
            else {
                menu->name[menu->name_length++] = letter;
                if (menu->name_length == 8) menu->character = 90;
            }
        }
        sound_play_se(7);
    }
    if ((input.pressed & (ACTION_BOMB | ACTION_MENU_CANCEL)) && menu->name_length != 0) {
        menu->name[--menu->name_length] = ' ';
        sound_play_se(9);
    }
}

void update_replay_page(TitleMenu* menu)
{
    if (menu->substate == 0) {
        // 4646e0 only changes state and resets the substate/timer. The
        // following 467b10/46a5d0 call owns page and ANM initialization.
        if (menu->ambient == nullptr) create_ambient(menu);
        menu->replay = replay_menu_create(menu->state == 12 ?
            ReplayMenuMode::Browse : ReplayMenuMode::ClearSave);
        if (menu->title == nullptr) {
            // 464ed0 return reason 2 enters 467b10 directly in this frame.
            menu->title = create_vm(menu->anm, 7);
            anm_manage_vm(menu->title,&menu->title);
            anm_interrupt(menu->title, 3);
            menu->first_entry = false;
        }
    }
    const ReplayMenuResult result = replay_menu_update(menu->replay);
    if (result.action == ReplayMenuAction::Back) {
        replay_menu_destroy(menu->replay);
        menu->replay = nullptr;
        if (menu->state == 16) finish_clear_result(menu);
        else {
            finish_ambient(menu);
            menu->state = 1;
            set_substate(menu, 0);
        }
    } else if (result.action == ReplayMenuAction::Start) {
        auto* app = app_context();
        app->start_stage = app->current_stage = result.stage;
        // 467f94..468025 publishes the selection before requesting the session;
        // 4615e0 restores the complete stage status later, during loading.
        const ReplayInfo& info = replay_info();
        g_status.current_stage = g_status.start_stage = result.stage;
        g_status.player = info.player;
        g_status.shot = info.shot;
        g_status.difficulty = info.difficulty;
        app->selected_spell = (info.mode_flags & 2) ? info.spell_id : -1;
        g_status.spell_id = app->selected_spell;
        app->next_state = 0xd;
        menu->state = 2;
        set_substate(menu, 0);
    } else {
        const int substate = replay_menu_substate(menu->replay);
        if (menu->substate != substate) set_substate(menu, substate);
    }
}

// 46a260: the title uses the original ranking rows and 13-by-7 name grid.
void render_clear_result(const TitleMenu* menu)
{
    if (menu->substate != 2) return;
    text_set_group(0);
    text_set_life(0);
    text_set_style(0);
    text_set_alignment(1, 1);
    text_set_size(1, 1);
    for (int rank = 0; rank < 10; ++rank) {
        const uint8_t* record = score_data().character[session().player] + 0x10 +
            static_cast<int>(session().difficulty) * 0x140 + rank * 0x20;
        const uint32_t score = *reinterpret_cast<const uint32_t*>(record);
        const int64_t timestamp = *reinterpret_cast<const int64_t*>(record + 0x10);
        TextPos pos{112.0f, 320.0f + 36.0f * rank, 0};
        text_set_color(menu->ranking_index < 0 ? (0xffffffffu - rank * 16u) :
            rank == menu->ranking_index ? 0xffffffffu : 0xff808040u);
        if (timestamp == 0) {
            text_draw_fmt(text_manager(), &pos,
                "%2d  %.8s  %9u%d  ----/--/-- --:--  Stage -  ---%%", rank + 1,
                reinterpret_cast<const char*>(record + 6), score, record[5]);
        } else {
            const std::time_t time = static_cast<std::time_t>(timestamp);
            const std::tm* utc = std::gmtime(&time);
            char stage[16];
            if (record[4] == 8) std::strcpy(stage, "All    ");
            else if (record[4] == 7) std::strcpy(stage, "Extra  ");
            else std::sprintf(stage, "Stage %d", record[4]);
            text_draw_fmt(text_manager(), &pos,
                "%2d  %.8s  %9u%d  %.4d/%.2d/%.2d %.2d:%.2d  %s  %2.1f%%", rank + 1,
                reinterpret_cast<const char*>(record + 6), score, record[5],
                utc->tm_year + 1900, utc->tm_mon + 1, utc->tm_mday, utc->tm_hour, utc->tm_min,
                stage, *reinterpret_cast<const float*>(record + 0x18));
        }
    }
    if (menu->ranking_index >= 0) {
        TextPos pos{184.0f, 320.0f + menu->ranking_index * 36.0f, 0};
        text_set_color(0xffffffffu);
        text_queue_add(text_manager(), &pos, menu->name);
        pos.x += (menu->name_length - (menu->name_length == 8 ? 1 : 0)) * 18.0f;
        text_set_color(0xffffff00u);
        text_queue_add(text_manager(), &pos, "_");
        for (int c = 0; c < 91; ++c) {
            pos = {424.0f + (c % 13) * 36.0f, 720.0f + (c / 13) * 32.0f, 0};
            const char glyph[2] = {c < 88 ? kNameCharacters[c] :
                static_cast<char>(c == 88 ? 0x81 : c == 89 ? 0x7f : 0x80), 0};
            text_set_color(c == menu->character ? 0xffffff00u : 0xff808080u);
            text_queue_add(text_manager(), &pos, glyph);
        }
    }
    text_set_color(0xffffffffu);
}

void update_main_menu(TitleMenu* menu)
{
    switch (menu->substate) {
    case 0:
        enter_main_menu(menu);
        break;
    case 1:
        if (menu->timer == 0x78 && menu->version == nullptr) {
            menu->version = create_vm(menu->anm_v, 0);
            anm_manage_vm(menu->version,&menu->version);
        }
        if (menu->timer > 0x82)
            set_substate(menu, 2);
        break;
    case 2: {
        if (achievement_notice_blocks_title()) return; // 465cf9: show pending unlock notices first.
        trophy_allow_deferred();
        const FrameInput input = input_frame();
        const uint32_t movement = input.pressed | input.repeat;
        const int previous = menu->selection;
        const bool extra_unlocked = menu->extra_unlocked[0] || menu->extra_unlocked[1] ||
            menu->extra_unlocked[2] || menu->extra_unlocked[3];
        if ((movement & ACTION_UP) != 0)
            do { menu->selection = (menu->selection + 9) % 10; }
            while (menu->selection == 1 && !extra_unlocked);
        if ((movement & ACTION_DOWN) != 0)
            do { menu->selection = (menu->selection + 1) % 10; }
            while (menu->selection == 1 && !extra_unlocked);
        if (menu->selection != previous) {
            menu->move_timer = 8;
            sound_play_se(10);
        }
        bool confirm = (input.pressed & (ACTION_MENU_OK | ACTION_SHOT)) != 0;
        if ((input.pressed & (ACTION_MENU_CANCEL | ACTION_BOMB)) != 0) {
            if (menu->selection == 9)
                confirm = true;
            else {
                menu->selection = 9;
                sound_play_se(9);
            }
        }
        if (confirm) {
            sound_play_se(menu->selection == 9 ? 9 : 7);
            menu->confirm_timer = 30;
            if (menu->selection != 9) {
                anm_set_label(menu->logo, 1);
                if(menu->logo)anm_manage_vm(menu->logo,nullptr); // 465aa0 clears +420; its fade remains queued.
                anm_set_label(menu->version, 1);
            }
            set_substate(menu, 4);
        }
        break;
    }
    case 4:
        if (menu->timer > 0x13) {
            if (menu->selection <= 2) {
                session().mode = menu->selection == 2 ? GameMode::Practice : GameMode::Full;
                app_context()->selected_spell = -1;
                app_context()->practice_lives = 0;
                menu->rank_selection = menu->selection == 1 ? 4 : g_remembered_difficulty;
                app_context()->difficulty = menu->rank_selection;
                g_status.difficulty = menu->rank_selection;
                // 465aa0 changes state through 4646e0; 466280 creates the
                // rank page on the following logic frame, from substate 0.
                anm_interrupt(menu->title, 3);
                menu->state = 5;
                set_substate(menu, 0);
            } else if (menu->selection == 3) {
                session().mode = GameMode::SpellPractice;
                enter_spell_practice(menu, false);
            } else if (menu->selection == 4) {
                anm_interrupt(menu->title, 3);
                menu->state = 12;
                set_substate(menu, 0);
            }
            else if(menu->selection==5) {
                anm_interrupt(menu->title,3);menu->data_selection=0;
                menu->state=10;set_substate(menu,0);
            }
            else if (menu->selection == 6) {
                anm_interrupt(menu->title, 3);
                menu->music_room = music_room_create(menu->ambient);
                menu->ambient = nullptr;
                menu->state = 14;
            }
            else if (menu->selection == 7 || menu->selection == 8) {
                anm_interrupt(menu->title, 3);
                menu->state = menu->selection == 7 ? 3 : 0x11;
                set_substate(menu, 0);
            }
            else
                app_context()->next_state = 0x11;
        }
        break;
    }
}

void update_rank_menu(TitleMenu* menu)
{
    switch (menu->substate) {
    case 0:
        enter_rank_menu(menu);
        break;
    case 1:
        if (menu->timer > 6)
            set_substate(menu, 2);
        break;
    case 2: {
        const FrameInput input = input_frame();
        const uint32_t movement = input.pressed | input.repeat;
        const int previous = menu->rank_selection;
        if (menu->rank_selection < 4 && (movement & (ACTION_UP | ACTION_LEFT)) != 0)
            menu->rank_selection = (menu->rank_selection + 3) % 4;
        if (menu->rank_selection < 4 && (movement & (ACTION_DOWN | ACTION_RIGHT)) != 0)
            menu->rank_selection = (menu->rank_selection + 1) % 4;
        if (menu->rank_selection != previous) {
            sound_play_se(10);
            anm_interrupt(menu->rank, 3);
            anm_set_label(menu->rank, menu->rank_selection + 7);
        }
        if ((input.pressed & (ACTION_MENU_CANCEL | ACTION_BOMB)) != 0) {
            sound_play_se(9);
            if(menu->rank) {
                anm_set_label(menu->rank,1);
                anm_manage_vm(menu->rank,nullptr);
            }
            set_substate(menu, 4);
        } else if ((input.pressed & (ACTION_MENU_OK | ACTION_SHOT)) != 0) {
            sound_play_se(7);
            anm_set_label(menu->rank, 6);
            set_child_label(menu->rank, menu->rank_selection + 0x31, 2);
            set_substate(menu, 3);
        }
        break;
    }
    case 3:
        if (menu->timer > 0xd) {
            if(menu->rank_heading) {
                anm_set_label(menu->rank_heading,1);
                anm_manage_vm(menu->rank_heading,nullptr);
            }
            app_context()->difficulty = menu->rank_selection;
            if(menu->rank_selection<4)g_remembered_difficulty=menu->rank_selection; // 466640.
            g_status.difficulty = menu->rank_selection;
            // 46665d/466669 restore the remembered character before the player page.
            menu->player_selection = g_remembered_player;
            g_status.player = g_remembered_player;
            menu->state = 6;
            set_substate(menu, 0);
        }
        break;
    case 4:
        if (menu->timer > 5) {
            if(menu->rank_heading) {
                anm_set_label(menu->rank_heading,1);
                anm_manage_vm(menu->rank_heading,nullptr);
            }
            if(menu->rank_selection<4)g_remembered_difficulty=menu->rank_selection;
            g_status.difficulty = g_remembered_difficulty;
            app_context()->difficulty = g_remembered_difficulty;
            menu->state=1;set_substate(menu,0); // 4666be/4666f4: initializer runs next A8.
            if (menu->rank_selection == 4 || menu->selection == 2) {
                finish_ambient(menu);
            }
        }
        break;
    }
}

void update_player_menu(TitleMenu* menu)
{
    switch (menu->substate) {
    case 0:
        enter_player_menu(menu);
        if (menu->return_reason == 4) {
            // 466a75..466b7c skips confirmation after this frame's player setup.
            anm_interrupt(menu->player, menu->player_selection + 7);
            set_child_label(menu->player, menu->player_selection + 9, 6);
            set_child_label(menu->player, menu->player_selection + 13, 6);
            set_child_label(menu->player, 5, 6);
            set_child_label(menu->player, 6, 6);
            anm_set_label(menu->player_heading, 1);
            menu->state = 8;
            set_substate(menu, 0);
            break;
        }
        [[fallthrough]];
    case 1:
        if (menu->timer > 6)
            set_substate(menu, 2);
        break;
    case 2: {
        const FrameInput input = input_frame();
        const uint32_t movement = input.pressed | input.repeat;
        const int previous_focus = menu->player_focus;
        if (menu->player_focus == 0) {
            if ((movement & ACTION_LEFT) != 0) {
                sound_play_se(10);
                anm_interrupt(menu->player, menu->player_selection + 0x19);
                do { menu->player_selection = (menu->player_selection + 3) % 4; }
                while (menu->rank_selection == 4 && !menu->extra_unlocked[menu->player_selection]);
                anm_set_label(menu->player, menu->player_selection + 0xd);
            }
            if ((movement & ACTION_RIGHT) != 0) {
                sound_play_se(10);
                anm_interrupt(menu->player, menu->player_selection + 0x13);
                do { menu->player_selection = (menu->player_selection + 1) % 4; }
                while (menu->rank_selection == 4 && !menu->extra_unlocked[menu->player_selection]);
                anm_set_label(menu->player, menu->player_selection + 7);
            }
            if ((input.pressed & (ACTION_MENU_OK | ACTION_SHOT)) != 0) {
                sound_play_se(7);
                set_child_label(menu->player, menu->player_selection + 9, 6);
                set_child_label(menu->player, menu->player_selection + 0xd, 6);
                set_child_label(menu->player, 5, 6);
                set_child_label(menu->player, 6, 6);
                set_substate(menu, 3);
                return;
            }
            if ((input.pressed & (ACTION_MENU_CANCEL | ACTION_BOMB)) != 0) {
                sound_play_se(9);
                set_substate(menu, 4);
                return;
            }
        } else {
            if ((input.pressed & (ACTION_MENU_OK | ACTION_SHOT)) != 0) {
                sound_play_se(7);
                card_select_open(menu->cards);
                anm_set_label(menu->player_heading, 1);
                set_substate(menu, 5);
                return;
            }
            if ((input.pressed & (ACTION_MENU_CANCEL | ACTION_BOMB)) != 0)
                menu->player_focus = 0;
        }
        if ((movement & ACTION_UP) != 0)
            menu->player_focus = 0;
        if ((movement & ACTION_DOWN) != 0)
            menu->player_focus = 1;
        if (menu->player_focus != previous_focus) {
            sound_play_se(10);
            const bool card_focus = menu->player_focus != 0;
            anm_interrupt(menu->player, card_focus ? 5 : 4);
            card_select_focus(menu->cards, card_focus);
            show_player_clear_stamps(menu, !card_focus);
        }
        break;
    }
    case 3:
        if (menu->timer == 10) {
            if (menu->selection == 2) {
                // 466b1b/466b26 publish before entering stage selection.
                g_status.player = menu->player_selection;
                g_remembered_player = menu->player_selection;
                app_context()->selected_player = menu->player_selection;
                app_context()->difficulty = menu->rank_selection;
                anm_set_label(menu->player_heading, 1);
                // 466b7c calls 4646e0(8); 467320 initializes on the next frame.
                menu->state = 8;
                set_substate(menu, 0);
                break;
            }
            app_begin_stage_loading();
        }
        if (menu->timer > 0x27) {
            AppContext* app = app_context();
            app->selected_player = menu->player_selection;
            app->difficulty = menu->rank_selection;
            app->start_stage = app->current_stage = menu->rank_selection == 4 ? 7 : 1;
            // 466740 writes these globals before requesting app state 7.
            g_status.player = menu->player_selection;
            g_remembered_player = menu->player_selection; // 466ba1.
            g_status.spell_id = -1;
            g_status.start_stage = g_status.current_stage = app->current_stage;
            const int bank = menu->rank_selection == 4 ? 1 : 0;
            app->initial_card_count = card_profile_deck_count(bank);
            for (int slot = 0; slot < app->initial_card_count; ++slot)
                app->initial_cards[slot] = card_profile_deck_id(bank, slot);
            app->next_state = 7;
            app->selected_spell = -1;
            replay_close();
            session().mode = GameMode::Full;
            menu->state = 2;
            set_substate(menu, 0);
        }
        break;
    case 4:
        if (menu->timer > 5) {
            anm_set_label(menu->player, 1);
            anm_set_label(menu->player_heading, 1);
            card_select_destroy(menu->cards);
            menu->cards = nullptr;
            // 4671c6/467214 retain the current character even on cancellation.
            g_status.player = menu->player_selection;
            g_remembered_player = menu->player_selection;
            menu->state = 5;
            set_substate(menu, 0);
        }
        break;
    case 5:
        if (card_select_closed(menu->cards)) {
            anm_vm_free(menu->player_heading);
            menu->player_heading = create_vm(menu->anm, 0x26);
            anm_manage_vm(menu->player_heading, &menu->player_heading);
            set_substate(menu, 2);
        }
        break;
    }
}

void update_stage_practice(TitleMenu* menu)
{
    switch (menu->substate) {
    case 0:
        enter_stage_practice(menu);
        [[fallthrough]]; // 4673a0 goes to case 1 after resetting the timer.
    case 1:
        if (menu->timer > 10) set_substate(menu, 2);
        break;
    case 2: {
        const FrameInput input = input_frame();
        const uint32_t movement = input.pressed | input.repeat;
        const int previous = menu->practice_selection;
        if (movement & ACTION_UP) menu->practice_selection = (menu->practice_selection + 5) % 6;
        if (movement & ACTION_DOWN) menu->practice_selection = (menu->practice_selection + 1) % 6;
        if (menu->practice_selection != previous) sound_play_se(10);
        if (input.pressed & (ACTION_BOMB | ACTION_MENU_CANCEL)) {
            set_substate(menu, 4);
            sound_play_se(9);
            g_practice_selection = menu->practice_selection;
        } else if (input.pressed & (ACTION_SHOT | ACTION_MENU_OK)) {
            const uint8_t* record = score_data().character[g_status.player + g_status.shot] + 0x12ef0 +
                (g_status.difficulty * 9 + menu->practice_selection + 1) * 8;
            // 467320 tests the reached-stage byte, distinct from the clear byte.
            if (record[5] == 0) {
                sound_play_se(16);
                break;
            }
            set_substate(menu, 3);
            sound_play_se(7);
            sound_play_se(50);
            g_practice_selection = menu->practice_selection;
            app_context()->practice_lives = 0;
            uint8_t keys[256];
            const int keyboard_mode = input_read_keyboard(keys); // 4674cd.
            for (int digit = 1; digit <= 9; ++digit) {
                const int key = keyboard_mode == 0 ? '0' + digit : digit + 1;
                if (keys[key] & 0x80) {
                    app_context()->practice_lives = digit;
                    break;
                }
            }
            bgm_fade(0.05f);
        }
        break;
    }
    case 3:
        if (!stage::effect_manager_ready()) {
            --menu->timer; // 467320 preserves the elapsed count while effect resources load.
            break;
        }
        if (menu->timer == 10) app_begin_stage_loading();
        if (menu->timer > 39) {
            // The separate Practice field retains 402940's saved stage selector.
            menu->state = 2;
            set_substate(menu, 0); // 467672: leave stage selection before requesting play.
            AppContext* app = app_context();
            app->selected_player = menu->player_selection;
            app->difficulty = menu->rank_selection;
            app->selected_spell = -1;
            app->start_stage = app->current_stage = menu->practice_selection + 1;
            app->extra_ending_view = -1; // 467320 clears 4c5f8c when Stage Practice starts.
            g_status.current_stage = app->current_stage; // 46768b.
            g_status.start_stage = app->start_stage; // 467691.
            app->initial_card_count = card_profile_deck_count(2);
            for (int slot = 0; slot < app->initial_card_count; ++slot)
                app->initial_cards[slot] = card_profile_deck_id(2, slot);
            replay_close();
            session().mode = GameMode::Practice;
            app->next_state = 7;
            menu->return_reason = 4; // 4676ac.
            g_practice_selection = menu->practice_selection; // 4676be repeats the early write.
            if (menu->cards != nullptr) {
                card_select_destroy(menu->cards); // 4676c8: before this frame's common tail.
                menu->cards = nullptr;
            }
        }
        break;
    case 4:
        if (menu->timer > 5) {
            if (menu->practice_heading != nullptr) {
                anm_set_label(menu->practice_heading, 1);
                anm_manage_vm(menu->practice_heading, nullptr); // 4676f6 leaves the exit to A22.
            }
            if (menu->cards != nullptr) {
                card_select_destroy(menu->cards);
                menu->cards = nullptr;
            }
            // 46770e changes state before 402990 restores the saved player selector.
            // player_selection stays separate from practice_selection in this port.
            menu->state = 6;
            set_substate(menu, 0);
        }
        break;
    }
}

void render_stage_practice(const TitleMenu* menu)
{
    if ((menu->substate != 2 || menu->timer <= 9) && menu->substate != 3) return;
    text_set_group(0);
    text_set_life(0);
    text_set_alignment(1, 1);
    text_set_size(1, 1);
    text_set_style(7);
    for (int stage = 1; stage <= 6; ++stage) {
        const uint8_t* record = score_data().character[menu->player_selection] + 0x12ef0 +
            (menu->rank_selection * 9 + stage) * 8;
        uint32_t color = 0xff808080;
        if (menu->practice_selection == stage - 1)
            color = record[5] == 0 ? 0xffdfdfdf :
                menu->substate == 3 && menu->timer % 4 > 1 ? 0xff000000 : 0xffffff00;
        text_set_color(color);
        TextPos pos{80, 340.0f + (stage - 1) * 68.0f, 0};
        text_draw_fmt(text_manager(), &pos, "Stage %d", stage);
        pos.x += 288;
        if (record[5] == 0) text_draw_fmt(text_manager(), &pos, "---------");
        else text_draw_fmt(text_manager(), &pos, "%.7u0", *reinterpret_cast<const uint32_t*>(record));
    }
    text_set_style(0);
    text_set_color(0xffffffff);
}

ThreadStatus title_menu_logic_step(void* ctx)
{
    TitleMenu* menu = static_cast<TitleMenu*>(ctx);
    AppContext* app = app_context();
    // 464ed0: the idle clock includes the main menu's opening animation.
    if (menu->state == 1) {
        ++g_demo_idle_frames;
        if (input_state().held != 0) g_demo_idle_frames = 0;
        else if (g_demo_idle_frames >= 0x708) {
            // 402060 strips the original demo/ prefix for DAT lookup.
            static const char* demos[] = {"demo1.rpy", "demo2.rpy", "demo3.rpy", "demo4.rpy"};
            app->demo_playback = true;
            g_demo_saved_difficulty = g_status.difficulty;
            replay_load(demos[g_demo_index], true);
            g_demo_index = (g_demo_index + 1) & 3;
            int stage = 0;
            while (stage < 8 && !replay_has_stage(stage)) ++stage;
            app->start_stage = app->current_stage = stage;
            const ReplayInfo& info = replay_info();
            g_status.current_stage = g_status.start_stage = stage;
            g_status.player = info.player;
            g_status.shot = info.shot;
            g_status.difficulty = info.difficulty;
            app->selected_spell = (info.mode_flags & 2) ? info.spell_id : -1;
            g_status.spell_id = app->selected_spell;
            app->next_state = 0xd;
            g_demo_idle_frames = 0;
        }
    }
    // 00464ed0, +5c48/+5c4c: a newly entered ordinary title requests track 0
    // after 30 menu ticks. Returning from Rank/Player keeps the same request.
    if (menu->music_timer >= 0 && ++menu->music_timer >= 30) {
        // 4650be..465100: this title reset has its own kind3/4 stop and
        // stream-name clear before registration; ordinary 4546a0 does not.
        bgm_stop();bgm_clear_stream_name();
        bgm_play(0);
        menu->music_timer = -1;
    }
    // Main/Rank roots follow their native A22 queue, including label1 exits.
    // Player Data VMs follow their native A22 queue, after TitleInf A8.
    // 464ed0 freezes menu input until the overlaid ending sets flags+1c bit8.
    if(ending_active()) {
        if(ending_finished()) {
            ending_destroy();bgm_play(0);score_data().state[0x26]=1;
        }
        return THREAD_CONTINUE;
    }
    if (menu->state == 0) {
        menu->render_thread->flags |= 2; // 464ed0 enables B4b on its first state dispatch.
        text_loading_stop();
        if (menu->scene != nullptr) {
            anm_vm_free(menu->scene->signature);
            menu->scene->signature = nullptr;
        }
        if (app->demo_playback) {
            // 464ed0 case 0: demo returns to main, restoring the title rank.
            app->demo_playback = false;
            app->difficulty = g_demo_saved_difficulty;
            g_status.difficulty = app->difficulty;
            menu->rank_selection = app->difficulty;
            replay_close();
            session().mode = GameMode::Full;
            if (g_status.difficulty == 4) menu->selection = 1;
            enter_main_menu(menu);
        } else if(app_context()->return_to_achievements) {
            app_context()->return_to_achievements=false;
            menu->selection=5;menu->data_selection=3;
            screen_fade_start(30, ScreenFadeKind::HoldBlack, 0x5b);
            menu->title=create_vm(menu->anm,7);menu->first_entry=false;
            anm_manage_vm(menu->title,&menu->title);
            anm_interrupt(menu->title,3);
            create_ambient(menu);
            menu->achievements=achievement_menu_create();menu->state=23;
            menu->music_timer=0; // 464ed0 reason 6 arms the ordinary 30-tick music reset.
        } else if (app_context()->run_cleared)
            enter_clear_result(menu);
        else if (app_context()->prev_state == 7 && session().mode == GameMode::Replay) {
            // 464ed0 return reason 2 restores Replay, including the selected
            // slot saved by 467b10, and runs its initializer immediately.
            replay_close();
            session().mode = GameMode::Full;
            bgm_stop();bgm_clear_stream_name(); // 464ed0 reason 2 takes the immediate 4650be reset.
            bgm_play(0);
            menu->selection = 4;
            menu->state = 12;
            set_substate(menu, 0);
            update_replay_page(menu);
        }
        else if (app_context()->prev_state == 7 && session().mode == GameMode::Practice) {
            menu->selection = 2;
            menu->rank_selection = app_context()->difficulty;
            menu->player_selection = g_remembered_player;
            menu->return_reason = 4;
            // 465416 runs only the rank initializer now; 46662b leaves state 6/0.
            screen_fade_start(30, ScreenFadeKind::HoldBlack, 0x5b);
            menu->title = create_vm(menu->anm, 7);
            anm_manage_vm(menu->title,&menu->title);
            menu->first_entry = false;
            anm_interrupt(menu->title, 3);
            enter_rank_menu(menu);
            anm_interrupt(menu->rank, menu->rank_selection + 7);
            anm_interrupt(menu->rank, 6);
            if(menu->rank_selection<4)g_remembered_difficulty=menu->rank_selection; // 466624/466640.
            g_status.player = g_remembered_player; // 466669 also runs on return reason 4.
            menu->state = 6;
            set_substate(menu, 0);
            menu->music_timer = 0;
        } else if (app_context()->prev_state == 7 && session().mode == GameMode::SpellPractice) {
            menu->selection = 3;
            // Return reason 5 creates the background root without the main-menu logo.
            screen_fade_start(30, ScreenFadeKind::HoldBlack, 0x5b);
            menu->title = create_vm(menu->anm, 7);
            anm_manage_vm(menu->title,&menu->title);
            menu->first_entry = false;
            enter_spell_practice(menu, true);
            menu->music_timer = 0;
        } else {
            // 464ed0 reason 1 restores the Extra row before the short intro.
            if (!menu->first_entry && g_status.difficulty == 4) menu->selection = 1;
            enter_main_menu(menu);
            menu->music_timer = 0;
        }
    } else if (menu->state == 1) {
        update_main_menu(menu);
    } else if (menu->state == 3 || menu->state == 0x11) {
        update_option_or_manual(menu);
    } else if (menu->state == 5) {
        update_rank_menu(menu);
    } else if (menu->state == 6) {
        update_player_menu(menu);
    } else if (menu->state == 8) {
        update_stage_practice(menu);
    } else if(menu->state==10) {
        update_player_data(menu);
    } else if(menu->state==11) {
        update_data_records(menu);
    } else if(menu->state==24) {
        if(menu->substate==0) {
            menu->cards=card_select_create_catalog();set_substate(menu,1);
        } else if(card_select_catalog_finished(menu->cards)) {
            card_select_destroy(menu->cards);menu->cards=nullptr;menu->state=10;set_substate(menu,0);
        }
    } else if(menu->state==23) {
        if(achievement_menu_update(menu->achievements)) {
            achievement_menu_destroy(menu->achievements);menu->achievements=nullptr;
            menu->state=10;set_substate(menu,0);
        }
    } else if (menu->state >= 18 && menu->state <= 20) {
        update_spell_practice(menu);
    } else if (menu->state == 15) {
        update_clear_result(menu);
    } else if (menu->state == 12 || menu->state == 16) {
        update_replay_page(menu);
    } else if (menu->state == 14 && music_room_update(menu->music_room)) {
        music_room_destroy(menu->music_room);
        menu->music_room = nullptr;
        menu->state=1;set_substate(menu,0); // 46bba4: Main initialization follows next A8.
    }
    if (menu->cards != nullptr)
        card_select_update(menu->cards);
    ++menu->timer;
    // 00464ed0 decrements after the state callback and before B-queue drawing:
    // an arrow change resets to 8, so its first displayed table index is 7.
    if (menu->move_timer > 0)
        --menu->move_timer;
    if (menu->confirm_timer > 0)
        --menu->confirm_timer;
    return THREAD_CONTINUE;
}

ThreadStatus title_menu_render_step(void* ctx)
{
    TitleMenu* menu = static_cast<TitleMenu*>(ctx);
    if(ending_active())return THREAD_CONTINUE;
    if(menu->achievements)achievement_menu_render(menu->achievements);
    if(menu->state==11)render_data_records(menu);
    if (menu->state == 8) render_stage_practice(menu);
    if (menu->spell_practice != nullptr) spell_practice_render(menu->spell_practice);
    if (menu->cards != nullptr)
        card_select_render(menu->cards);
    if (menu->state == 15)
        render_clear_result(menu);
    if (menu->replay != nullptr)
        replay_menu_render(menu->replay);
    if (menu->state != 1 || menu->substate < 2 || menu->substate > 4)
        return THREAD_CONTINUE;

    TextManager* text = text_manager();
    uint8_t* text_fields = reinterpret_cast<uint8_t*>(text);
    // 00465870 centres each string at (510, 200 + 23*i). The ANM projection is
    // 1280x960. The menu positions use the 640x480 base; the large glyphs in
    // ascii.anm already have twice the displayed dimensions (47px high).
    *reinterpret_cast<int32_t*>(text_fields + 0x19250) = 0;
    *reinterpret_cast<int32_t*>(text_fields + 0x19254) = 1;
    text_set_group(0);
    text_set_life(0);
    text_set_size(1.0f, 1.0f);
    for (int i = 0; i < 10; ++i) {
        TextPos pos{1020.0f, 400.0f + 46.0f * i, 0.0f};
        uint32_t main_color = 0xff606030;
        uint32_t outline_color = 0xffffffff;
        if (i == 1 && !(menu->extra_unlocked[0] || menu->extra_unlocked[1] ||
                       menu->extra_unlocked[2] || menu->extra_unlocked[3])) {
            // 0041b1c0: disabled entries retain the original dim outline.
            main_color = 0xff808080;
            outline_color = 0x40ffffff;
        } else if (i == menu->selection) {
            if (menu->move_timer > 0) {
                const float offset = kMenuMoveOffsets[menu->move_timer];
                pos.x += offset;
                pos.y += offset;
            }
            main_color = 0xff000000;
            outline_color = 0xff20d0ff;
            if (menu->confirm_timer != 0) {
                if (menu->confirm_timer % 4 < 2)
                    outline_color = 0xffffff00;
                else {
                    main_color = 0xffffff00;
                    outline_color = 0xffffffff;
                }
            }
        }
        text_set_style(9);
        text_set_color(outline_color);
        text_queue_add(text, &pos, kMenuItems[i]);
        text_set_style(7);
        text_set_color(main_color);
        text_queue_add(text, &pos, kMenuItems[i]);
    }
    *reinterpret_cast<int32_t*>(text_fields + 0x19250) = 1;
    *reinterpret_cast<int32_t*>(text_fields + 0x19254) = 1;
    text_set_size(1.0f, 1.0f);
    text_set_style(0);
    text_set_color(0xffffffff);
    return THREAD_CONTINUE;
}

} // namespace

static AppWorker g_front_worker;
static std::atomic<bool> g_front_ready;
static unsigned front_worker(void*) {
    anm_get(5, "front.anm"); // 43a870 passes the string at 4b65b4.
    g_front_ready = true;
    return 0;
}
void title_wait_foreground() {
    while (!g_front_ready && !(app_context()->runtime_flags & 0x180)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
void title_remember_practice_stage(int stage) { g_practice_selection = stage; }
static unsigned title_worker(void* context) {
    auto* scene = static_cast<TitleScene*>(context);
    scene->signature_resource = anm_get(1, "sig.anm");
    scene->render_thread->flags |= 2;
    card_profile_init();
    scene->signature_ready = 1;
    text_create();
    scene->text_ready = 1;
    anm_get(0, "text.anm");
    sound_load();
    app_join_worker(g_front_worker);
    g_front_ready = false;
    app_start_worker(g_front_worker,front_worker,nullptr);
    card_manager_create();
    stage::effect_manager_load();
    anm_get(27, "trophy.anm");
    scene->ready = true;
    scene->logic_thread->flags |= 2;
    scene->worker.working = 0;
    scene->worker.done = 1;
    return 0;
}
static unsigned menu_worker(void* context) {
    auto* menu = static_cast<TitleMenu*>(context);
    if (!compare_load_enter()) {
        menu->load_result = TitleMenuLoad::Dispatched;
        compare_load_leave();
        return 0;
    }
    menu->anm = anm_get(16, "title.anm");
    if (menu->anm != nullptr) menu->anm_v = anm_get(17, "title_v.anm");
    ending_set_fade_stop(false); // 464bfc: allow the shared screen fade to continue.
    if (menu->anm == nullptr || menu->anm_v == nullptr) {
        storage_log("title: failed to load %s", menu->anm == nullptr ? "title.anm" : "title_v.anm");
        menu->load_result = (app_context()->runtime_flags & 0x800u) != 0
            ? TitleMenuLoad::FailedToTitle : TitleMenuLoad::FailedToExit; // 464c8d–464c9e
    } else {
        input_devices_refresh();
        app_context()->extra_ending_view = -1;
        if (menu->scene != nullptr) {
            while (menu->scene->frames < 180 && !(app_context()->runtime_flags & 0x180))
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        menu->load_result = TitleMenuLoad::Ready;
    }
    menu->worker.working = 0;
    menu->worker.done = 1;
    compare_load_leave();
    return 0;
}

TitleScene* title_scene_create()
{
    anm_set_screen(1280.0f, 960.0f);
    TitleScene* scene = new TitleScene{};
    scene->logic_thread = thread_create(title_logic_step);
    scene->logic_thread->flags &= ~2u;
    thread_set_ctx(scene->logic_thread, scene);
    thread_set_priority(scene->logic_thread, 4);
    thread_enqueue_logic(scene->logic_thread);
    scene->render_thread = thread_create(title_render_step);
    scene->render_thread->flags &= ~2u;
    thread_set_ctx(scene->render_thread, scene);
    thread_set_priority(scene->render_thread, 0x4a);
    thread_enqueue_render(scene->render_thread);
    app_start_worker(scene->worker,title_worker,scene);
    return scene;
}

void title_scene_destroy(TitleScene* scene)
{
    app_join_worker(scene->worker);
    app_join_worker(g_front_worker);
    thread_remove(scene->logic_thread);
    thread_remove(scene->render_thread);
    anm_vm_free(scene->signature);
    if (!scene->signature_retired) anm_release_resource(1);
    delete scene;
}

void title_compare_state(uint32_t& state, uint32_t& substate) {
    auto* menu = static_cast<TitleMenu*>(app_context()->title_menu);
    state = menu ? uint32_t(menu->state) : 0xffffffffu;
    substate = menu ? uint32_t(menu->substate) : 0xffffffffu;
}

bool title_compare_loading() {
    auto* menu = static_cast<TitleMenu*>(app_context()->title_menu);
    if (menu == nullptr || menu->load_result != TitleMenuLoad::Pending) return false;
    auto* scene = static_cast<TitleScene*>(app_context()->title_obj);
    return scene == nullptr || scene->frames >= 180;
}

void title_finish_menu_loading() {
    auto* menu = static_cast<TitleMenu*>(app_context()->title_menu);
    if (menu == nullptr) return;
    const TitleMenuLoad result = menu->load_result;
    if (result == TitleMenuLoad::Pending || result == TitleMenuLoad::Dispatched) return;
    menu->load_result = TitleMenuLoad::Dispatched;
    if (result != TitleMenuLoad::Ready) {
        app_context()->next_state = result == TitleMenuLoad::FailedToTitle ? 2u : 3u;
        return;
    }
    if (menu->scene != nullptr && !menu->scene->signature_retired) {
        // 464b80 retires the signature before publishing A8. SDL textures
        // belong to the main thread, so A1 completes this part of loading.
        anm_release_resource(1);
        menu->scene->signature_retired = true;
    }
    thread_set_enabled(menu->logic_thread, true);
    platform_set_frame_wait_slot(1); // 464c6e
}

TitleMenu* title_menu_create()
{
    app_context()->extra_ending_view=-1; // 464b80 resets the Extra viewer global.
    TitleMenu* menu = new TitleMenu{};
    platform_set_frame_wait_slot(0); // 464cd7
    menu->scene = static_cast<TitleScene*>(app_context()->title_obj);
    menu->rank_selection = g_remembered_difficulty;
    // 464ed0 sets +5c4c bit2 only for startup reason 0 (App 1 -> 4).
    // All game/demo returns recreate the menu with the short intro.
    menu->first_entry = app_context()->prev_state == 1;
    menu->logic_thread = thread_create(title_menu_logic_step);
    menu->logic_thread->flags &= ~2u;
    thread_set_ctx(menu->logic_thread, menu);
    thread_set_priority(menu->logic_thread, 8);
    thread_enqueue_logic(menu->logic_thread);
    menu->render_thread = thread_create(title_menu_render_step);
    menu->render_thread->flags &= ~2u;
    thread_set_ctx(menu->render_thread, menu);
    thread_set_priority(menu->render_thread, 0x4b);
    thread_enqueue_render(menu->render_thread);
    app_start_worker(menu->worker,menu_worker,menu);
    return menu;
}

void title_menu_destroy(TitleMenu* menu)
{
    app_join_worker(menu->worker);
    if(ending_active())ending_destroy();
    thread_remove(menu->logic_thread);
    thread_remove(menu->render_thread);
    // 464e10/464e1d release these slots after both tasks leave the queues.
    // 488da0 marks the VM trees before the resource payload is reclaimed.
    anm_release_resource(16);
    anm_release_resource(17);
    anm_vm_free(menu->title);
    anm_vm_free(menu->logo);
    anm_vm_free(menu->version);
    anm_vm_free(menu->rank);
    anm_vm_free(menu->rank_heading);
    anm_vm_free(menu->player);
    anm_vm_free(menu->player_heading);
    anm_vm_free(menu->result_heading);
    anm_vm_free(menu->result_player);
    anm_vm_free(menu->result_rank);
    anm_vm_free(menu->practice_heading);
    anm_vm_free(menu->data_heading);anm_vm_free(menu->data_choices);
    anm_vm_free(menu->data_player_vm);anm_vm_free(menu->data_difficulty_vm);
    for(AnmVm* vm:menu->data_controls)anm_vm_free(vm);
    for(AnmVm* vm:menu->data_rows)anm_vm_free(vm);
    if(menu->achievements)achievement_menu_destroy(menu->achievements);
    if (menu->spell_practice != nullptr) spell_practice_destroy(menu->spell_practice);
    if (menu->replay != nullptr) replay_menu_destroy(menu->replay);
    if (menu->music_room != nullptr) music_room_destroy(menu->music_room);
    if (menu->page_logic != nullptr) thread_remove(menu->page_logic);
    if (menu->page_render != nullptr) thread_remove(menu->page_render);
    if (menu->options != nullptr) pause_options_destroy(menu->options);
    if (menu->help != nullptr) pause_help_destroy(menu->help);
    anm_vm_free(menu->manual_heading);
    if (menu->ambient != nullptr) {
        // 00464d20 sends label 1; ASCII 19 and its 18 children fade for ten
        // frames under the global ANM task after TitleInf has been destroyed.
        finish_ambient(menu);
    }
    if (menu->cards != nullptr)
        card_select_destroy(menu->cards);
    input_devices_refresh(); // 464e7c: title destruction refreshes discovery again.
    delete menu;
}
