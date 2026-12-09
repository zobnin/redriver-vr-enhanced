#pragma once

#include <array>

struct XYPAIR;

namespace Driver1 {
struct RailPose {
    int x{}, z{}, heading{};
};

class MonorailPath {
public:
    static constexpr int capacity = 32;
    bool build(const XYPAIR* points, int count);
    double length() const { return nodes_[count_ - 1].distance; }
    RailPose sample(double travel, bool shuttle) const;

private:
    struct Node {
        double x{}, z{}, distance{};
        double dx{}, dz{}; // Unit tangent to the next waypoint.
        double bend{};     // Distance from this waypoint to the tangent point.
    };
    std::array<Node, capacity> nodes_{};
    int count_{1};
};
}
