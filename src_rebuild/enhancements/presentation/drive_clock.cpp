#include "drive_clock.h"
#include "performance.h"
#include "ride_menu.h"
#include <algorithm>

namespace {
constexpr std::int64_t second = 1000000000;
constexpr std::int64_t clockScale = driveGameHz * drivePhysicsHz;
constexpr std::int64_t gamePeriod = second * drivePhysicsHz;
constexpr std::int64_t physicsPeriod = second * driveGameHz;
constexpr std::int64_t cutsceneFadeDuration = 180000000;

float gameFraction(std::int64_t remaining) {
    return float(double(gamePeriod - remaining) / double(gamePeriod));
}
}

void DriveClock::reset() {
    lastFrame = 0;
    pendingViewChanges = 0;
    enterExit = horn = handbrake = wheelspin = replayConfirm = false;
}

bool DriveClock::advance(std::int64_t timeNs, const DriveInput& input) {
    if (!DriveSceneReady()) {
        reset();
        untilGameTick = untilPhysicsTick = 0;
        gameTickSincePhysics = false;
        cutsceneFadeRemaining = 0;
    }
    const auto elapsed = lastFrame ? std::clamp(timeNs - lastFrame, std::int64_t{0}, second / 10) : 0;
    const bool skipping = DriveSkippingCutscene();
    // Keep the whole frame black even if the last cutscene tick runs in this batch.
    if (skipping) cutsceneFadeRemaining = cutsceneFadeDuration;
    else cutsceneFadeRemaining = std::max(std::int64_t{0}, cutsceneFadeRemaining - elapsed);

    // A controller edge can arrive between game ticks, even at a steady frame rate.
    if (input.changeView && !skipping) ++pendingViewChanges;
    enterExit |= input.enterExit;
    horn |= input.horn;
    handbrake |= input.handbrake;
    wheelspin |= input.wheelspin;
    replayConfirm |= input.replayConfirm;
    const auto frameTime = lastFrame ? elapsed * clockScale : untilPhysicsTick;
    lastFrame = timeNs;

    bool advanced = false;
    int replaySteps = 0;
    auto advanceTime = [&](std::int64_t remaining, bool displayTime) {
        while (!QuestRideMenuVisible()) {
            const auto stepTime = std::min({remaining, untilGameTick, untilPhysicsTick});
            remaining -= stepTime;
            untilGameTick -= stepTime;
            untilPhysicsTick -= stepTime;
            const bool physicsDue = untilPhysicsTick == 0;
            if (physicsDue && displayTime && DriveFastReplay()) replaySteps += 6;

            if (untilGameTick == 0) {
                untilGameTick = gamePeriod;
                DriveInput step = input;
                step.changeView = pendingViewChanges > 0;
                if (step.changeView) --pendingViewChanges;
                step.enterExit = enterExit;
                step.horn = horn || input.horn;
                step.handbrake = handbrake || input.handbrake;
                step.wheelspin = wheelspin || input.wheelspin;
                step.replayConfirm = replayConfirm || input.replayConfirm;
                if (QuestBenchmarkActive()) step = QuestBenchmarkInput();
                DriveTick(step);
                gameTickSincePhysics = advanced = true;
                enterExit = horn = handbrake = wheelspin = replayConfirm = false;
            }
            if (physicsDue) {
                untilPhysicsTick = physicsPeriod;
                DrivePhysicsTick(gameTickSincePhysics, gameFraction(untilGameTick));
                gameTickSincePhysics = false;
            }
            if (!remaining) break;
        }
    };

    // Schedule both rates on the same timeline so a due game tick can supply
    // the next render pose even when the next physics step is still in the future.
    advanceTime(frameTime, true);
    for (int step = 0; step < replaySteps && DriveFastReplay(); ++step) advanceTime(physicsPeriod, false);
    for (int steps = 0; steps < 48 && DriveSkippingCutscene(); ++steps) advanceTime(physicsPeriod, false);
    renderFraction = gameFraction(untilGameTick);
    return advanced;
}

int DriveClock::cutsceneFade() const {
    if (DriveSkippingCutscene()) return 255;
    return int(cutsceneFadeRemaining * 255 / cutsceneFadeDuration);
}
