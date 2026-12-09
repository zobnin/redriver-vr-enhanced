#include "tree_variation.h"
#include <algorithm>
#include <cstdint>

namespace CityTrees {
namespace {
int variation = 100;

constexpr uint32_t mix(uint32_t x) {
    x = (x ^ (x >> 16)) * 0x21f0aaadu;
    x = (x ^ (x >> 15)) * 0x735a2d97u;
    return x ^ (x >> 15);
}

std::array<Shape, 64> makeShapes(int percent) {
    const float amount = percent * .01f;
    std::array<Shape, 64> rows{};
    for (unsigned i = 0; i < 32; ++i) {
        const unsigned bits = mix(i + 1);
        const float height = float((13*i + 3) % 32) / 15.5f - 1.f;
        const float profile = (i % 4 == 0 ? -.13f : i % 4 == 3 ? .13f : 0.f);
        const float width = amount * (profile + .02f * (float(bits & 255) / 127.5f - 1.f));
        const float lean = (bits & 256) ? amount * .035f * (float((bits >> 9) & 255) / 127.5f - 1.f) : 0.f;
        const float flex = 1.f + amount * .12f * height - 1.5f * width;
        rows[i] = {1.f + amount * .08f * height, width, lean, flex};
        rows[i + 32] = {1.f + amount * .15f * height, width, lean, flex};
    }
    return rows;
}
}

std::array<Shape, 64> shapes = makeShapes(100);

void configure(int percent) {
    variation = percent;
    shapes = makeShapes(percent);
}

int yaw(int x, int z, int original) {
    const uint32_t hash = uint32_t(x) * 2654435761u ^ uint32_t(z) * 2246822519u;
    const int signedTurn = int(((hash >> 16) + 32) & 63) - 32;
    return (original + signedTurn * std::min(variation, 100) / 100) & 63;
}

unsigned style(int city, int x, int z, int model, bool grass, bool fullyLit) {
    const uint32_t hash = mix(uint32_t(x) * 0x9e3779b9u ^ uint32_t(z) * 0x85ebca6bu ^
                              uint32_t(model) * 0xc2b2ae35u ^ uint32_t(city));
    const unsigned palette = (hash >> 8) & 3;
    // At 100% retain the same untinted half and the same two colour variants.
    const int threshold = int((hash >> 16) % 100) + (palette > 1 ? 0 : 100);
    const unsigned tint = threshold < variation ? 1 + (palette & 1) : 0;
    return (hash & 31) | (grass ? 32 : 0) | (tint << 6) | (fullyLit ? 256 : 0);
}
} // namespace CityTrees
