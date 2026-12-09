#pragma once
#include <array>
#include <cstdint>

namespace Driver1 {
// The PS1 seeds this permutation once and indexes it by frame and traffic slot.
inline int trafficRandom(int tick, int id) {
    static constexpr auto table = [] {
        std::array<uint8_t, 256> values{};
        for (unsigned i = 0; i < values.size(); ++i) values[i] = uint8_t(i);
        uint32_t seed = 0x1234;
        auto next = [&] {
            seed = seed * 1103515245u + 12345u;
            return uint8_t(seed >> 16);
        };
        for (unsigned i = 0; i < 1000; ++i) {
            const int a = next(), b = next();
            const auto temp = values[a];
            values[a] = values[b];
            values[b] = temp;
        }
        return values;
    }();
    return table[(tick + id) & 255] | (table[(tick - id) & 255] << 8);
}
}
