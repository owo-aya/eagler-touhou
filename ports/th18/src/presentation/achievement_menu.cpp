#include "presentation/achievement_menu.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/app.h"
#include "core/game_session.h"
#include "core/input.h"
#include "core/thread.h"
#include "platform/gfx.h"
#include "platform/input.h"
#include "gameplay/score_data.h"
#include "player/player.h"
#include "presentation/anm.h"
#include "presentation/ending.h"
#include "presentation/sound.h"
#include "presentation/text.h"
#include "replay/replay.h"
#include "resources/dat.h"
#include "stage/stage.h"

struct AchievementMenu {
    char text[30][7][256]{}; // 46e230: name, three locked lines, three unlocked lines.
    AnmVm* heading=nullptr;
    AnmVm* words[4]{};
    int selection=0;
    int description=0;
    int description_frame=0;
};

// 464860: shared by the MASTERSDREAM and CLASSICLAGER callers.
void achievement_menu_unlock_secret_records() {
    auto& score=score_data();
    std::memset(score.state+0x16,0x11,16);
    for(int spell=0;spell<97;++spell) {
        int32_t& attempts=*reinterpret_cast<int32_t*>(score.character[4]+0x998+spell*0xdc);
        if(attempts<99999)++attempts;
    }
    for(int player=0;player<4;++player)for(int rank=0;rank<6;++rank) {
        ++*reinterpret_cast<int32_t*>(score.character[player]+0x64d0+rank*4);
        ++*reinterpret_cast<int32_t*>(score.character[player]+0x64ec+rank*4);
        for(int stage=0;stage<8;++stage)score.character[player][0x12efd+rank*0x48+stage*8]=1;
    }
    std::memset(score.state+0xd0,1,56);
}

