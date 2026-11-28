#pragma once
struct BgmFmtEntry;

bool web_bgm_seek(const BgmFmtEntry& track, unsigned pcm_byte);
bool web_bgm_read(void* pcm, unsigned bytes);
void web_bgm_close();

void web_bgm_set_archive_url(const char* url);
void web_bgm_read_archive(unsigned offset, void* pcm, unsigned bytes);
