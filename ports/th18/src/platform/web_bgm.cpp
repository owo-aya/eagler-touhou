#include "web_bgm.h"
#include "resources/bgm_file.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vorbis/vorbisfile.h>

namespace {
OggVorbis_File decoder;
const BgmFmtEntry* active;
}

void web_bgm_close() {
    if (active) ov_clear(&decoder);
    active = nullptr;
}

void web_bgm_seek(const BgmFmtEntry& track, unsigned pcm_byte) {
    if (active != &track) {
        web_bgm_close();
        std::string path = std::string("/bgm-ogg/") + track.filename;
        path.replace(path.size() - 4, 4, ".ogg");
        if (ov_fopen(path.c_str(), &decoder) != 0) {
            std::fprintf(stderr, "Cannot open Vorbis track %s\n", path.c_str());
            std::abort();
        }
        active = &track;
    }
    ov_pcm_seek(&decoder, pcm_byte / track.wave_format.block_align);
}

void web_bgm_read(void* pcm, unsigned bytes) {
    char* out = static_cast<char*>(pcm);
    int section;
    while (bytes) {
        const long count = ov_read(&decoder, out, bytes, 0, 2, 1, &section);
        if (count <= 0) {
            std::fprintf(stderr, "Incomplete Vorbis track %s\n", active->filename);
            std::abort();
        }
        out += count;
        bytes -= count;
    }
}
