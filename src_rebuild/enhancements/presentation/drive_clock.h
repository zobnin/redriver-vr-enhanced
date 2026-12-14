#pragma once

#include "drive.h"

// Uses the host's monotonic presentation time. Each presenter owns its clock.
class DriveClock {
public:
    void reset();
    bool advance(std::int64_t timeNs, const DriveInput& input);
    float fraction() const { return renderFraction; }
    int cutsceneFade() const;

private:
    std::int64_t lastFrame{}, untilGameTick{}, untilPhysicsTick{};
    std::int64_t cutsceneFadeRemaining{};
    float renderFraction{1.f};
    unsigned pendingViewChanges{};
    bool gameTickSincePhysics{}, enterExit{}, horn{}, handbrake{}, wheelspin{}, replayConfirm{};
};
