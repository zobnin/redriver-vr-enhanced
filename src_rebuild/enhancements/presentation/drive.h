#pragma once

#include <cstdint>

// Coordinates in metres relative to the seated player. Rotation maps PSX
// camera-local axes (right, down, forward) into the seated reference frame.
struct DriveView {
    float rotation[3][3];
    float offset[3];
    float horizontalHalfAngle;
};

// Game-side callbacks, invoked on the SDL/GL thread.
struct DriveInput {
    float steer{}, forward{}, gas{}, brake{};
    float turn{};
    int headYaw{};
    bool changeView{}, horn{}, enterExit{}, handbrake{};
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
void BeginDriveFrame(float alpha, const DriveView& listener, int cutsceneFade);
void EndDriveFrame();
void DrawDriveView(const DriveView& eye);
// Single-player NTSC display used by the game's overhead map and gauges.
constexpr int driveHudWidth = 320, driveHudHeight = 240;
bool DriveSceneReady();
void DriveClearColor(float rgb[3]);
bool DriveSkipCutscene();
bool DriveSkippingCutscene();
bool DriveFastReplay();
bool DriveHudVisible();
void DriveDrawHud();
