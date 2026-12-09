#pragma once

#include <algorithm>
#include <cmath>

namespace QuestPedals {
constexpr int full = 127;

inline int quantize(float pull) {
    constexpr float deadzone = .03f;
    if (!(pull > deadzone)) return 0;
    return std::lround((std::min(pull, 1.f) - deadzone) * full / (1.f - deadzone));
}

// Leave full digital commands in their original form. Bit 16 belongs to QuestFoot.
constexpr unsigned withPressure(unsigned pad, unsigned pressure) {
    return pressure > 0 && pressure < full ? pad | (pressure << 17) : pad;
}
constexpr int partial(unsigned pad) { return (pad >> 17) & full; }

constexpr int blend(int released, int applied, int pressure) {
    return released + int((static_cast<long long>(applied) - released) * pressure / full);
}
}
