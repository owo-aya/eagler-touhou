#include "cards/card_select.h"

#include <d3d9.h>
#include <algorithm>

#include "cards/card_info.h"
#include "cards/card_manager.h"
#include "core/thread.h"
#include "gameplay/score_data.h"
#include "cards/card_profile.h"
#include "core/input.h"
#include "platform/gfx.h"
#include "presentation/anm.h"
#include "presentation/text.h"
#include "presentation/sound.h"

struct CardSelect {
    bool catalog;
    bool finished;
    int choice;
    Thread* logic_thread;
    Thread* render_thread;
    int bank;
    int state;
    int timer;
    int slot;
    int count;
    int selected;
    int scroll;
    bool focused;
    AnmResource* cards;
    AnmResource* menu;
    AnmResource* text;
    AnmVm* heading;
    AnmVm* slots[256];
    AnmVm* preview[256];
    AnmVm* tiles[256];
    CardId ids[256];
    AnmVm* words[7];
    IDirect3DTexture9* word_texture[7];
    AnmVm* category;
};

namespace {

AnmVm* create_vm(AnmResource* resource, int script, float x, float y, uint32_t queue = 0)
{
    AnmVm* vm = anm_vm_alloc(resource);
    anm_vm_bind_script(vm, resource, script);
    vm->flags3 |= 0x1000u;
    vm->extra_x = x;
    vm->extra_y = y;
    vm->extra_z = 0.0f;
    vm->rot_z = 0.0f;
    anm_vm_update_self(vm);
    vm->node_flags = queue;
    anm_queue_add(vm);
    if (queue != 0) vm->flags3 &= ~0x30000u;
    return vm;
}

AnmVm* create_card(CardSelect* selector, int script, CardId id, float x, float y)
{
    AnmVm* vm = create_vm(selector->cards, script, x, y, 6);
    if(selector->catalog)anm_vm_update_self(vm); // 409030/4091a0 execute again after 409590.
    anm_set_sprite(vm, selector->cards, card_info_by_id(id)->text_name);
    return vm;
}

void free_vm(AnmVm*& vm)
{
    anm_vm_free(vm);
    vm = nullptr;
}

void update_vm(AnmVm* vm)
{
    if (vm != nullptr)
        anm_vm_update(vm);
}

void clear_words(CardSelect* selector)
{
    for (int i = 0; i < 7; ++i) {
        free_vm(selector->words[i]);
        if (selector->word_texture[i] != nullptr) {
            selector->word_texture[i]->Release();
            selector->word_texture[i] = nullptr;
        }
    }
    free_vm(selector->category);
}

void describe_card(CardSelect* selector, CardId id, bool description)
{
    // 00416540: the name is at origin.y + 92 + 310; body begins 188px later.
    for (int i = 0; i < 7; ++i) {
        const int height = i == 0 ? 80 : 40;
        if (selector->words[i] == nullptr) {
            selector->words[i] = create_vm(selector->text, 3 + i, 640.0f,
                                           i == 0 ? (selector->catalog ? 370.0f : 472.0f) :
                                           (selector->catalog ? 558.0f : 660.0f) + (i - 1) * 38.0f, 4);
            gfx_device()->CreateTexture(1024, height, 1, 0, D3DFMT_A4R4G4B4,
                                        D3DPOOL_MANAGED, &selector->word_texture[i], nullptr);
            AnmVm* vm = selector->words[i];
            vm->texture = selector->word_texture[i];
            vm->sprite_w = 1024.0f;
            vm->sprite_h = static_cast<float>(height);
            vm->uv[0][0]=vm->uv[0][1]=0;
        vm->uv[1][0]=vm->uv[2][1]=vm->uv[3][0]=vm->uv[3][1]=1;
        vm->uv[1][1]=vm->uv[2][0]=0;
        }
        const bool known = !selector->catalog || card_profile_unlocked(id);
        constexpr char unknown[]="\x82\xdc\x82\xbe\x8e\xe8\x82\xc9\x93\xfc\x82\xea\x82\xc4\x82\xc8\x82\xa2";
        text_write_texture_centered(selector->words[i], known ? 0x00ffffff : 0x00808080, 0, i == 0 ? 10 : 0, 0,
                                    i == 0 ? (known ? card_name(id) : unknown) : card_description(id, i - 1));
        if (i == 0 || (description && (!selector->catalog || card_profile_unlocked(id))))
            selector->words[i]->flags2 |= 2u;
        else
            selector->words[i]->flags2 &= ~2u;
    }
    if (selector->category == nullptr)
        selector->category = create_vm(selector->menu, 5, 640.0f, selector->catalog ? 220.0f : 322.0f, 4);
    const int category = card_info_by_id(id)->category;
    if (category == 4 || (selector->catalog && !card_profile_unlocked(id)))
        selector->category->flags2 &= ~2u;
    else {
        anm_set_sprite(selector->category, selector->menu, category + 5);
        selector->category->flags2 |= 2u;
        anm_set_label(selector->category, 2);
    }
}

void clear_cards(CardSelect* selector)
{
    for (AnmVm*& slot : selector->slots)
        free_vm(slot);
    for (AnmVm*& preview : selector->preview)
        free_vm(preview);
    for (AnmVm*& tile : selector->tiles)
        free_vm(tile);
}

void build_small_slots(CardSelect* selector, bool expanded)
{
    const int count = card_profile_deck_count(selector->bank);
    float spacing = expanded ? 100.0f : 80.0f;
    float span = spacing * (count - 1);
    if (span > 512.0f) {
        span = 512.0f;
        spacing = span / (count - 1);
    }
    float x = (expanded ? 640.0f : 980.0f) - span * 0.5f;
    for (int slot = 0; slot < count; ++slot) {
        free_vm(selector->slots[slot]);
        selector->slots[slot] = create_card(selector, 12,
            card_profile_deck_id(selector->bank, slot), x, expanded ? 86.0f : 760.0f);
        if (expanded) {
            anm_interrupt(selector->slots[slot], 7);
            anm_interrupt(selector->slots[slot], 22);
        }
        x += spacing;
    }
}

void build_slot_view(CardSelect* selector)
{
    clear_cards(selector);
    const int count = card_profile_deck_count(selector->bank);
    for (int slot = 0; slot < count; ++slot)
        selector->preview[slot] = create_card(selector, 13,
            card_profile_deck_id(selector->bank, slot), 640.0f, 294.0f);
    anm_interrupt(selector->preview[selector->slot], 2);
    anm_interrupt(selector->preview[selector->slot], 20);
    if (selector->slot + 1 < count)
        anm_interrupt(selector->preview[selector->slot + 1], 21);
    if (selector->slot > 0)
        anm_interrupt(selector->preview[selector->slot - 1], 19);
    build_small_slots(selector, true);
    anm_interrupt(selector->slots[selector->slot], 2);
    describe_card(selector, card_profile_deck_id(selector->bank, selector->slot), true);
    selector->state = 8;
    selector->timer = 0;
}

void build_grid(CardSelect* selector)
{
    clear_cards(selector);
    selector->count = 0;
    const CardId* order = card_profile_order();
    for (int i = 0; i < 57; ++i) {
        const CardId id = order[i];
        if (card_info_by_id(id)->unk_20 != 0 && card_profile_unlocked(id))
            selector->ids[selector->count++] = id;
    }
    selector->selected = 0;
    for (int i = 0; i < selector->count; ++i) {
        const CardId id = selector->ids[i];
        selector->preview[i] = create_card(selector, 13, id, 640.0f, 294.0f);
        selector->tiles[i] = create_card(selector, 12, id,
                                       238.0f + (i % 10) * 90.0f,
                                       634.0f + (i / 10) * 120.0f);
        anm_interrupt(selector->tiles[i], 8);
        anm_interrupt(selector->tiles[i], 22);
        if (id == card_profile_deck_id(selector->bank, selector->slot))
            selector->selected = i;
    }
    // 00415b70 positions a retained selection in the middle visible row.
    // Repeated label9 adjusts the script's cached destination before it ticks.
    int row = selector->selected / 10 - 1;
    if (row < 0)
        row = 0;
    else
        row = std::min(row, selector->count / 10 - 2);
    for (int i = 0; i < selector->count; ++i)
        if (i / 10 < row)
            anm_interrupt(selector->tiles[i], 16);
    for (int n = 0; n < row; ++n) {
        for (int i = 0; i < selector->count; ++i) {
            anm_interrupt(selector->tiles[i], 9);
            if (i / 10 == 0)
                anm_interrupt(selector->tiles[i], 11);
            else if (i / 10 == row + 2)
                anm_interrupt(selector->tiles[i], 12);
        }
    }
    selector->scroll = row;
    anm_interrupt(selector->preview[selector->selected], 2);
    anm_interrupt(selector->tiles[selector->selected], 2);
    describe_card(selector, selector->ids[selector->selected], false);
    selector->state = 9;
    selector->timer = 0;
}

void move_slot(CardSelect* selector, int direction)
{
    const int previous = selector->slot;
    const int count = card_profile_deck_count(selector->bank);
    selector->slot = std::clamp(previous + direction, 0, count - 1);
    if (selector->slot == previous)
        return;
    sound_play_se(10);
    anm_set_label(selector->slots[previous], 3);
    anm_set_label(selector->slots[selector->slot], 2);
    const int current = selector->slot;
    if (direction > 0) {
        if (current + 1 < count) anm_set_label(selector->preview[current + 1], 17);
        anm_set_label(selector->preview[current], 15);
        if (current > 0) anm_set_label(selector->preview[current - 1], 11);
        if (current > 1) anm_set_label(selector->preview[current - 2], 13);
    } else {
        if (current > 0) anm_set_label(selector->preview[current - 1], 18);
        anm_set_label(selector->preview[current], 16);
        if (current + 1 < count) anm_set_label(selector->preview[current + 1], 12);
        if (current + 2 < count) anm_set_label(selector->preview[current + 2], 14);
    }
    describe_card(selector, card_profile_deck_id(selector->bank, current), true);
}

void move_grid(CardSelect* selector, int direction)
{
    const int previous = selector->selected;
    int current = previous;
    if (direction == -1) {
        if (current % 10 == 0)
            current = current / 10 < selector->count / 10 ? current + 9 : selector->count - 1;
        else
            --current;
    } else if (direction == 1) {
        if (current == selector->count - 1)
            current = selector->count / 10 * 10;
        else
            current += current % 10 == 9 ? -9 : 1;
    } else if (direction == -10 && current >= 10)
        current -= 10;
    else if (direction == 10 && current + 10 < selector->count)
        current += 10;
    if (previous == current)
        return;
    sound_play_se(10);
    if (direction == 10)
        anm_set_label(selector->preview[previous], 8);
    else
        anm_interrupt(selector->preview[previous], direction < 0 ? 7 : 8);
    anm_interrupt(selector->tiles[previous], 3);
    selector->selected = current;
    if (direction == 10)
        anm_set_label(selector->preview[current], 10);
    else
        anm_interrupt(selector->preview[current], direction < 0 ? 9 : 10);
    anm_interrupt(selector->tiles[current], 2);
    describe_card(selector, selector->ids[current], false);
    int row = selector->scroll;
    const int selected_row = current / 10;
    if (selected_row < row + 1)
        row = std::max(0, selected_row - 1);
    else if (selected_row >= row + 2)
        row = std::min(selected_row - 1, selector->count / 10 - 2);
    if (row != selector->scroll) {
        for (int i = 0; i < selector->count; ++i) {
            anm_interrupt(selector->tiles[i], row > selector->scroll ? 9 : 10);
            if (i / 10 == (row > selector->scroll ? selector->scroll : selector->scroll + 2))
                anm_interrupt(selector->tiles[i], 11);
            else if (i / 10 == (row > selector->scroll ? row + 2 : row))
                anm_interrupt(selector->tiles[i], 12);
        }
        selector->scroll = row;
    }
}


// 413810 mode 1: the Player Data card browser shares CardMenu resources but
// never edits a starting deck. Its A7/B80 tasks precede TitleInf's A8 task.
void catalog_state(CardSelect* selector, int state)
{
    selector->state=state;selector->timer=0;
}

void catalog_choice(CardSelect* selector)
{
    clear_cards(selector);clear_words(selector);free_vm(selector->heading);
    selector->heading=create_vm(selector->menu,4,640.0f,60.0f);
    anm_set_label(selector->heading,selector->choice+7);
    // 413af0 -> 488fa0: replace "equip cards" with the inventory-view graphic.
    anm_set_sprite(anm_find_child(selector->heading,1,0),selector->menu,15);
    selector->count=card_manager_card_count();
    float spacing=100.0f,span=spacing*(selector->count-1);
    if(span>512.0f){span=512.0f;spacing=span/(selector->count-1);}
    float x=640.0f-span*0.5f;
    for(int i=0;i<selector->count;++i) {
        selector->slots[i]=create_card(selector,12,static_cast<CardId>(card_manager_card_at(i)->id),x,290.0f);
        anm_interrupt(selector->slots[i],22);x+=spacing;
    }
    catalog_state(selector,1);
}

void catalog_describe(CardSelect* selector, CardId id, bool description)
{
    describe_card(selector,id,description);
    if(!description)selector->category->flags2&=~2u;
}

void catalog_owned(CardSelect* selector)
{
    clear_cards(selector);clear_words(selector);
    selector->count=card_manager_card_count();
    if(selector->count==0) {
        // 4162b0's empty inventory message is the same dynamic name sprite.
        selector->words[0]=create_vm(selector->text,3,640.0f,430.0f,4);
        gfx_device()->CreateTexture(1024,80,1,0,D3DFMT_A4R4G4B4,D3DPOOL_MANAGED,&selector->word_texture[0],nullptr);
        auto* word=selector->words[0];word->texture=selector->word_texture[0];
        word->sprite_w=1024;word->sprite_h=80;word->uv[0][0]=word->uv[0][1]=0;
        word->uv[1][0]=word->uv[2][1]=word->uv[3][0]=word->uv[3][1]=1;
        word->uv[1][1]=word->uv[2][0]=0;
        selector->category=create_vm(selector->menu,5,640.0f,220.0f,4);
        text_write_texture_centered(selector->words[0],0xffffff,0,10,0,
            "\x89\xbd\x82\xe0\x8e\x9d\x82\xc1\x82\xc4\x82\xa2\x82\xdc\x82\xb9\x82\xf1\x81\x49");
        selector->category->flags2&=~2u;
        catalog_state(selector,5);return;
    }
    float spacing=100.0f,span=spacing*(selector->count-1);
    if(span>512.0f){span=512.0f;spacing=span/(selector->count-1);}
    float x=640.0f-span*0.5f;
    for(int i=0;i<selector->count;++i) {
        selector->ids[i]=static_cast<CardId>(card_manager_card_at(i)->id);
        selector->slots[i]=create_card(selector,12,selector->ids[i],x,76.0f);
        anm_interrupt(selector->slots[i],7);anm_interrupt(selector->slots[i],22);
        selector->preview[i]=create_card(selector,13,selector->ids[i],640.0f,284.0f);
        x+=spacing;
    }
    anm_interrupt(selector->slots[selector->slot],2);
    anm_interrupt(selector->preview[selector->slot],2);
    anm_interrupt(selector->preview[selector->slot],20);
    if(selector->slot+1<selector->count)anm_interrupt(selector->preview[selector->slot+1],21);
    if(selector->slot>0)anm_interrupt(selector->preview[selector->slot-1],19);
    // 413af0 copies origin and adds92 before the owned-card description.
    catalog_describe(selector,selector->ids[selector->slot],true);
    for(int i=0;i<7;++i)selector->words[i]->extra_y+=92.0f;
    selector->category->extra_y+=92.0f;
    catalog_state(selector,4);
}

void catalog_grid(CardSelect* selector)
{
    clear_cards(selector);clear_words(selector);selector->count=56;
    const CardId* order=card_profile_order();
    for(int i=0;i<56;++i) {
        selector->ids[i]=order[i];
        const CardId shown=card_profile_unlocked(order[i])?order[i]:Back;
        selector->preview[i]=create_card(selector,13,shown,640.0f,210.0f);
        selector->tiles[i]=create_card(selector,12,shown,238.0f+(i%10)*90.0f,560.0f+(i/10)*120.0f);
        anm_interrupt(selector->tiles[i],8);anm_interrupt(selector->tiles[i],22);
    }
    int row=selector->selected/10-1;
    if(row<0)row=0;else row=std::min(row,3);
    for(int i=0;i<56;++i)if(i/10<row)anm_interrupt(selector->tiles[i],16);
    for(int n=0;n<row;++n)for(int i=0;i<56;++i) {
        anm_interrupt(selector->tiles[i],9);
        if(i/10==0)anm_interrupt(selector->tiles[i],11);
        else if(i/10==row+2)anm_interrupt(selector->tiles[i],12);
    }
    selector->scroll=row;
    anm_interrupt(selector->preview[selector->selected],10);
    anm_interrupt(selector->tiles[selector->selected],2);
    catalog_describe(selector,selector->ids[selector->selected],false);
    catalog_state(selector,6);
}

void catalog_move_owned(CardSelect* selector,int direction)
{
    const int previous=selector->slot;
    selector->slot=std::clamp(previous+direction,0,selector->count-1);
    const int current=selector->slot;
    // Native applies the slot label even when the selection hits its bound.
    anm_set_label(selector->slots[previous],3);anm_set_label(selector->slots[current],2);
    if(current==previous)return;
    if(direction>0) {
        if(current+1<selector->count)anm_set_label(selector->preview[current+1],17);
        anm_set_label(selector->preview[current],15);
        if(current>0)anm_set_label(selector->preview[current-1],11);
        if(current>1)anm_set_label(selector->preview[current-2],13);
    } else {
        if(current>0)anm_set_label(selector->preview[current-1],18);
        anm_set_label(selector->preview[current],16);
        if(current+1<selector->count)anm_set_label(selector->preview[current+1],12);
        if(current+2<selector->count)anm_set_label(selector->preview[current+2],14);
    }
}

void catalog_move_grid(CardSelect* selector,int direction)
{
    const int previous=selector->selected;
    int current=previous;
    if(direction==-1)current=current%10==0?(current/10<5?current+9:55):current-1;
    else if(direction==1)current=current==55?50:current%10==9?current-9:current+1;
    else if(direction==-10 && current>=10)current-=10;
    else if(direction==10 && current+10<56)current+=10;
    // Left/right trigger their card animations at row boundaries too; up/down
    // only animate when the destination exists. Down is the deferred-label path.
    if(direction==-10 && current==previous)return;
    if(direction==10 && current==previous)return;
    if(direction==10)anm_set_label(selector->preview[previous],8);
    else anm_interrupt(selector->preview[previous],direction<0?7:8);
    anm_interrupt(selector->tiles[previous],3);
    selector->selected=current;
    if(direction==10)anm_set_label(selector->preview[current],10);
    else anm_interrupt(selector->preview[current],direction<0?9:10);
    anm_interrupt(selector->tiles[current],2);
}

void catalog_scroll(CardSelect* selector)
{
    int row=selector->scroll;const int selected_row=selector->selected/10;
    if(selected_row<row+1)row=std::max(0,selected_row-1);
    else if(selected_row>=row+2)row=std::min(selected_row-1,3);
    if(row==selector->scroll)return;
    for(int i=0;i<56;++i) {
        anm_interrupt(selector->tiles[i],row>selector->scroll?9:10);
        if(i/10==(row>selector->scroll?selector->scroll:selector->scroll+2))anm_interrupt(selector->tiles[i],11);
        else if(i/10==(row>selector->scroll?row+2:row))anm_interrupt(selector->tiles[i],12);
    }
    selector->scroll=row;
}

ThreadStatus catalog_logic(void* context)
{
    auto* selector=static_cast<CardSelect*>(context);
    if(selector->finished)return THREAD_CONTINUE;
    const int initial_state=selector->state;
    const FrameInput input=input_frame();const uint32_t movement=input.pressed|input.repeat;
    const bool confirm=(input.pressed&(ACTION_SHOT|ACTION_MENU_OK))!=0;
    const bool cancel=(input.pressed&(ACTION_BOMB|ACTION_MENU_CANCEL))!=0;
    switch(selector->state) {
    case 0:catalog_choice(selector);break;
    case 1:if(selector->timer>=7)catalog_state(selector,2);break;
    case 2: {
        const int previous=selector->choice;
        if(movement&ACTION_UP)selector->choice=(selector->choice+2)%3;
        if(movement&ACTION_DOWN)selector->choice=(selector->choice+1)%3;
        if(previous!=selector->choice){sound_play_se(10);anm_set_label(selector->heading,selector->choice+7);}
        if(cancel || (confirm && selector->choice==2)){sound_play_se(9);catalog_state(selector,10);}
        else if(confirm) {
            sound_play_se(7);catalog_state(selector,3);
            anm_set_label(anm_find_child(selector->heading,selector->choice==0?1:2,0),6);
        }
        break;
    }
    case 3:
        if(selector->timer>=31) {
            anm_set_label(selector->heading,1);
            if(selector->choice==0)catalog_owned(selector);else catalog_grid(selector);
        }
        break;
    case 4: {
        const int previous=selector->slot;
        if(movement&ACTION_RIGHT)catalog_move_owned(selector,1);
        if(movement&ACTION_LEFT)catalog_move_owned(selector,-1);
        if(previous!=selector->slot) {
            sound_play_se(10);catalog_describe(selector,selector->ids[selector->slot],true);
            // describe_card retains VM origins, matching the owned-card +92 base.
        }
        if(cancel){sound_play_se(9);catalog_state(selector,0);clear_cards(selector);clear_words(selector);}
        break;
    }
    case 5:
        if(confirm||cancel){sound_play_se(9);catalog_state(selector,0);clear_words(selector);}
        break;
    case 6: {
        const int previous=selector->selected;
        if(movement&ACTION_LEFT)catalog_move_grid(selector,-1);
        if(movement&ACTION_RIGHT)catalog_move_grid(selector,1);
        if(movement&ACTION_UP)catalog_move_grid(selector,-10);
        if(movement&ACTION_DOWN)catalog_move_grid(selector,10);
        if(previous!=selector->selected){sound_play_se(10);catalog_describe(selector,selector->ids[selector->selected],false);catalog_scroll(selector);}
        if(confirm) {
            sound_play_se(7);catalog_state(selector,7);
            for(int i=0;i<56;++i)selector->tiles[i]->flags2&=~2u;
            catalog_describe(selector,selector->ids[selector->selected],true);
        }
        // Native confirm and cancel are separate branches on the same frame.
        if(cancel){sound_play_se(9);catalog_state(selector,0);clear_cards(selector);clear_words(selector);}
        break;
    }
    case 7: {
        const int previous=selector->selected;
        if((movement&ACTION_LEFT) && selector->selected>0) {
            anm_interrupt(selector->tiles[selector->selected],3);anm_interrupt(selector->preview[selector->selected],7);
            --selector->selected;anm_interrupt(selector->tiles[selector->selected],2);anm_interrupt(selector->preview[selector->selected],9);
        }
        if((movement&ACTION_RIGHT) && selector->selected<55) {
            anm_interrupt(selector->tiles[selector->selected],3);anm_interrupt(selector->preview[selector->selected],8);
            ++selector->selected;anm_interrupt(selector->tiles[selector->selected],2);anm_interrupt(selector->preview[selector->selected],10);
        }
        if(previous!=selector->selected){sound_play_se(10);catalog_describe(selector,selector->ids[selector->selected],true);catalog_scroll(selector);}
        if(cancel) {
            sound_play_se(9);catalog_state(selector,6);
            for(int i=0;i<56;++i)selector->tiles[i]->flags2|=2u;
            catalog_describe(selector,selector->ids[selector->selected],false);
        }
        break;
    }
    case 10:if(selector->timer>=10)selector->finished=true;break;
    }
    // Original CardMenu only schedules state; the A11/A22 ANM tasks advance
    // its queued VMs after A7, including VMs created during this callback.
    if(initial_state==0 || (initial_state==3 && selector->state!=3)) {
        if(selector->heading)anm_manage_vm(selector->heading,&selector->heading);
        for(AnmVm*& vm:selector->slots)if(vm)anm_manage_vm(vm,&vm);
        for(AnmVm*& vm:selector->preview)if(vm)anm_manage_vm(vm,&vm);
        for(AnmVm*& vm:selector->tiles)if(vm)anm_manage_vm(vm,&vm);
        for(AnmVm*& vm:selector->words)if(vm)anm_manage_vm(vm,&vm);
        if(selector->category)anm_manage_vm(selector->category,&selector->category);
    }
    ++selector->timer;return THREAD_CONTINUE;
}

ThreadStatus catalog_render(void*) {return THREAD_CONTINUE;}

} // namespace

