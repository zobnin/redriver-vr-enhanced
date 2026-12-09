#pragma once

#include <openxr/openxr.h>
#include <algorithm>
#include <cmath>

// A panel orbits the filtered eye position at a constant reading distance.
// Keeping its roll level lets the user tilt their head to read it.
struct PanelAnchor {
    XrTime lastUpdate{};
    XrVector3f center{};
    float yaw{}, pitch{};

    void follow(const XrPosef& headPose, XrTime time) {
        const auto& q = headPose.orientation;
        // Local +Z points back from the panel towards the reader.
        const float x = 2 * (q.x*q.z + q.w*q.y);
        const float y = 2 * (q.y*q.z - q.w*q.x);
        const float z = 1 - 2 * (q.x*q.x + q.y*q.y);
        const float horizontal = std::hypot(x, z);
        const float targetYaw = horizontal > .01f ? std::atan2(x, z) : yaw;
        const float targetPitch = std::atan2(-y, horizontal);
        if (!lastUpdate) {
            center = headPose.position;
            yaw = targetYaw;
            pitch = targetPitch;
        } else {
            constexpr float halfLife = .22f;
            constexpr float turn = 6.283185307f;
            const float dt = std::clamp((time - lastUpdate) * 1e-9f, 0.f, .1f);
            const float blend = -std::expm1(-.693147181f * dt / halfLife);
            yaw += blend * std::remainder(targetYaw - yaw, turn);
            pitch += blend * (targetPitch - pitch);
            center.x += blend * (headPose.position.x - center.x);
            center.y += blend * (headPose.position.y - center.y);
            center.z += blend * (headPose.position.z - center.z);
        }
        lastUpdate = time;
    }

    XrPosef pose(float distance) const {
        const float sy = std::sin(yaw * .5f), cy = std::cos(yaw * .5f);
        const float sp = std::sin(pitch * .5f), cp = std::cos(pitch * .5f);
        const float horizontal = distance * std::cos(pitch);
        return {{cy*sp, sy*cp, -sy*sp, cy*cp},
                {center.x - horizontal * std::sin(yaw), center.y + distance * std::sin(pitch),
                 center.z - horizontal * std::cos(yaw)}};
    }
};
