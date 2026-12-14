#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace Driver1::Paint {
using Palette = std::array<uint16_t, 16>;

inline int component(int word, int channel) {
    return (word >> (5 * channel)) & 31;
}

// Carry the panel's light and dark detail across as one scale. Separate RGB
// offsets from a red body turn the sides green when the new paint is yellow.
inline uint16_t shadePaint(uint16_t panel, uint16_t source, uint16_t paint) {
    const auto peak = [](int word) {
        return std::max({component(word, 0), component(word, 1), component(word, 2)});
    };
    const int shade = peak(panel), reference = peak(source);
    if (!shade || !reference || !paint) return panel;
    // A near-black reference (New York) must not amplify a bright replacement
    // beyond the brighter of the new paint and the original panel.
    const int divisor = std::max(reference, std::min(shade, peak(paint)));
    int colour = panel & 0x8000;
    for (int c = 0; c < 3; ++c)
        colour |= ((shade * component(paint, c) + divisor / 2) / divisor) << (5 * c);
    return colour ? colour : 0x8000;
}

// Match paint shades to the bonnet. Chrome, glass, tyres and contrasting
// lights keep their original entries. Use the city's own civilian paint ramps.
inline Palette repaint(const Palette& original, const Palette& bonnet, const Palette& target) {
    Palette result = original;
    for (auto& word : result) {
        if (!(word & 0x7fff)) continue;
        int best = -1, error = 33;
        for (int i = 0; i < 16; ++i) {
            int d = 0;
            for (int c = 0; c < 3; ++c) {
                int diff = component(word, c) - component(bonnet[i], c);
                d += diff * diff;
            }
            if (d < error) {
                error = d;
                best = i;
            }
        }
        if (best < 0) continue;
        word = shadePaint(word, bonnet[best], target[best]);
    }
    return result;
}
} // namespace Driver1::Paint
