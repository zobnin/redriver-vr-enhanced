#pragma once

// A legacy replay pad always has its low two bits clear. A Quest foot sample
// stores a world heading (256 directions), stick magnitude and the two actions.
// The extra live bit distinguishes it from ordinary, uncompressed pad buttons.
namespace QuestFoot {
constexpr unsigned live = 1u << 16, tag = 3, action = 1u << 14, power = 1u << 15;

inline unsigned movement(int yaw, int magnitude) {
    return live | tag | (magnitude ? (((yaw + 8) & 4095) >> 4) << 2 : 0) | (magnitude << 10);
}
inline int heading(unsigned command) { return ((command >> 2) & 255) << 4; }
inline int magnitude(unsigned command) { return (command >> 10) & 15; }
}
