#pragma once

struct AnmVm;
namespace web_presentation {
struct Identity {
    const AnmVm* vm;
    unsigned handle;
    int script, sprite;
};
Identity identify(const AnmVm* vm);
extern bool recording;
extern Identity owner;
extern const Identity* batch;
struct DrawOwner {
    Identity previous;
    explicit DrawOwner(const AnmVm* vm) : previous(owner) { if(recording)owner = identify(vm); }
    ~DrawOwner() { owner = previous; }
};
void forget(const AnmVm* vm);
void discontinuous_move(const AnmVm* vm);
void begin(bool capture, bool discontinuity, bool omit_composite = false);
void end();
void present(bool smooth, float alpha, bool drew_frame);
}
