#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/frame_input.h"
#include "storage/storage.h"
#if TH18_THPRAC
#include "replay/practice_param.h"
#endif

// FUN_004615e0 / 00462680 / 00461e90. All offsets are file offsets.
#pragma pack(push, 1)
struct ReplayFileHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved_06;
    uint32_t reserved_08;
    uint32_t user_offset;
    uint32_t flags;
    uint32_t reserved_14;
    uint32_t reserved_18;
    uint32_t compressed_size;
    uint32_t decoded_size;
};

struct ReplayInfo {
    char name[9];
    uint8_t reserved_09;
    uint8_t mode_flags;             // bit 0 practice, bit 1 spell practice
    uint8_t reserved_0b[5];
    int64_t date;
    uint32_t score;
    ConfigBlob config;
    float slow_rate;
    uint32_t stage_count;
    int32_t player;
    int32_t shot;
    int32_t difficulty;
    int32_t last_stage;             // 1..7 unfinished, 8 clear
    int32_t continues;
    int32_t spell_id;
    uint32_t reserved_c4;
};

struct ReplayStageHeader {
    uint16_t stage;
    uint16_t seed;
    uint32_t frame_count;
    uint32_t data_size;
    int32_t x_sub;
    int32_t y_sub;
    int32_t focus;
    uint32_t spell_times[20];
    uint8_t initial_status[0xfc];
    int32_t initial_cards[256];
    int32_t initial_values[256];
    int32_t initial_selected;
    uint8_t shop_status[0xfc];
    int32_t shop_cards[256];
    int32_t shop_values[256];
    int32_t shop_selected;
    uint32_t flags;
};

struct ReplayFrame {
    uint16_t held;
    uint16_t pressed;
    uint16_t released;
};
#pragma pack(pop)

struct ReplayEntry {
    int32_t slot;                   // 0..24 official; >=25 enumerated user files
    std::string filename;
    ReplayInfo info;
#if TH18_THPRAC
    ReplayPractice practice;
#endif
    bool stage_present[8]{};
    ReplayStageHeader stage_headers[8]{}; // Mode-2 owners retain the preview used by selection.
    uint32_t stage_scores[8]{};
    int32_t stage_continues[8]{};
};

enum class ReplayMode { None, Record, Playback };

std::vector<ReplayEntry> replay_list(bool include_user);
void replay_decode_entry(ReplayEntry& entry, void* file, size_t size);
void replay_reload_slot(std::vector<ReplayEntry>& entries, int32_t slot);
// Menu mode-2 preview/selection. The loading worker rereads the selected file
// to construct its actual Playback owner. from_dat selects the demo resources.
bool replay_load(const char* name, bool from_dat);
void replay_select(const ReplayEntry& entry,int32_t stage); // Select an already loaded mode-2 row without file I/O.
void replay_enter_selected_stage(int stage);
void replay_begin_record(const ConfigBlob& config);
void replay_close();
void replay_release_tasks(); // 461ad0 removes the old Replay owner's A11/A23/B4d.
void replay_suspend_stage_tasks(); // 4435de retains A11, disabling only A23/B4d.
ReplayMode replay_mode();
bool replay_uses_thprac_border_xy();
// A0x11 readiness is independent of the session's GUI/STD start clock.
bool replay_stage_ready();
uint32_t replay_compare_frame();
const ReplayInfo& replay_info();
bool replay_has_stage(int32_t stage);
const ReplayStageHeader& replay_stage_header(int32_t stage);

// After player construction, before cards/stage scripts consume random numbers.
// Playback restores status early only for its first stage (004615e0).
bool replay_begin_stage(int32_t stage,bool new_run); // False is the actual Playback file-read failure.
const int32_t* replay_stage_cards();
int32_t replay_stage_card_count();
// 00462d20: observe the existing deck first, before STD/card stage callbacks.
// Recording captures that deck, its values and selection. Playback then clears
// the deck, acquires the recorded cards in order with flags=1, selects the
// recorded card and restores card values, on both initial load and transfer.
// Clears battle input. Playback waits for start_stage; recording may write
// provisional frames which start_stage discards.
void replay_prepare_stage_cards();
// 00462ea0: after STD, card slot13/slot0 and Enemy/ECL resource creation;
// before creating the "main" enemy and before the first gameplay frame.
// Capture/restore the resulting status and player position, then enable frame 0.
// Resets battle input only; physical input belongs to the platform/menu path.
void replay_start_stage();

// Playback A0x11 only, outside shop/pause. True supplies one actual input frame;
// false means not ready, terminator, or exhausted: do not advance battle input.
bool replay_next_input(uint32_t& held);
void replay_player_motion(int32_t& dx, int32_t& dy, bool touched);
// Record A0x11 computes battle edges before applying the automatic focus bit.
void replay_record_input(float fps, bool shop_active);
bool replay_finished();
bool replay_end_menu_opened(); // +218 bit 2 gates A11 without touching battle input or cursors.
void replay_mark_end_menu_opened(); // 458a16, after opening the end menu.
// FUN_00417880: recording captures the purchase result; playback restores it.
// Playback shop reaches this at timer 30 (FUN_00417cc0).
// True continues to card callbacks and Player/HUD refresh.
bool replay_shop_result();
// FUN_00473390 stores the spell timing value in this existing format field.
uint32_t replay_spell_time(int32_t index, uint32_t value);
// 4728a0's FPS-window accumulation; 44313a resets it on every stage load.
// Paused/loading samples are excluded; shops and playback use the same counter.
void replay_reset_slow_rate();
void replay_sample_slow_rate(float fps);
float replay_current_slow_rate();
// 00461e40 / save-menu selection: stamp the date and stage result.
// 00461e90 appends the partial-run terminator only on the first actual save.
void replay_finish_run(bool cleared);
const ReplayInfo& replay_ingame_save_preview();
void replay_save(int32_t slot, const char* name, bool partial);
