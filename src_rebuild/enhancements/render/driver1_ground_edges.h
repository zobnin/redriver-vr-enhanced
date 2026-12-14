#pragma once
#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

namespace Driver1 {
constexpr int groundStep = 1500;
constexpr int groundBehind = 32; // Placement detail bit read by the city shader.

// A stretch of a grid line and the face height at both ends.
struct EdgeSpan {
    int from, to, yFrom, yTo;

    int height(int along) const {
        return from == to ? yFrom : yFrom + (yTo - yFrom) * (along - from) / (to - from);
    }
};

// All faces on one side share a trim bit, including the garage floor and ceiling.
inline int groundEdgeFlags(int side, const std::vector<EdgeSpan>& own, const std::vector<EdgeSpan>& other) {
    constexpr int half = groundStep / 2, heightTolerance = 2, gapTolerance = 12;
    std::size_t covered = 0;
    std::vector<std::pair<int, int>> parts;
    for (const auto& s : own) {
        // Perpendicular roads can reach 22 and 45 units past the same corner.
        // Only the part between grid corners belongs to this shared edge.
        const int from = std::max(s.from, -half), to = std::min(s.to, half);
        if (to <= from) continue;
        parts.clear();
        for (const auto& n : other) {
            const int lo = std::max(from, n.from), hi = std::min(to, n.to);
            if (hi > lo && std::abs(s.height(lo) - n.height(lo)) <= heightTolerance &&
                std::abs(s.height(hi) - n.height(hi)) <= heightTolerance)
                parts.emplace_back(lo, hi);
        }
        std::sort(parts.begin(), parts.end());
        int reached = from;
        for (const auto& [lo, hi] : parts) {
            if (lo > reached + gapTolerance) break;
            reached = std::max(reached, hi);
        }
        if (!parts.empty() && reached >= to - gapTolerance) ++covered;
    }
    if (!covered) return 0;
    // A raised kerb can end at a junction while the asphalt continues.
    // Keep the kerb intact and let the junction win the depth test.
    return covered == own.size() ? 1 << side : groundBehind;
}
}