CardSelect* card_select_create(int bank)
{
    CardSelect* selector = new CardSelect{};
    selector->bank = bank;
    selector->state = 11;
    selector->cards = anm_get(0x1f, "abcard.anm");
    selector->menu = anm_get(0x20, "abmenu.anm");
    selector->text = anm_get(0, "text.anm");
    return selector;
}

CardSelect* card_select_create_catalog()
{
    CardSelect* selector=new CardSelect{};selector->catalog=true;
    selector->cards=anm_get(0x1f,"abcard.anm");selector->menu=anm_get(0x20,"abmenu.anm");selector->text=anm_get(0,"text.anm");
    selector->logic_thread=thread_create(catalog_logic);selector->logic_thread->flags|=2;
    thread_set_ctx(selector->logic_thread,selector);thread_set_priority(selector->logic_thread,7);thread_enqueue_logic(selector->logic_thread);
    selector->render_thread=thread_create(catalog_render);selector->render_thread->flags|=2;
    thread_set_ctx(selector->render_thread,selector);thread_set_priority(selector->render_thread,80);thread_enqueue_render(selector->render_thread);
    return selector;
}

bool card_select_catalog_finished(const CardSelect* selector){return selector->finished;}

void card_select_destroy(CardSelect* selector)
{
    if(selector->catalog){thread_remove(selector->logic_thread);thread_remove(selector->render_thread);}
    clear_cards(selector);
    clear_words(selector);
    free_vm(selector->heading);
    if(selector->catalog)score_save();
    delete selector;
}