namespace {
int selected_achievement=0; // DAT_004cf430
uint8_t secret_keys[256]{}; // DAT_005711b0, retained across menu visits.
int secret_cursor=0,secret_time=0; // DAT_00570a84 / DAT_00570a80 persist across menus.
constexpr char locked_name[]="\x81\x48\x81\x48\x81\x48\x81\x48\x81\x48\x81\x48"
                             "\x81\x48\x81\x48\x81\x48\x81\x48\x81\x48\x81\x48";

void read_line(char*& cursor,char* out) {
    char* first=cursor;
    while(*cursor!='\r' && *cursor!='\n')++cursor;
    std::memcpy(out,first,cursor-first);out[cursor-first]=0;
    while(*cursor=='\r' || *cursor=='\n')++cursor;
}

void create_vm(AnmResource* resource, AnmVm*& slot, int script, bool notice) {
    anm_lock();
    auto* vm=anm_vm_alloc(resource);
    anm_vm_bind_script(vm,resource,script);vm->flags3|=0x1000u;
    vm->extra_x=vm->extra_y=vm->extra_z=0.0f;vm->rot_z=0.0f;
    anm_vm_update_self(vm);
    // 405bf0 appends achievement text to the first queue. Only notice sprites use 416a10.
    vm->node_flags=notice ? 4u : 0u;
    anm_queue_add(vm);
    if(notice)vm->flags3&=~0x30000u;
    anm_manage_vm(vm,&slot);
    anm_unlock();
}

// 442450 pushes these ids in award order; 465cf9 pops the most recent id.
int pending_notices[16];
int notice_count;

enum class NoticeState { Enter, Prepare, ReadImage, Open, Close, Done };

struct UnlockNotice {
    int id;
    Thread* logic;
    Thread* render;
    AnmResource* resource;
    AnmVm* background;
    AnmVm* image;
    void* image_data;
    size_t image_size;
    NoticeState state;
    volatile bool image_ready;
    float time;
};

UnlockNotice* unlock_notice;

unsigned load_notice_resource(void* context) {
    auto* notice = static_cast<UnlockNotice*>(context);
    notice->resource = anm_get(0x13, "notice.anm");
    thread_set_enabled(notice->logic, true);
    thread_set_enabled(notice->render, true);
    app_finish_worker();
    return 0;
}

unsigned load_notice_image(void* context) {
    auto* notice = static_cast<UnlockNotice*>(context);
    char name[16];
    std::snprintf(name, sizeof(name), "notice_%02d.png", notice->id);
    notice->image_data = file_read(name, &notice->image_size, false);
    notice->image_ready = true;
    app_finish_worker();
    return 0;
}

// 456810 / 4564b0. The three producers use the notice image branch.
ThreadStatus update_notice(void* context) {
    auto* notice = static_cast<UnlockNotice*>(context);
    const int timer = static_cast<int>(notice->time);
    switch (notice->state) {
    case NoticeState::Enter:
        notice->state = NoticeState::Prepare;
        break;
    case NoticeState::Prepare: {
        // 456520 clears the empty texture before loading the selected image.
        gfx_clear_texture(notice->resource->segment_textures[1]);
        sound_play_se(0x53);
        notice->state = NoticeState::ReadImage;
        notice->time = 0.0f;
        app_start_worker(load_notice_image, notice);
        break;
    }
    case NoticeState::ReadImage:
        if (!notice->image_ready) break;
        anm_load_image(notice->resource, 1, notice->image_data, notice->image_size);
        std::free(notice->image_data);
        notice->image_data = nullptr;
        create_vm(notice->resource, notice->background, 0, true);
        create_vm(notice->resource, notice->image, 4, true);
        notice->state = NoticeState::Open;
        notice->time = 0.0f;
        break;
    case NoticeState::Open:
        if (timer >= 20 && (input_frame().pressed & (ACTION_SHOT | ACTION_MENU_OK))) {
            notice->state = NoticeState::Close;
            notice->time = 0.0f;
            sound_play_se(7);
            anm_set_label(notice->image, 1);
            anm_set_label(notice->background, 1);
        }
        break;
    case NoticeState::Close:
        if (timer >= 30) notice->state = NoticeState::Done;
        break;
    case NoticeState::Done:
        break;
    }
    const float speed = stage::g_speed_scale;
    notice->time += speed > 0.99f && speed < 1.01f ? 1.0f : speed;
    return THREAD_CONTINUE;
}

void secret_input() {
    const auto pressed=input_state().pressed;
    if(pressed&0x80103u){secret_cursor=0;secret_time=0;}
    uint8_t previous_keys[256];
    std::memcpy(previous_keys,secret_keys,sizeof(secret_keys));
    const int mode=input_read_keyboard(secret_keys); // 46d666.
    if(mode==2) {
        // 46d66b retains this branch; 467740 currently returns only 0 or 1.
        constexpr uint8_t scans[]={30,48,46,32,18,33,34,35,23,36,37,38,50,
                                   49,24,25,16,19,31,20,22,47,17,45,21,44};
        uint8_t converted[256]{};
        for(int letter=0;letter<26;++letter)converted[scans[letter]]=secret_keys['A'+letter];
        std::memcpy(secret_keys,converted,sizeof(secret_keys));
    }
    if(mode==1 || mode==2) {
        uint8_t edges[256];
        for(int key=0;key<256;++key)edges[key]=secret_keys[key]&~previous_keys[key];
        constexpr uint8_t sequence[]={50,30,31,20,18,19,31,32,19,18,30,50}; // 4b7a48.
        if(secret_cursor<12) {
            if(edges[sequence[secret_cursor]]&0x80) {
                ++secret_cursor;secret_time=0;
            } else {
                uint8_t other_keys=0;
                for(int key=0;key<0x39;++key)other_keys|=edges[key];
                if(other_keys&0x80)secret_cursor=0;
            }
        } else {
            achievement_menu_unlock_secret_records();sound_play_se(17);secret_cursor=0;
        }
    }
    if(++secret_time>300)secret_cursor=secret_time=0;
}

void update_description(AchievementMenu* menu) {
    const bool unlocked=score_data().state[0x50+menu->description]!=0;
    const int frame=menu->description_frame++;
    if(frame==0) {
        text_write_texture_centered(menu->words[0],0xffffff,0,4,0,
            unlocked?menu->text[menu->description][0]:locked_name);
        anm_set_label(menu->words[0],4);
        for(int i=1;i<4;++i)anm_set_label(menu->words[i],5);
    } else if(frame==3 || frame==5 || frame==7) {
        const int line=(frame-1)/2;
        text_write_texture_centered(menu->words[line],0xffffff,0,4,0,
            menu->text[menu->description][line+(unlocked?3:0)]);
        anm_set_label(menu->words[line],4);
    }
}

}

void achievement_notice_enqueue(int id) {
    pending_notices[notice_count++] = id;
    score_data().state[0x180 + id] = 1;
}

bool achievement_notice_blocks_title() {
    if (unlock_notice != nullptr) {
        if (unlock_notice->state != NoticeState::Done) return true;
        achievement_notice_shutdown();
        return false;
    }
    if (notice_count == 0) return false;
    auto* notice = new UnlockNotice{};
    unlock_notice = notice;
    notice->id = pending_notices[--notice_count];
    // 465cf9: both tasks start disabled; the loader enables them after notice.anm is ready.
    notice->logic = thread_create(update_notice);
    thread_set_enabled(notice->logic, false);
    thread_set_ctx(notice->logic, notice);
    thread_set_priority(notice->logic, 0xd);
    thread_enqueue_logic(notice->logic);
    notice->render = thread_create([](void*) { return THREAD_CONTINUE; });
    thread_set_enabled(notice->render, false);
    thread_set_ctx(notice->render, notice);
    thread_set_priority(notice->render, 0x4e);
    thread_enqueue_render(notice->render);
    app_start_worker(load_notice_resource, notice);
    return true;
}

