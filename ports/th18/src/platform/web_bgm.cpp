#include "web_bgm.h"
#include "resources/bgm_file.h"

#include <cstdio>
#include <cstdlib>
#include <future>
#include <emscripten.h>
#include <emscripten/threading.h>
#include <string>
#include <vorbis/vorbisfile.h>

namespace {
OggVorbis_File decoder;
const BgmFmtEntry* active;
std::string archive_url;

EM_JS(void, read_range, (const char* url, unsigned offset, void* pcm, unsigned bytes), {
    const request = new XMLHttpRequest();
    request.open("GET", UTF8ToString(url), false);
    request.responseType = "arraybuffer";
    request.setRequestHeader("Range", "bytes=" + offset + "-" + (offset + bytes - 1));
    request.send();
    if (request.status !== 206 || request.response.byteLength !== bytes)
        throw new Error("TH18 PCM range " + offset + "+" + bytes + ": HTTP " + request.status);
    HEAPU8.set(new Uint8Array(request.response), pcm);
});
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


void web_bgm_set_archive_url(const char* url) {
    archive_url = url;
}

void web_bgm_read_archive(unsigned offset, void* pcm, unsigned bytes) {
    // Startup and explicit seeks fill the ring on the caller. Binary sync XHR runs on workers.
    if (emscripten_is_main_browser_thread())
        std::async(std::launch::async, read_range, archive_url.c_str(), offset, pcm, bytes).get();
    else
        read_range(archive_url.c_str(), offset, pcm, bytes);
}
