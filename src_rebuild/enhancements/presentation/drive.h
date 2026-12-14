#pragma once

#include <cstdint>

// Coordinates in metres relative to the seated player. Rotation maps PSX
// camera-local axes (right, down, forward) into the seated reference frame.
struct DriveView {
    // The starter cars are about 1.1 city metres wide. At this scale they
    // appear about 1.8 m wide both from the seat and when standing beside them.
    static constexpr float firstPersonScale = .60f;

    // Neutral eye height in city units, before the headset's vertical offset.
    static constexpr int standingEyeHeight(int unitsPerMetre) {
        return int(1.62f * firstPersonScale * unitsPerMetre + .5f);
    }

    float rotation[3][3];
    float offset[3];
    float horizontalHalfAngle;

    // Eye separation and head movement must use the same length conversion.
    void scalePosition(float scale) {
        for (float& coordinate : offset) coordinate *= scale;
    }
};

// Game-side callbacks, invoked on the SDL/GL thread.
struct DriveInput {
    float steer{}, forward{}, gas{}, brake{};
    float turn{};
    int headYaw{};
    bool changeView{}, horn{}, enterExit{}, handbrake{}, wheelspin{}, fastSteer{};
    bool lookBack{}, replayConfirm{};
    std::uint16_t extraButtons{}, directorButtons{};
};
int QuestFootCameraYaw();
bool DriveDriverSeatSelected();
bool DriveCameraHidesCar(int view, int carId, bool inside);
unsigned QuestFootMovement();
constexpr int driveGameHz = 30;
constexpr int drivePhysicsHz = 72;
void DrivePhysicsTick(bool gameTick, float fraction);
void DriveTick(const DriveInput& input);
void BeginDriveFrame(float alpha, DriveView listener, int cutsceneFade);
void EndDriveFrame();
void DrawDriveView(DriveView eye);
// Single-player NTSC display used by the game's overhead map and gauges.
constexpr int driveHudWidth = 320, driveHudHeight = 240;
bool DriveSceneReady();
void DriveClearColor(float rgb[3]);
bool DriveSkipCutscene();
bool DriveSkippingCutscene();
bool DriveFastReplay();
bool DriveHudVisible();
void DriveDrawHud();