void card_select_focus(CardSelect* selector, bool focused)
{
    selector->focused = focused;
    if (selector->heading != nullptr) {
        anm_set_label(selector->heading, focused ? 2 : 3);
        for (int i = 0; i < card_profile_deck_count(selector->bank); ++i)
            if (selector->slots[i] != nullptr)
                anm_set_label(selector->slots[i], focused ? 4 : 5);
    }
}

void card_select_open(CardSelect* selector)
{
    // 00466740 forces 00413af0 state 3's timer to 31, bypassing the generic
    // card-menu choices and entering the selected starting-deck bank directly.
    anm_set_label(selector->heading, 1);
    selector->state = 3;
    selector->timer = 31;
}

void card_select_stage_select(CardSelect* selector)
{
    // 467320: move the collapsed deck heading into its stage-select position.
    anm_set_label(selector->heading, 27);
}

bool card_select_closed(const CardSelect* selector) { return selector->state > 10; }

void card_select_update(CardSelect* selector)
{
    if(selector->catalog)return;
    update_vm(selector->heading);
    for (AnmVm* vm : selector->slots) update_vm(vm);
    for (AnmVm* vm : selector->preview) update_vm(vm);
    for (AnmVm* vm : selector->tiles) update_vm(vm);
    for (AnmVm* vm : selector->words) update_vm(vm);
    update_vm(selector->category);
    const FrameInput input = input_frame();
    const uint32_t movement = input.pressed | input.repeat;
    const bool confirm = (input.pressed & (ACTION_SHOT | ACTION_MENU_OK)) != 0;
    const bool cancel = (input.pressed & (ACTION_BOMB | ACTION_MENU_CANCEL | ACTION_CARD)) != 0;
    switch (selector->state) {
    case 11:
        free_vm(selector->heading);
        selector->heading = create_vm(selector->menu, 15, 0.0f, 0.0f);
        build_small_slots(selector, false);
        if (selector->focused) {
            card_select_focus(selector, true);
            for (int i = 0; i < 10; ++i) {
                anm_vm_update(selector->heading);
                for (AnmVm* vm : selector->slots) update_vm(vm);
            }
        }
        selector->state = 12;
        selector->timer = 0;
        break;
    case 12:
        if (selector->timer >= 7)
            selector->state = 13;
        break;
    case 3:
        if (selector->timer >= 31)
            build_slot_view(selector);
        break;
    case 8:
        if ((movement & ACTION_RIGHT) != 0) move_slot(selector, 1);
        if ((movement & ACTION_LEFT) != 0) move_slot(selector, -1);
        if (confirm) {
            sound_play_se(7);
            build_grid(selector);
        } else if (cancel) {
            sound_play_se(9);
            clear_cards(selector);
            clear_words(selector);
            selector->state = 14;
            selector->timer = 0;
        }
        break;
    case 9:
        if ((movement & ACTION_LEFT) != 0) move_grid(selector, -1);
        if ((movement & ACTION_RIGHT) != 0) move_grid(selector, 1);
        if ((movement & ACTION_UP) != 0) move_grid(selector, -10);
        if ((movement & ACTION_DOWN) != 0) move_grid(selector, 10);
        if (confirm) {
            const CardId id = selector->ids[selector->selected];
            bool duplicate = false;
            for (int i = 0; i < card_profile_deck_count(selector->bank); ++i)
                if (i != selector->slot && id != Null && card_profile_deck_id(selector->bank, i) == id)
                    duplicate = true;
            if (!duplicate) {
                sound_play_se(7);
                card_profile_set_deck_card(selector->bank, selector->slot, id);
                build_slot_view(selector);
            } else sound_play_se(16);
        } else if (cancel) {
            sound_play_se(9);
            build_slot_view(selector);
        }
        break;
    case 14:
        if (selector->timer >= 10) {
            selector->state = 11;
            selector->timer = 0;
        }
        break;
    }
    ++selector->timer;
}

