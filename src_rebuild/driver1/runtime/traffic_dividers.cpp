#include "driver2.h"
#include "traffic_dividers.h"
#include "C/dr2roads.h"
#include <algorithm>
#include <climits>
#include <cstdlib>

namespace Driver1 {
namespace {
struct Row {
    int first = INT_MAX, last = INT_MIN;
    void add(int along) {
        first = std::min(first, along);
        last = std::max(last, along);
    }
};
}

void applyTrafficDividers(const std::vector<VECTOR_NOPAD>& posts, DRIVER2_STRAIGHT* roads, int count) {
    if (posts.empty()) return;
    // Imported straights are axis aligned. The native lanes are 1500 units wide,
    // while civilian route nodes and distant traffic use 512-unit lane centres.
    constexpr int nativeHalfLane = 750;
    constexpr int clearance = 360; // body half-width, post base and steering clearance
    for (int i = 0; i < count; ++i) {
        auto& r = roads[i];
        const int width = ROAD_WIDTH_IN_LANES(&r);
        if (width <= 0 || width > 16) continue;
        const int half = width * 256;
        unsigned blocked = 0;
        Row edges[2];
        for (const auto& post : posts) {
            const int dx = post.vx - r.Midx, dz = post.vz - r.Midz;
            const int along = r.angle ? dx : dz, side = r.angle ? -dz : dx;
            if (std::abs(along) > r.length / 2 || std::abs(side) >= half + clearance) continue;
            for (int lane = 0; lane < width; ++lane)
                if (std::abs(half - lane * 512 - 256 - side) < clearance) blocked |= 1u << lane;
            if (std::abs(std::abs(side) - nativeHalfLane) <= 210) edges[side > 0].add(along);
        }
        // Overlapping rows on both dividers of a three-lane street enclose its centre lane.
        if (width == 6 && edges[0].first < edges[0].last && edges[1].first < edges[1].last &&
            std::max(edges[0].first, edges[1].first) <= std::min(edges[0].last, edges[1].last))
            blocked |= (1u << 2) | (1u << 3);
        r.blockedLanes = blocked;
        if (!blocked) continue;
        // The importer reserves the outer lanes for parking. Release the kerb
        // if its lane is obstructed or it is the only clear lane in its direction.
        for (int edge : {0, width - 1}) {
            if (!ROAD_IS_PARKING_ALLOWED_AT(&r, edge)) continue;
            const bool reverse = ROAD_LANE_DIR(&r, edge);
            if ((blocked & (1u << edge)) || openTrafficLane(r, edge, reverse) < 0)
                r.NumLanes &= ~(edge == 0 ? 0x40 : 0x80);
        }
    }
}

int openTrafficLane(const DRIVER2_STRAIGHT& road, int preferred, bool reverse) {
    const int count = ROAD_WIDTH_IN_LANES(&road);
    int best = -1;
    for (int lane = 0; lane < count; ++lane) {
        if (bool(ROAD_LANE_DIR(&road, lane)) != reverse || !ROAD_IS_AI_LANE(&road, lane) ||
            ROAD_IS_PARKING_ALLOWED_AT(&road, lane)) continue;
        if (best < 0 || std::abs(lane - preferred) < std::abs(best - preferred)) best = lane;
    }
    return best;
}
}
