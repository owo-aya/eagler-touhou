#pragma once
#include <algorithm>

namespace touhou::sdl {
class FrameCadence {
    double pending_ticks = 0;
public:
    void reset() { pending_ticks = 0; }
    float fraction() const { return static_cast<float>(std::clamp(pending_ticks, 0.0, 1.0)); }
    unsigned advance(double elapsed) {
        pending_ticks = std::min(15.0, pending_ticks + std::max(0.0, elapsed) * 60.0);
        const unsigned ticks = std::min(4u, static_cast<unsigned>(pending_ticks + 1e-9));
        pending_ticks -= ticks;
        return ticks;
    }
};
}
