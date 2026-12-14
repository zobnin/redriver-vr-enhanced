#include "drive_clock.h"
#include <cmath>
#include <cstdio>

namespace {
int gameTicks, physicsSteps, changedView, honks, handbrakes, wheelspins, entrances, replayConfirms;
bool invalidFraction, brakeConfirmedReplay;
int cutsceneTicks;
}

bool DriveSceneReady() { return gameTicks != 0; }
bool DriveSkipCutscene() { return false; }
bool DriveSkippingCutscene() { return cutsceneTicks > 0; }
bool DriveFastReplay() { return false; }
bool QuestRideMenuVisible() { return false; }
bool QuestBenchmarkActive() { return false; }
DriveInput QuestBenchmarkInput() { return {}; }

void DrivePhysicsTick(bool, float fraction) {
    ++physicsSteps;
    invalidFraction |= fraction < 0.f || fraction >= 1.f;
}

void DriveTick(const DriveInput& input) {
    ++gameTicks;
    if (cutsceneTicks > 0) --cutsceneTicks;
    changedView += input.changeView;
    honks += input.horn;
    handbrakes += input.handbrake;
    wheelspins += input.wheelspin;
    replayConfirms += input.replayConfirm;
    brakeConfirmedReplay |= input.handbrake && input.replayConfirm;
    entrances += input.enterExit;
}

int main() {
    constexpr int rates[] = {30, 60, 72, 90, 144};
    for (const int refresh : rates) {
        DriveClock clock;
        gameTicks = physicsSteps = changedView = honks = entrances = handbrakes = wheelspins = replayConfirms = 0;
        brakeConfirmedReplay = false;
        invalidFraction = false;
        for (int frame = 0; frame <= 2 * refresh; ++frame) {
            DriveInput input;
            input.changeView = input.horn = input.handbrake = input.enterExit = frame == 1;
            input.wheelspin = frame == refresh / 2 + 1;
            input.replayConfirm = frame == refresh + 1;
            // Nanosecond rounding and display prediction jitter should not bunch up motion.
            const auto jitter = frame > 0 && frame < 2 * refresh ? (frame % 3 - 1) * 150000 : 0;
            const auto time = frame * 1000000000LL / refresh + jitter;
            clock.advance(1000000000LL + time, input);
            invalidFraction |= clock.fraction() < 0.f || clock.fraction() > 1.f;
            const double renderedTick = (gameTicks - 1) + double(clock.fraction());
            if (std::abs(renderedTick - time * double(driveGameHz) / 1000000000) > 0.000001) {
                std::fprintf(stderr, "%d Hz presented tick %.6f at %lld ns\n", refresh, renderedTick, time);
                return 1;
            }
        }
        // There is one initial simulation sample at t=0.
        if (gameTicks != 61 || physicsSteps != 145 || invalidFraction ||
            changedView != 1 || entrances != 1 || honks != 1 || handbrakes != 1 || wheelspins != 1 ||
            replayConfirms != 1 || brakeConfirmedReplay) {
            std::fprintf(stderr, "%d Hz produced %d game ticks and %d physics steps\n", refresh, gameTicks, physicsSteps);
            return 1;
        }
        clock.reset();
        clock.advance(90000000000LL, {});
        if (physicsSteps != 146) {
            std::fprintf(stderr, "%d Hz advanced the world while paused\n", refresh);
            return 1;
        }
    }
    DriveClock clock;
    gameTicks = changedView = 0;
    clock.advance(1000000000LL, {});
    DriveInput toggle;
    toggle.changeView = true;
    clock.advance(1005000000LL, toggle);
    clock.advance(1019000000LL, toggle);
    clock.advance(1080000000LL, {});
    if (changedView != 2) {
        std::fprintf(stderr, "Two camera presses between game ticks produced %d view changes\n", changedView);
        return 1;
    }

    DriveInput grip;
    grip.wheelspin = true;
    wheelspins = 0;
    clock.advance(1180000000LL, grip); // Three game ticks while held.
    clock.advance(1185000000LL, {});
    if (wheelspins != 3) return 1;
    clock.advance(1186000000LL, grip); // Pause before the pending tap reaches the car.
    clock.reset();
    clock.advance(2000000000LL, {});
    clock.advance(2100000000LL, {});
    if (wheelspins != 3) {
        std::fputs("Wheelspin survived a pause\n", stderr);
        return 1;
    }

    // The final accelerated frame must stay black, even for a skip that ends in one tick.
    constexpr int cutsceneLengths[] = {1, 120};
    for (int length : cutsceneLengths) {
        DriveClock skip;
        std::int64_t time = 1000000000;
        constexpr std::int64_t frame = 13888889;
        skip.advance(time, {});
        cutsceneTicks = length;
        do {
            skip.advance(time += frame, toggle);
            if (skip.cutsceneFade() != 255 || changedView != 2) {
                std::fputs("Cutscene frames or camera changes escaped the skip\n", stderr);
                return 1;
            }
        } while (cutsceneTicks > 0);
        int previous = 255;
        for (int i = 0; i < 13; ++i) {
            skip.advance(time += frame, {});
            const int fade = skip.cutsceneFade();
            if (fade >= previous || (fade == 0) != (i == 12)) {
                std::fputs("Cutscene skip did not fade back to gameplay\n", stderr);
                return 1;
            }
            previous = fade;
        }
    }
}
