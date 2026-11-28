#pragma once
#include <cstdint>

#include "cards/ability_card.h"

// 卡牌管理器：全局 DAT_004cf298。创建入口 FUN_004082b0(0x4082b0)，
// 分配 0xd70 字节；同函数加载 ability.anm(资源号 0x1e)、abcard.anm(0x1f)、
// abmenu.anm(0x20)，并只在第一次创建时调用 FUN_004160b0 解析 ability.txt
// （文本块指针 DAT_004cf29c）。
struct CardManager {
    uint32_t flags_0;            // +0x00
    void* thread_a;              // +0x04 由 FUN_00401530(&LAB_00408a90)+FUN_00401180(0x16)
    void* thread_b;              // +0x08 由 FUN_00401530(&LAB_00408ab0)+FUN_00401230(0x33)
    int32_t anm_ability;         // +0x0c ability.anm 对象
    int32_t anm_abcard;          // +0x10 abcard.anm 对象
    int32_t anm_abmenu;          // +0x14 abmenu.anm 对象
    CardNode list;               // +0x18 链表哨兵，next 指向第一张卡的嵌入节点
    int32_t count;               // +0x28 已有 256 个实例时工厂拒绝取得
    int32_t count_kind8;         // +0x2c flags_50 & 8 的卡数
    int32_t count_kind40;        // +0x30 flags_50 & 0x40 的卡数
    int32_t count_other;         // +0x34 其余卡数
    AbilityCard* special;        // +0x38 当前选中的主动卡实例
    uint32_t active_hud_handle;  // +0x3c 主卡 HUD 图标
    int32_t active_hud_near;     // +0x40 主卡避让状态：0正常，1靠近自机
    int32_t visual_previous;    // +0x44 显示计时器
    int32_t visual_frame;       // +0x48 发动闪烁相位
    float visual_time;          // +0x4c 随游戏速度推进
    uint32_t visual_latch;      // +0x50
    uint32_t visual_flags;      // +0x54
    uint32_t icon_handles[256];         // +0x58 按取得顺序，包括未显示的槽
    uint32_t active_icon_handles[256];  // +0x458 仅主动卡，按取得顺序排列
    AbilityCard* active_icon_cards[256]; // +0x858 对应的主动卡实例
    float lily_multiplier;       // +0xc58 Lily 卡的道具价值倍率（FUN_0040fe70 读取）
    int32_t deck_bank;            // +0xc5c 407da0(1) restores this starting-deck bank.
    volatile int32_t resources_ready; // +0xc60 4082b0 publishes after all three ANMs.
    uint8_t unk_c64[0xc84 - 0xc64];
    int32_t owned[kCardIdCount]; // +0xc84 每卡 4 字节，工厂加入时置 1
    int32_t unk_d6c;             // +0xd6c
};

CardManager* card_manager_create(); // FUN_004082b0 @ 0x4082b0
void card_manager_shutdown();

// 解析 ability.txt 到卡文本块：每卡 7 行 × 64 字节，行地址 = ((id * 7 + line) * 64)。
// 调用者仅 FUN_004082b0；文本块全局 DAT_004cf29c。
void parse_ability_text(uint8_t* text_block); // FUN_004160b0 @ 0x4160b0

// 卡对象/表现句柄刷新（遍历 256 个槽，DAT_0051f65c 对象管理器）；
// 随后按 manager 数值槽调用 FUN_00408de0 三次（参数槽 +0x2c/+0x30/+0x34）。
void card_manager_refresh(CardManager* manager, int32_t mode); // FUN_00408d00 @ 0x408d00

// 由 id 取卡表行（NULL 行兜底），等价 FUN_00407d70。
const CardInfo* card_info_by_id(int32_t id); // FUN_00407d70 @ 0x407d70

// Record首次加载保留菜单卡实例；StageStart的407f10仅摘除并释放NULL空槽。
void card_manager_remove_null_cards();
// 回放首次加载保留菜单卡组，由462d20在卡组观察点之后替换。
void card_manager_begin_playback();
int32_t card_manager_acquire(CardId id, uint32_t flags); // 411460：slot0/1、入列、图标刷新，最后更新 count。
void card_manager_clear_cards(); // 原407da0(0)：保留本局取得记录
void card_manager_restore_deck(int bank); // 原407da0(1)：重建成绩文件中选中组的装备。
void card_manager_reset_initial(); // 4080e0：删非初始卡，保留卡调slot19，重计并重选主动卡。
void card_manager_on_player_move(); // 45b170: advance the twelve Player option slots.
void card_manager_handle_input(); // Player state1，Bomb之后、移动/射击之前
void card_manager_on_shoot(int timer_a, int timer_b);
void card_manager_on_hit();
uint32_t card_manager_on_death();
void card_manager_after_death_penalty();
bool card_manager_owned(CardId id);
bool card_manager_acquired(CardId id); // 原+c84本局取得记录，BLANK清卡后保留
int card_manager_equipped_count();
CardId card_manager_equipped_id(int index);
int card_manager_cooldown(CardId id);
bool card_manager_active(CardId id);
struct AnmResource;
AnmResource* card_manager_ability();
// 原411460按取得顺序保留独立实例；同ID的重复卡不合并成owned位。
int card_manager_card_count();
AbilityCard* card_manager_card_at(int index);
AbilityCard* card_manager_find(CardId id);
CardManager* card_manager();
struct AttackObject;
void card_manager_on_shot(AttackObject* shot);
void card_manager_shop_exit(); // 原408ad0/417880：离店后逐卡slot8
void card_manager_stage_start(); // 原4424e0：STD成功后，先13全卡，再0全卡
void card_manager_options_reset();
void card_manager_player_update();
void card_manager_on_drops(const float* position, int* drop_counts);
int32_t card_manager_selected_id();
bool card_manager_select_id(int32_t id);
int32_t card_manager_value(int32_t index);
void card_manager_set_value(int32_t index, int32_t value);