void achievement_notice_shutdown() {
    if (unlock_notice == nullptr) return;
    auto* notice = unlock_notice;
    app_join_worker();
    thread_remove(notice->logic);
    thread_remove(notice->render);
    anm_vm_free(notice->image);
    anm_vm_free(notice->background);
    anm_release_resource(0x13);
    anm_release_resource(0x1d);
    std::free(notice->image_data);
    delete notice;
    unlock_notice = nullptr;
}

AchievementMenu* achievement_menu_create() {
    auto* menu=new AchievementMenu{};
    size_t size;char* data=static_cast<char*>(dat_read("trophy.txt",&size));
    char* cursor=data;char* end=data+size;
    while(cursor<end && *cursor!='\\') {
        char line[256];
        if(*cursor=='@') {
            read_line(++cursor,line);const int id=std::atoi(line);
            for(int i=0;i<7;++i)read_line(cursor,menu->text[id][i]);
        } else read_line(cursor,line);
    }
    std::free(data);
    menu->selection=menu->description=selected_achievement;
    auto* resource=anm_get(0x10,"title.anm");
    create_vm(resource,menu->heading,0x30,false);
    for(int i=0;i<4;++i)create_vm(resource,menu->words[i],0x69+i,false);
    // 46d320 performs the first description update on the entry tick.
    update_description(menu);
    return menu;
}

bool achievement_menu_update(AchievementMenu* menu, int& substate, int& timer) {
    if(substate==1) {
        const FrameInput input=input_frame();const uint32_t move=input.pressed|input.repeat;
        const int previous=menu->selection;
        if(move&ACTION_UP)menu->selection=(menu->selection+20)%30;
        if(move&ACTION_DOWN)menu->selection=(menu->selection+10)%30;
        if(move&ACTION_LEFT)menu->selection+=menu->selection%10==0?9:-1;
        if(move&ACTION_RIGHT)menu->selection+=menu->selection%10==9?-9:1;
        if(menu->selection!=previous) {
            sound_play_se(10);menu->description=menu->selection;menu->description_frame=0;
        }
        if((input.pressed&(ACTION_SHOT|ACTION_MENU_OK)) &&
           score_data().state[0x50+menu->selection]!=0 && menu->selection<16) {
            sound_play_se(7);bgm_fade(0.5f);
            if(menu->selection<12) {
                ending_create(menu->selection,true);
                return false;
            }
            substate=2;timer=0;
        } else if(input.pressed&(ACTION_BOMB|ACTION_MENU_CANCEL)) {
            substate=3;timer=0;sound_play_se(9);
            anm_set_label(menu->heading,1);
            for(AnmVm* word:menu->words)anm_set_label(word,1);
        }
        if(menu->selection==12)secret_input();
    } else if(substate==2) {
        if(timer==10)app_begin_stage_loading();
        if(timer>39) {
            auto* app=app_context();
            app->selected_player=menu->selection-12;
            g_status.player=app->selected_player;
            g_status.shot=0;
            app->difficulty=g_status.difficulty;
            app->selected_spell=-1;
            app->extra_ending_view=1;
            app->return_to_achievements=true;
            app->start_stage=app->current_stage=7;
            selected_achievement=menu->selection;
            replay_close();session().mode=GameMode::Full;
            app->next_state=7;
        }
    } else if(substate==3 && timer>19) {
        selected_achievement=menu->selection;
        return true;
    }
    if(menu->description_frame<8)update_description(menu);
    return false;
}

void achievement_menu_render(const AchievementMenu* menu) {
    text_set_group(0);text_set_life(0);text_set_style(4);text_set_shadow(true);
    text_set_alignment(1,1);text_set_size(1,1);
    for(int i=0;i<30;++i) {
        TextPos pos{260.0f+76.0f*(i%10),200.0f+68.0f*(i/10),0};
        text_set_color(i==menu->selection?0xffffffffu:0xff707070u);
        text_draw_fmt(text_manager(),&pos,score_data().state[0x50+i]?"%2d":"--",i+1);
    }
    text_set_style(0);text_set_shadow(false);
}

void achievement_menu_destroy(AchievementMenu* menu) {
    anm_vm_free(menu->heading);
    for(AnmVm* word:menu->words)anm_vm_free(word);
    delete menu;
}
