#pragma once
#include <cstdint>

// 关卡会话（原版全局 DAT_004cf2e4，0xd8 字节对象，FUN_004437b0 创建，
// 初始化线程体 0x4424e0）：创建玩家/录像/卡牌初始装備/关卡 ANM/场景对象/
// 敌机管理器/子弹管理器/激光管理器/得分对象/BGM/HUD，并注册各自 A/B 队列任务。
// 实现：stage.cpp（P1 与关卡对象/敌机管理器同文件，不新增构建项）。

struct StageSession;

// 4437b0: publish the loading session and start 4424e0 asynchronously.
// Its A10/B2 handles remain empty until the worker reaches 442a81.
// stage：原版关卡编号（1..6，7=Extra）；flags：0=实际游玩，1=录像播放。
StageSession* stage_session_create(uint32_t stage, uint32_t flags);
int32_t stage_session_load(StageSession* session); // 4424e0 returns 0 or -1 with Session bit8.
// 4615e0/461ad0 own A11; 462d4b enables it after stage-card observation.
void stage_replay_input_create();
void stage_replay_input_destroy();
void stage_replay_input_start();
void stage_session_start(StageSession* session);
bool stage_session_started();
bool stage_session_can_pause();
void stage_session_set_paused(bool paused);
void stage_session_pause_shop(); // 4587e7: after the ordinary Pause captures the screen.
void stage_session_reset_play_time(); // 45a0bc/45a157: closing a live menu starts a new interval.
void stage_session_resume_shop(); // 45a24e: selection 0 restarts the existing shop entrance.
void stage_session_set_wave(int wave);
void stage_session_request_shop(); // 440d83: MSG36 sets session+0xb0 bit 0x20000.
void stage_screen_shake(int duration, int from, int to);
void stage_bomb_shake(int amplitude, int rise, int hold, int fall);

// 销毁会话（原版 FUN_004432c0）：停止任务、释放各管理器、重载成绩、停 BGM。
void stage_session_destroy(StageSession* session);

// 会话全局访问器（原版全局 DAT_004cf2e4）：create 赋值、destroy 清空；
// 其他模块要用会话数据时调这个，不要各自存副本。
StageSession* stage_session();
bool stage_session_logic_enabled();
uint32_t stage_load_flags(); // DAT_004cccc8, used by retained-resource destructors.
uint32_t stage_session_flags();
uint32_t stage_session_parameter();
void stage_session_fps_window_end(); // 472970 clears session +b0 bit80 after sampling.
