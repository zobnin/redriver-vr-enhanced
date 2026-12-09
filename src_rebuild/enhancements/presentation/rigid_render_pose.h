#pragma once

#include <cmath>

struct RigidRenderPose
{
    VECTOR_NOPAD position{};
    int heading{}, pitch{}, roll{};
};

inline bool RenderMotionIsContinuous(const RigidRenderPose& previous, const RigidRenderPose& current)
{
    // Mission starts and path wraps can relocate objects in one tick.
    constexpr int maxStep = 512;
    return std::abs(current.position.vx - previous.position.vx) <= maxStep &&
           std::abs(current.position.vy - previous.position.vy) <= maxStep &&
           std::abs(current.position.vz - previous.position.vz) <= maxStep;
}

inline int InterpolateRenderValue(int from, int to, float fraction)
{
    return from + int(std::lround((to - from) * fraction));
}

inline int InterpolateRenderAngle(int from, int to, float fraction)
{
    return from + int(std::lround(DIFF_ANGLES(from, to) * fraction));
}

inline RigidRenderPose InterpolateRigidPose(const RigidRenderPose& previous, const RigidRenderPose& current, float fraction)
{
    if (fraction >= 1.f || !RenderMotionIsContinuous(previous, current))
        return current;

    return {{InterpolateRenderValue(previous.position.vx, current.position.vx, fraction),
             InterpolateRenderValue(previous.position.vy, current.position.vy, fraction),
             InterpolateRenderValue(previous.position.vz, current.position.vz, fraction)},
            InterpolateRenderAngle(previous.heading, current.heading, fraction),
            InterpolateRenderAngle(previous.pitch, current.pitch, fraction),
            InterpolateRenderAngle(previous.roll, current.roll, fraction)};
}
