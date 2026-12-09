#include <algorithm>
#include <cmath>
#include "driver2.h"
#include "monorail.h"

namespace Driver1 {
namespace {
constexpr double pi = 3.14159265358979323846;
// Miami's quarter-turn guideway has inner and outer radii of 1000 and 1500.
constexpr double railRadius = 1250.0;

RailPose pose(double x, double z, double dx, double dz) {
    return {int(std::lround(x)), int(std::lround(z)),
            int(std::lround(std::atan2(dx, dz) * (2048.0 / pi)))};
}
}

bool MonorailPath::build(const XYPAIR* points, int count) {
    count_ = 1;
    nodes_[0] = {};
    if (count < 2 || count > capacity) return false;
    nodes_[0].x = points[0].x;
    nodes_[0].z = points[0].y;
    for (int i = 1; i < count; ++i) {
        Node& last = nodes_[count_ - 1];
        const double dx = points[i].x - last.x, dz = points[i].y - last.z;
        const double span = std::hypot(dx, dz);
        if (!span) continue;
        last.dx = dx / span;
        last.dz = dz / span;
        nodes_[count_++] = {double(points[i].x), double(points[i].y), last.distance + span};
    }
    for (int i = 1; i < count_ - 1; ++i) {
        const Node& before = nodes_[i-1];
        Node& turn = nodes_[i];
        // All three imported lines consist of straight runs and right-angle turns.
        if (std::abs(before.dx * turn.dx + before.dz * turn.dz) < 0.0001)
            turn.bend = std::min({railRadius, (turn.distance - before.distance) / 2,
                                 (nodes_[i+1].distance - turn.distance) / 2});
    }
    return count_ > 1;
}

RailPose MonorailPath::sample(double travel, bool shuttle) const {
    if (count_ < 2) return {};
    const double end = length();
    if (shuttle) {
        travel = std::fmod(travel, 2 * end);
        travel = std::min(travel, 2 * end - travel);
        // Ease to rest at each terminus. Both cabs face the same way on the return trip.
        const double ramp = std::min(railRadius, end / 2);
        const double remaining = std::min(travel, end - travel);
        if (remaining < ramp) {
            const double t = remaining / ramp;
            const double eased = remaining * t * (2 - t);
            travel = travel < end / 2 ? eased : end - eased;
        }
    }
    travel = std::clamp(travel, 0.0, end);
    int i = 0;
    while (i + 2 < count_ && travel > nodes_[i+1].distance) ++i;
    const Node& a = nodes_[i];
    const Node& b = nodes_[i+1];
    const int corner = travel - a.distance < a.bend ? i : i+1;
    const Node& turn = nodes_[corner];
    if (turn.bend && std::abs(travel - turn.distance) <= turn.bend) {
        const Node& in = nodes_[corner-1];
        const double t = (travel - turn.distance + turn.bend) / (2 * turn.bend);
        // Cover a quarter circle in the original two straight half-segments' time.
        // Match the straight-line velocity at both ends of the arc.
        const double angle = (pi / 2) * t + (2 - pi / 2) * t * (1 - t) * (1 - 2*t);
        const double s = std::sin(angle), c = std::cos(angle);
        return pose(turn.x + turn.bend * ((s-1)*in.dx + (1-c)*turn.dx),
                    turn.z + turn.bend * ((s-1)*in.dz + (1-c)*turn.dz),
                    c*in.dx + s*turn.dx, c*in.dz + s*turn.dz);
    }
    const double along = travel - a.distance;
    return pose(a.x + along*a.dx, a.z + along*a.dz, a.dx, a.dz);
}
}
