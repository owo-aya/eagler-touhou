#pragma once
#include <cstdint>

struct BgmWaveFormat;
struct AudioBuffer;
constexpr uint32_t AudioPlaying=1;
constexpr uint32_t AudioBufferLost=2;
constexpr int32_t AudioBufferLostError=static_cast<int32_t>(0x88780096u);

bool audio_init();
void audio_shutdown();
int64_t audio_counter();
int64_t audio_counter_frequency();
AudioBuffer* audio_create_effect(const BgmWaveFormat& format,uint32_t bytes);
AudioBuffer* audio_duplicate_effect(AudioBuffer* source);
AudioBuffer* audio_create_music(const BgmWaveFormat& format,uint32_t bytes,uint32_t block_bytes);
void audio_release_buffer(AudioBuffer* buffer);
void audio_lock_buffer(AudioBuffer* buffer,uint32_t offset,uint32_t bytes,void** data,uint32_t* locked_bytes);
void audio_unlock_buffer(AudioBuffer* buffer,void* data,uint32_t bytes);
void audio_set_position(AudioBuffer* buffer,uint32_t position);
void audio_set_volume(AudioBuffer* buffer,int32_t hundredths_db);
void audio_set_pan(AudioBuffer* buffer,int32_t hundredths_db);
void audio_play(AudioBuffer* buffer,uint32_t flags);
void audio_stop(AudioBuffer* buffer);
uint32_t audio_status(AudioBuffer* buffer);
#ifndef TH18_SDL
int32_t audio_restore_buffer(AudioBuffer* buffer);
#endif
bool audio_refill_available(AudioBuffer* buffer,uint32_t offset,uint32_t block_bytes,uint32_t buffer_bytes);

// One music owner, with the original eight block notifications and quit signal.
void audio_create_music_notifications();
bool audio_wait_music_notification();
void audio_stop_music_notifications();
void audio_destroy_music_notifications();

// Explicit developer query of the SDL mixer; not part of frame comparison.
struct AudioOutputState {
    uint64_t mixed_frames,submitted_frames,signal_frames,notifications,music_writes;
    uint32_t voices,music_playing,music_cursor,music_bytes;
    float peak;
};
#ifdef TH18_SDL
AudioOutputState audio_output_state();
#endif
