#undef NDEBUG
#include <cassert>
#include "driver2.h"
#include "C/dr2roads.h"
#include "driver1/runtime/traffic_dividers.h"

int main() {
    DRIVER2_STRAIGHT road{};
    road.length = 30000;
    road.angle = 1024;
    road.NumLanes = 0x83;
    road.LaneDirs = 6;
    road.AILanes = 7;
    // Los Angeles has three native lanes, with posts on either side of the middle one.
    const std::vector<VECTOR_NOPAD> posts{{-6000, 0, -750}, {6000, 0, -750},
                                          {-4500, 0, 750}, {4500, 0, 750}};
    Driver1::applyTrafficDividers(posts, &road, 1);
    assert(road.blockedLanes == 0x1e);
    assert(Driver1::openTrafficLane(road, 1, false) == 0);
    assert(Driver1::openTrafficLane(road, 4, true) == 5);
    assert(!ROAD_IS_PARKING_ALLOWED_AT(&road, 5));
    DRIVER2_ROAD_INFO info{};
    info.straight = &road;
    info.AILanes = 7;
    assert(!ROAD_IS_AI_LANE(&info, 2) && ROAD_IS_AI_LANE(&info, 5));

    // Short rows on opposite sides at different ends do not enclose a strip.
    Driver1::applyTrafficDividers({{-6000, 0, -750}, {-4500, 0, -750}, {4500, 0, 750}, {6000, 0, 750}}, &road, 1);
    assert(road.blockedLanes == 0x12);
    // A single row on a north-south, two-lane road leaves both outer lanes open.
    road.angle = 0;
    road.NumLanes = 2;
    road.LaneDirs = 2;
    road.AILanes = 3;
    Driver1::applyTrafficDividers({{0, 0, 0}, {768, 0, 20000}}, &road, 1);
    assert(road.blockedLanes == 6);
    assert(Driver1::openTrafficLane(road, 1, false) == 0);
    assert(Driver1::openTrafficLane(road, 2, true) == 3);
}