void card_select_render(CardSelect* selector)
{
    if(selector->catalog)return;
    if (selector->state != 8 && selector->state != 9)
        return;
    uint8_t* fields = reinterpret_cast<uint8_t*>(text_manager());
    *reinterpret_cast<int32_t*>(fields + 0x19250) = 0;
    text_set_life(0);
    // 00415e00 labels every nonempty equipped card in the carry grid.
    if (selector->state == 9) {
        *reinterpret_cast<int32_t*>(fields + 0x19254) = 0;
        text_set_size(0.5f, 0.5f);
        for (int slot = 0; slot < card_profile_deck_count(selector->bank); ++slot) {
            const CardId id = card_profile_deck_id(selector->bank, slot);
            if (id == Null)
                continue;
            int index = 0;
            for (int i = 0; i < selector->count; ++i)
                if (selector->ids[i] == id)
                    index = i;
            AnmVm* tile = selector->tiles[index];
            const uint32_t alpha = tile->color & 0xff000000u;
            TextPos label{tile->pos_x + tile->extra_x,
                          tile->pos_y + tile->extra_y + 36.0f, 0.0f};
            text_set_style(8);
            text_set_color(alpha);
            text_draw_fmt(text_manager(), &label, "Slot %d", slot + 1);
            text_set_style(6);
            text_set_color(alpha | 0xffff00u);
            text_draw_fmt(text_manager(), &label, "Slot %d", slot + 1);
        }
    }
    *reinterpret_cast<int32_t*>(fields + 0x19254) = 1;
    text_set_size(1.0f, 1.0f);
    TextPos pos{640.0f, 430.0f, 0.0f};
    text_set_style(8);
    text_set_color(0xff000000);
    text_draw_fmt(text_manager(), &pos, "Slot %d", selector->slot + 1);
    text_set_style(6);
    text_set_color(0xffffff00);
    text_draw_fmt(text_manager(), &pos, "Slot %d", selector->slot + 1);
    *reinterpret_cast<int32_t*>(fields + 0x19250) = 1;
    *reinterpret_cast<int32_t*>(fields + 0x19254) = 1;
    text_set_style(0);
    text_set_color(0xffffffff);
}
