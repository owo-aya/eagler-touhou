#include <windows.h>
#include "platform/audio.h"
#include "platform/gfx.h"
#include "resources/bgm_file.h"
#include <mmreg.h>
#define DIRECTSOUND_VERSION 0x0800
#include <dsound.h>

namespace {
IDirectSound8* device;
IDirectSoundBuffer* primary;
HANDLE notification,quit_event;
IDirectSoundBuffer* native(AudioBuffer* buffer) {return reinterpret_cast<IDirectSoundBuffer*>(buffer);}
}

bool audio_init() {
    if(FAILED(DirectSoundCreate8(nullptr,&device,nullptr)))return false;
    device->SetCooperativeLevel(static_cast<HWND>(gfx_native_window()),DSSCL_PRIORITY);
    DSBUFFERDESC description{};
    description.dwSize=sizeof(description);description.dwFlags=DSBCAPS_PRIMARYBUFFER;
    device->CreateSoundBuffer(&description,&primary,nullptr);
    WAVEFORMATEX format{WAVE_FORMAT_PCM,2,44100,176400,4,16,0};
    primary->SetFormat(&format);
    return true;
}
void audio_shutdown() {
    if(primary){primary->Release();primary=nullptr;}
    if(device){device->Release();device=nullptr;}
}
int64_t audio_counter() {LARGE_INTEGER value;QueryPerformanceCounter(&value);return value.QuadPart;}
int64_t audio_counter_frequency() {LARGE_INTEGER value;QueryPerformanceFrequency(&value);return value.QuadPart;}

AudioBuffer* audio_create_effect(const BgmWaveFormat& format,uint32_t bytes) {
    DSBUFFERDESC description{};
    description.dwSize=sizeof(description);
    description.dwFlags=DSBCAPS_LOCSOFTWARE|DSBCAPS_CTRLPAN|DSBCAPS_CTRLVOLUME|DSBCAPS_GLOBALFOCUS;
    description.dwBufferBytes=bytes;
    description.lpwfxFormat=reinterpret_cast<WAVEFORMATEX*>(const_cast<BgmWaveFormat*>(&format));
    IDirectSoundBuffer* buffer;
    device->CreateSoundBuffer(&description,&buffer,nullptr);
    return reinterpret_cast<AudioBuffer*>(buffer);
}
AudioBuffer* audio_duplicate_effect(AudioBuffer* source) {
    IDirectSoundBuffer* buffer;
    device->DuplicateSoundBuffer(native(source),&buffer);
    return reinterpret_cast<AudioBuffer*>(buffer);
}
AudioBuffer* audio_create_music(const BgmWaveFormat& format,uint32_t bytes,uint32_t block_bytes) {
    DSBUFFERDESC description{};
    description.dwSize=sizeof(description);
    description.dwFlags=DSBCAPS_CTRLVOLUME|DSBCAPS_CTRLPOSITIONNOTIFY|
        DSBCAPS_GETCURRENTPOSITION2|DSBCAPS_GLOBALFOCUS|DSBCAPS_LOCSOFTWARE;
    description.dwBufferBytes=bytes;
    description.lpwfxFormat=reinterpret_cast<WAVEFORMATEX*>(const_cast<BgmWaveFormat*>(&format));
    IDirectSoundBuffer* buffer;
    device->CreateSoundBuffer(&description,&buffer,nullptr);
    IDirectSoundNotify* notify;
    constexpr GUID notify_id={0xb0210783,0x89cd,0x11d0,{0xaf,0x08,0x00,0xa0,0xc9,0x25,0xcd,0x16}};
    buffer->QueryInterface(notify_id,reinterpret_cast<void**>(&notify));
    DSBPOSITIONNOTIFY positions[8];
    for(uint32_t block=0;block<8;++block)positions[block]={(block+1)*block_bytes-1,notification};
    notify->SetNotificationPositions(8,positions);notify->Release();
    return reinterpret_cast<AudioBuffer*>(buffer);
}
void audio_release_buffer(AudioBuffer* buffer) {native(buffer)->Release();}
void audio_lock_buffer(AudioBuffer* buffer,uint32_t offset,uint32_t bytes,void** data,uint32_t* locked_bytes) {
    DWORD count;native(buffer)->Lock(offset,bytes,data,&count,nullptr,nullptr,0);*locked_bytes=count;
}
void audio_unlock_buffer(AudioBuffer* buffer,void* data,uint32_t bytes) {native(buffer)->Unlock(data,bytes,nullptr,0);}
void audio_set_position(AudioBuffer* buffer,uint32_t position) {native(buffer)->SetCurrentPosition(position);}
void audio_set_volume(AudioBuffer* buffer,int32_t value) {native(buffer)->SetVolume(value);}
void audio_set_pan(AudioBuffer* buffer,int32_t value) {native(buffer)->SetPan(value);}
void audio_play(AudioBuffer* buffer,uint32_t flags) {native(buffer)->Play(0,0,flags);}
void audio_stop(AudioBuffer* buffer) {native(buffer)->Stop();}
uint32_t audio_status(AudioBuffer* buffer) {DWORD status;native(buffer)->GetStatus(&status);return status;}
int32_t audio_restore_buffer(AudioBuffer* buffer) {return native(buffer)->Restore();}
bool audio_refill_available(AudioBuffer* buffer,uint32_t offset,uint32_t block_bytes,uint32_t buffer_bytes) {
    DWORD play,write;native(buffer)->GetCurrentPosition(&play,&write);
    const int32_t start=static_cast<int32_t>(write)-block_bytes;
    return !(start>=0?offset>=uint32_t(start)&&offset<write:offset>=buffer_bytes+start);
}
void audio_create_music_notifications() {
    notification=CreateEventA(nullptr,FALSE,FALSE,nullptr);
    quit_event=CreateEventA(nullptr,TRUE,FALSE,nullptr);
}
bool audio_wait_music_notification() {
    const HANDLE events[]={quit_event,notification};
    return WaitForMultipleObjects(2,events,FALSE,INFINITE)==WAIT_OBJECT_0+1;
}
void audio_stop_music_notifications() {SetEvent(quit_event);}
void audio_destroy_music_notifications() {CloseHandle(quit_event);CloseHandle(notification);}
