#pragma once
struct BgmFmtEntry;

void web_bgm_seek(const BgmFmtEntry& track, unsigned pcm_byte);
void web_bgm_read(void* pcm, unsigned bytes);
void web_bgm_close();
