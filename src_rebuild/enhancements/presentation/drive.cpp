#include <algorithm>
#include <cmath>
#include "port_log.h"
#include "drive.h"
#include "settings.h"
#include <reactphysics3d/mathematics/Matrix3x3.h>
#include <reactphysics3d/mathematics/Quaternion.h>
#include "driver_seat.h"
#include "cabin_mirror.h"
#include "performance_gpu.h"
#include "performance.h"
#include "city_gpu.h"
#include "ped_gallery.h"
#include "cabin_test.h"
#include "foot_controls.h"
#include "pedals.h"
#include "driver2.h"
#include "C/bomberman.h"
#include "C/job_fx.h"
#include "C/main.h"
#include "C/loadview.h"
#include "C/map.h"
#include "C/spool.h"
#include "C/mission.h"
#include "C/glaunch.h"
#include "C/camera.h"
#include "C/cars.h"
#include "distant_cars.h"
#include "driver1/runtime/story.h"
#include "driver1/runtime/credits.h"
#include "driver1/runtime/flyby.h"
#include "driver1/runtime/metro.h"
#include "actor_appearance.h"
#include "civilian_body.h"
#include "C/convert.h"
#include "C/debris.h"
#include "weather.h"
#include "C/draw.h"
#include "C/drivinggames.h"
#include "C/mdraw.h"
#include "C/cutscene.h"
#include "C/director.h"
#include "C/pause.h"
#include "C/event.h"
#include "scenery.h"
#include "tracks.h"
#include "lighting.h"
#include "helicopter.h"
#include "pass.h"
#include "cabin_audio.h"
#include "streets.h"
#include "street_events.h"
#include "C/players.h"
#include "C/system.h"
#include "C/pad.h"
#include "C/pedest.h"
#include "C/sky.h"
#include "C/shadow.h"
#include "ASM/rndrasm.h"

bool DriveSceneReady() { return FrameCnt > 0; }
void DriveClearColor(float rgb[3]) {
    if (Driver1::Flyby::showingTitle()) std::fill_n(rgb, 3, 0.f);
    else QuestSkyClearColor(rgb);
}
bool DriveSkipCutscene() {
    if (!pauseflag && Driver1::Flyby::active()) {
        Driver1::Flyby::skip();
        return true;
    }
    if (!gInGameCutsceneActive || NoPlayerControl || pauseflag) return false;
    gSkipInGameCutscene = 1;
    return true;
}
bool DriveSkippingCutscene() { return gSkipInGameCutscene != 0 || Driver1::Flyby::skipping(); }
bool DriveFastReplay() { return NoPlayerControl && FastForward && !pauseflag; }

namespace {
constexpr char chaseView = char(DriveCamera::chase), firstPersonView = char(DriveCamera::bumper),
               driverSeatView = char(DriveCamera::seat);
char carView, footView;
int footCameraYaw = -1;
bool turnReady = false;
unsigned footMovement = QuestFoot::movement(0, 0);

bool playerOwnsCamera() {
    return !Driver1::Credits::active() && !NoPlayerControl && !gInGameCutsceneActive && !events.cameraEvent &&
           !Driver1::Flyby::cameraActive() && !Driver1Story::sceneCameraActive();
}

void selectPlayerView(char view) {
    // Both in-car views share the engine camera ID stored in replays.
    MainPlayer.cameraView = cameraview = view == driverSeatView ? firstPersonView : view;
    MainPlayer.cameraCarId = MainPlayer.playerCarId;
    if (view == chaseView) {
        const int heading = MainPlayer.cameraCarId < 0 ? MainPlayer.dir : car_data[MainPlayer.cameraCarId].hd.direction;
        gCameraAngle = 2048;
        MainPlayer.cameraAngle = (heading + gCameraAngle) & 4095;
        MainPlayer.cameraDist = CityLength(GameLevel, 1000); // PlaceCameraFollowCar resolves the distance against scenery.
        MainPlayer.headPos = MainPlayer.headTarget = MainPlayer.headTimer = 0;
    }
}

struct CarPose {
    MATRIX world, draw;
    VECTOR_NOPAD boxCenter;
    short frontWheel, rearWheel, steering;
    char compression[4];
    int control, model;
};
struct ScenePose {
    CarPose cars[MAX_CARS];
    VECTOR eye;
    MATRIX camera;
    SVECTOR angles;
    int view, subject, seatYaw;
};
ScenePose previousPose, simulationPose;
bool havePreviousPose;
float streetFrameFraction;
int cutsceneSkipFade;
float frameSeatYaw;
bool updateMirror;
const CAR_DATA* mirrorCar;
int mirrorModel, mirrorTick = -1;

bool trafficInMirror(const CAR_DATA& subject) {
    const auto& rotation = subject.hd.drawCarMat.m;
    const float metre = CityUnitsPerMetre(GameLevel);
    for (int i=0; i<MAX_CARS; ++i) {
        const auto& car = car_data[i];
        if (&car == &subject || car.controlType == CONTROL_TYPE_NONE) continue;
        const float x = car.hd.where.t[0] - subject.hd.where.t[0];
        const float z = car.hd.where.t[2] - subject.hd.where.t[2];
        // The shared rear camera looks along the body's positive Z axis.
        const float rear = (x*rotation[0][2] + z*rotation[2][2])/ONE;
        if (rear < -3.f*metre || rear > 65.f*metre) continue;
        const float side = (x*rotation[0][0] + z*rotation[2][0])/ONE;
        if (std::abs(side) <= std::max(0.f,rear)*CabinMirror::lens.right + 4.f*metre)
            return true;
    }
    return false;
}

namespace rp = reactphysics3d;

// The flight starts at the last displayed eye, expressed relative to the subject.
// Steering or switching views again therefore keeps the camera attached to the ride.
struct DisplayedEye {
    VECTOR eye{}, origin{};
    MATRIX rotation{};
    int subject = -2, yaw{};
    float trackingScale = 1.f;
};
DisplayedEye displayedEye, flightStart;
int flightTick = -1;
constexpr int flightTicks = 14;
bool flightOverRoof, flightUsesSeat, drawingFlight, hideFlightCar;
CAR_DATA* simulationSeat;
char simulationView;

DisplayedEye currentEye() {
    DisplayedEye pose;
    pose.eye = camera_position;
    pose.rotation = camera_matrix;
    // The pedestrian already owns the view while the door animation still
    // holds the car ID. Camera 2 alone also matches the bumper view.
    const bool firstPersonOnFoot = MainPlayer.pPed && MainPlayer.cameraView == firstPersonView && playerOwnsCamera();
    if (DriverSeat::subject || firstPersonOnFoot) pose.trackingScale = DriveView::firstPersonScale;
    pose.subject = MainPlayer.pPed ? -1 : MainPlayer.playerCarId;
    if (pose.subject >= 0) {
        const auto& car = car_data[pose.subject];
        pose.origin = {car.hd.where.t[0], -car.hd.where.t[1], car.hd.where.t[2]};
        pose.yaw = ratan2(car.hd.where.m[0][2], car.hd.where.m[2][2]);
    } else {
        pose.origin = {MainPlayer.pos[0], -MainPlayer.pos[1], MainPlayer.pos[2]};
        pose.yaw = MainPlayer.dir;
    }
    return pose;
}

rp::Quaternion orientation(const MATRIX& m) {
    rp::Matrix3x3 axes;
    for (int col = 0; col < 3; ++col) {
        const rp::Vector3 v(m.m[0][col], m.m[1][col], m.m[2][col]);
        const float length = std::max(1.f, v.length());
        for (int row = 0; row < 3; ++row) axes[row][col] = v[row]/length;
    }
    return rp::Quaternion(axes).getUnit();
}

void startFlight(char from, char to) {
    const auto now = currentEye();
    flightStart = displayedEye.subject == now.subject ? displayedEye : now;
    const bool continuing = flightTick >= 0;
    flightOverRoof = from == chaseView || to == chaseView || (continuing && flightOverRoof);
    flightUsesSeat = from == driverSeatView || to == driverSeatView || (continuing && flightUsesSeat);
    flightTick = FrameCnt;
}

void presentFlight(float alpha) {
    auto to = currentEye();
    const float elapsed = FrameCnt - 1 - flightTick + alpha;
    if (flightTick < 0 || elapsed >= flightTicks || flightStart.subject != to.subject || !playerOwnsCamera()) {
        flightTick = -1;
    } else {
        const float t = std::clamp(elapsed / flightTicks, 0.f, 1.f);
        const float mix = t*t*(3.f-2.f*t);
        const float halfYaw = DIFF_ANGLES(flightStart.yaw, to.yaw) * (3.14159265f / 4096.f);
        const rp::Quaternion turn(0, std::sin(halfYaw), 0, std::cos(halfYaw));
        const auto& a = flightStart;
        // Crossing a window changes which mesh is drawn. Keep stereo depth
        // continuous there, including when another switch interrupts the flight.
        to.trackingScale = a.trackingScale + (to.trackingScale - a.trackingScale) * mix;
        const auto offset = turn * rp::Vector3(a.eye.vx-a.origin.vx, a.eye.vy-a.origin.vy, a.eye.vz-a.origin.vz);
        auto coord = [mix](int origin, float start, int dest) {
            return origin + int(std::lround(start*(1.f-mix) + (dest-origin)*mix));
        };
        camera_position = {coord(to.origin.vx,offset.x,to.eye.vx), coord(to.origin.vy,offset.y,to.eye.vy),
                           coord(to.origin.vz,offset.z,to.eye.vz)};
        if (to.subject >= 0 && flightOverRoof) {
            const int roof = to.origin.vy - car_data[to.subject].hd.oBox.length[1];
            const float clearance = std::clamp(std::min(to.origin.vy + offset.y, float(to.eye.vy)) - roof,
                                               0.f, float(CityLength(GameLevel, 265)));
            camera_position.vy -= int(std::lround(clearance*4.f*mix*(1.f-mix)));
        }
        const auto rotation = rp::Quaternion::slerp(turn * orientation(a.rotation), orientation(to.rotation), mix).getMatrix();
        for (int col = 0; col < 3; ++col) {
            // Preserve the engine's projection scale (including PAL aspect).
            const float scale = rp::Vector3(to.rotation.m[0][col],to.rotation.m[1][col],to.rotation.m[2][col]).length();
            for (int row = 0; row < 3; ++row) camera_matrix.m[row][col] = std::lround(rotation[row][col]*scale);
        }
        drawingFlight = true;
        if (to.subject >= 0) {
            auto& car = car_data[to.subject];
            const auto& box = car.hd.oBox;
            const rp::Vector3 fromBox(camera_position.vx-box.location.vx, camera_position.vy+box.location.vy,
                                      camera_position.vz-box.location.vz);
            const auto local = orientation(car.hd.drawCarMat).getInverse() * fromBox;
            hideFlightCar = !flightOverRoof || (std::abs(local.x) <= box.length[0] &&
                std::abs(local.y) <= box.length[1] && std::abs(local.z) <= box.length[2]);
            DriverSeat::subject = nullptr;
            if (flightUsesSeat && DriverSeat::available(car) && DriverSeat::inCabin(car, camera_position)) {
                hideFlightCar = true;
                DriverSeat::subject = &car;
            }
        } else {
            const float distance = std::hypot(float(camera_position.vx-to.origin.vx), float(camera_position.vz-to.origin.vz));
            MainPlayer.cameraView = distance < CityLength(GameLevel, 80) ? firstPersonView : chaseView;
        }
    }
    displayedEye = to;
    displayedEye.eye = camera_position;
    displayedEye.rotation = camera_matrix;
}

void capturePose(ScenePose& pose) {
    for (int i = 0; i < MAX_CARS; ++i) {
        const auto& car = car_data[i];
        pose.cars[i] = {car.hd.where, car.hd.drawCarMat, car.hd.oBox.location,
                        FrontWheelRotation[i], BackWheelRotation[i], car.wheel_angle,
                        {car.hd.wheel[0].susCompression, car.hd.wheel[1].susCompression,
                         car.hd.wheel[2].susCompression, car.hd.wheel[3].susCompression},
                        car.controlType, car.ap.model};
    }
    pose.eye = camera_position;
    pose.camera = camera_matrix;
    pose.angles = camera_angle;
    if (Driver1::Flyby::cameraActive()) pose.view = -1;
    else if (Driver1Story::sceneCameraActive() || events.cameraEvent) pose.view = -2;
    else pose.view = DriverSeat::subject ? driverSeatView : MainPlayer.cameraView;
    pose.subject = MainPlayer.cameraCarId;
    pose.seatYaw = DriverSeat::lookYaw;
}

int blend(int from, int to, float alpha) {
    return from + std::lround((to - from) * alpha);
}

int blendAngle(int from, int to, float alpha) {
    return from + std::lround(DIFF_ANGLES(from, to) * alpha);
}

bool continuousPose(const MATRIX& a, const MATRIX& b) {
    // Camera cuts and recycled traffic slots can change orientation in one tick.
    int trace = 0;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) trace += (a.m[r][c] * b.m[r][c]) / ONE;
    return trace > 2 * ONE;
}

void blendRotation(MATRIX& result, const MATRIX& a, const MATRIX& b, float alpha) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) result.m[r][c] = blend(a.m[r][c], b.m[r][c], alpha);
}

void interpolateScenePose(float alpha) {
    for (int i = 0; i < MAX_CARS; ++i) {
        const auto& a = previousPose.cars[i];
        const auto& b = simulationPose.cars[i];
        if (b.control == CONTROL_TYPE_NONE || a.control != b.control || a.model != b.model ||
            std::abs(a.world.t[0] - b.world.t[0]) > 2048 || std::abs(a.world.t[1] - b.world.t[1]) > 2048 ||
            std::abs(a.world.t[2] - b.world.t[2]) > 2048 ||
            !continuousPose(a.world, b.world)) continue;
        auto& hd = car_data[i].hd;
        for (int axis = 0; axis < 3; ++axis) hd.where.t[axis] = blend(a.world.t[axis], b.world.t[axis], alpha);
        blendRotation(hd.where, a.world, b.world, alpha);
        blendRotation(hd.drawCarMat, a.draw, b.draw, alpha);
        hd.oBox.location = {blend(a.boxCenter.vx, b.boxCenter.vx, alpha), blend(a.boxCenter.vy, b.boxCenter.vy, alpha),
                            blend(a.boxCenter.vz, b.boxCenter.vz, alpha)};
        FrontWheelRotation[i] = blendAngle(a.frontWheel, b.frontWheel, alpha) & 4095;
        BackWheelRotation[i] = blendAngle(a.rearWheel, b.rearWheel, alpha) & 4095;
        car_data[i].wheel_angle = blend(a.steering, b.steering, alpha);
        for (int wheel = 0; wheel < 4; ++wheel)
            hd.wheel[wheel].susCompression = blend(a.compression[wheel], b.compression[wheel], alpha);
    }
    const auto& a = previousPose;
    const auto& b = simulationPose;
    if (a.view != b.view || a.subject != b.subject || std::abs(a.eye.vx - b.eye.vx) > 2048 ||
        std::abs(a.eye.vy - b.eye.vy) > 2048 || std::abs(a.eye.vz - b.eye.vz) > 2048 ||
        !continuousPose(a.camera, b.camera)) return;
    camera_position = {blend(a.eye.vx, b.eye.vx, alpha), blend(a.eye.vy, b.eye.vy, alpha), blend(a.eye.vz, b.eye.vz, alpha)};
    blendRotation(camera_matrix, a.camera, b.camera, alpha);
    if (b.view == driverSeatView)
        frameSeatYaw = a.seatYaw + DIFF_ANGLES(a.seatYaw, b.seatYaw) * alpha;
    camera_angle = {short(blendAngle(a.angles.vx, b.angles.vx, alpha)), short(blendAngle(a.angles.vy, b.angles.vy, alpha)),
                    short(blendAngle(a.angles.vz, b.angles.vz, alpha))};
}
}

static VECTOR stereoCentre;
const VECTOR& DriveViewCentre() { return stereoCentre; }

bool DriveCameraHidesCar(int view, int carId, bool inside) {
    return drawingFlight && view == 0 && carId == MainPlayer.playerCarId ? hideFlightCar : inside;
}
int QuestFootCameraYaw() { return footCameraYaw; }
bool DriveDriverSeatSelected() {
    return carView == driverSeatView && !MainPlayer.pPed && MainPlayer.playerCarId >= 0 &&
           MainPlayer.cameraCarId == MainPlayer.playerCarId && playerOwnsCamera();
}
unsigned QuestFootMovement() { return footMovement; }

// Every view in one displayed frame shares the interpolated world, light list
// and shadow maps. EndDriveFrame restores authoritative poses before the next tick.
void BeginDriveFrame(float alpha, DriveView listener, int cutsceneFade) {
    streetFrameFraction = alpha;
    cutsceneSkipFade = cutsceneFade;
    if (QuestInPedGallery()) {
        QuestGalleryCamera(alpha);
    } else {
        capturePose(simulationPose);
        frameSeatYaw = simulationPose.seatYaw;
        if (havePreviousPose) interpolateScenePose(alpha);
        // The seat and its window frames must use the same body pose, even on a camera cut.
        if (DriverSeat::subject) camera_position = DriverSeat::eye(*DriverSeat::subject);
        simulationSeat = DriverSeat::subject;
        simulationView = MainPlayer.cameraView;
        presentFlight(alpha);
        listener.scalePosition(displayedEye.trackingScale);
        stereoCentre = camera_position;
        int offset[3];
        for (int i = 0; i < 3; ++i) {
            const auto& r = camera_matrix.m[i];
            offset[i] = std::lround((r[0]*listener.offset[0] + r[1]*listener.offset[1] +
                                     r[2]*listener.offset[2]) * (float(CityUnitsPerMetre(GameLevel))/ONE));
        }
        stereoCentre.vx += offset[0];
        stereoCentre.vy += offset[1];
        stereoCentre.vz += offset[2];
        const float fraction = havePreviousPose ? alpha : 1.f;
        QuestAppearance::beginFrame(fraction);
        QuestBeginCivilianFrame(fraction);
        QuestPrepareHelicopters(fraction);
        QuestPrepareEventFrame(fraction);
        if (Driver1Story::mission(gCurrentMissionNumber)) Driver1Story::prepareEventFrame(fraction);
        if (Driver1::hasEventTraffic(GameLevel)) Driver1::prepareMetroFrame(fraction);
        QuestPrepareFrameLights();
        QuestGpuProfile::Scope shadows(QuestGpuProfile::Pass::Shadows);
        QuestPrepareSunShadows();
    }
    QuestPassListener(listener);
}

void EndDriveFrame() {
    if (QuestInPedGallery()) return;
    for (int i = 0; i < MAX_CARS; ++i) {
        auto& hd = car_data[i].hd;
        const auto& p = simulationPose.cars[i];
        hd.where = p.world;
        hd.drawCarMat = p.draw;
        hd.oBox.location = p.boxCenter;
        FrontWheelRotation[i] = p.frontWheel;
        BackWheelRotation[i] = p.rearWheel;
        car_data[i].wheel_angle = p.steering;
        for (int wheel = 0; wheel < 4; ++wheel)
            hd.wheel[wheel].susCompression = p.compression[wheel];
    }
    drawingFlight = false;
    DriverSeat::subject = simulationSeat;
    MainPlayer.cameraView = simulationView;
    camera_position = simulationPose.eye;
    camera_matrix = simulationPose.camera;
    camera_angle = simulationPose.angles;
}

void DriveTick(const DriveInput& input) {
    if (Driver1::Flyby::active()) {
        capturePose(previousPose);
        havePreviousPose = true;
        const bool hadScriptCamera = Driver1::Flyby::cameraActive();
        Driver1::Flyby::advance();
        // The flyby holds the world still, but rain keeps falling past its camera.
        if (!pauseflag) CityWeather::step(CurrentRainIntensity(gWeather),false);
        if (hadScriptCamera && playerOwnsCamera()) {
            carView = char(PreferredCamera(false));
            footView = char(PreferredCamera(true));
            selectPlayerView(MainPlayer.pPed ? footView : carView);
        }
        InitCamera(&MainPlayer);
        CabinAudio::step(DriverSeat::subject != nullptr);
        if (doSpooling) {
            const bool scriptCamera = Driver1::Flyby::cameraActive();
            const bool returningToPlayer = hadScriptCamera && !scriptCamera;
            // Finish the camera's reads before reusing its map slots for the car.
            if (returningToPlayer) SpoolSYNC();
            CheckValidSpoolData();
            ControlMapAt(scriptCamera ? camera_position : *MainPlayer.spoolXZ);
            if (returningToPlayer) {
                SpoolSYNC();
                CheckValidSpoolData();
            }
        }
        return;
    }
    if (QuestInPedGallery()) {
        QuestStepPedGallery(input);
        SetDispMask(1);
        ++FrameCnt;
        return;
    }
    QuestCaptureCivilianStep();
    capturePose(previousPose);
    havePreviousPose = FrameCnt > 0;
    ClearCurrentDrawBuffers();
    PAD& pad = Pads[0];
    const bool onFoot = MainPlayer.pPed != nullptr;
    const bool horn = !onFoot && input.horn;
    unsigned short buttons = input.extraButtons;
    if (input.enterExit && gLoadedMotionCapture) buttons |= MPAD_R3;
    pad.pedalPressure = 0;
    if (!onFoot) {
        const int braking = QuestPedals::quantize(input.brake);
        pad.pedalPressure = braking ? braking : QuestPedals::quantize(input.gas);
        if (pad.pedalPressure) buttons |= braking ? CAR_PAD_BRAKE : CAR_PAD_ACCEL;
        if (input.fastSteer) buttons |= CAR_PAD_FASTSTEER;
        if (horn) buttons |= MPAD_R1;
        if (input.handbrake) buttons |= CAR_PAD_HANDBRAKE;
        else if (input.wheelspin) buttons |= CAR_PAD_WHEELSPIN;
        if (playerOwnsCamera()) {
            if (input.lookBack) buttons |= CAMERA_PAD_LOOK_BACK_DED;
            else if (input.turn < -.65f) buttons |= CAMERA_PAD_LOOK_LEFT;
            else if (input.turn > .65f) buttons |= CAMERA_PAD_LOOK_RIGHT;
        }
    }
    pad.active = 1;
    pad.type = 4;
    pad.mapnew = buttons & ~pad.mapped;
    pad.mapped = buttons;
    if (NoPlayerControl) {
        extern short padd, paddp;
        unsigned short replayPad = 0;
        if (input.steer < -.55f) replayPad |= MPAD_D_LEFT;
        if (input.steer > .55f) replayPad |= MPAD_D_RIGHT;
        if (input.forward < -.55f) replayPad |= MPAD_D_DOWN;
        if (input.forward > .55f) replayPad |= MPAD_D_UP;
        if (input.replayConfirm) replayPad |= MPAD_CROSS;
        if (input.enterExit) replayPad |= MPAD_L1;
        if (input.horn) replayPad |= MPAD_R1;
        if (input.gas > .5f) replayPad |= MPAD_R2;
        if (input.brake > .5f) replayPad |= MPAD_L2;
        if (input.directorButtons) replayPad = input.directorButtons;
        paddp = replayPad & ~padd;
        padd = replayPad;
        pad.mapped = pad.mapnew = 0;
    }
    // DualShock reads an unsigned byte centred at 128. SDL supplies (byte - 128) / 128.
    pad.mapanalog[2] = static_cast<char>(std::clamp(std::lround(input.steer * 128.f), -128L, 127L));
    pad.mapanalog[3] = onFoot ? static_cast<char>(-input.forward * 127) : 0;
    if (Driver1::Credits::active()) Driver1::Credits::step(pad);
    pad_connected = 1;
    // The replay director writes both engine view fields while it owns the camera.
    char& playerView = onFoot ? footView : carView;
    const bool hadPlayerCamera = playerOwnsCamera();
    if (FrameCnt == 0) {
        mirrorCar = nullptr;
        mirrorTick = -1;
        footCameraYaw = -1;
        turnReady = false;
        PortLog(PortLogLevel::info, "REDRIVER2-VR", "Starting ride in %s (time=%d, mission=%d)",
                            LevelNames[GameLevel], gTimeOfDay, gCurrentMissionNumber);
        flightTick = -1;
        displayedEye.subject = -2;
        if (CabinTest::active()) {
            carView = driverSeatView;
            footView = firstPersonView;
        } else {
            carView = char(QuestBenchmarkActive() ? QuestBenchmarkCamera() : PreferredCamera(false));
            footView = char(PreferredCamera(true));
        }
        if (hadPlayerCamera) selectPlayerView(playerView);
        QuestAppearance::resetCars();
        QuestInitPassEffects();
        QuestBeginPassTick();
        QuestInitScenery();
        QuestInitCity();
        QuestInitCrossTraffic();
        QuestResetStreets();
    }
    if (onFoot && hadPlayerCamera) {
        if (footCameraYaw < 0)
            footCameraYaw = (FrameCnt ? -camera_angle.vy : MainPlayer.dir) & 4095;
        if (std::fabs(input.turn) < .35f) turnReady = true;
        if (turnReady && std::fabs(input.turn) > .7f) {
            footCameraYaw = (footCameraYaw + (input.turn > 0 ? 341 : -341)) & 4095;
            turnReady = false;
        }
    } else {
        footCameraYaw = -1;
        turnReady = false;
    }
    if (input.changeView && hadPlayerCamera) {
        const char from = playerView;
        if (playerView == chaseView) playerView = firstPersonView;
        else if (playerView == firstPersonView && !onFoot) playerView = driverSeatView;
        else playerView = chaseView;
        startFlight(from, playerView);
        selectPlayerView(playerView);
        if (!CabinTest::active() && !QuestBenchmarkActive() && !SavePreferredCamera(onFoot, DriveCamera(playerView)))
            PortLog(PortLogLevel::error, "REDRIVER2-VR", "Could not save camera preference");
        PortLog(PortLogLevel::info, "REDRIVER2-VR", "Camera switched to %s",
                            playerView == chaseView ? "chase" : playerView == driverSeatView ? "driver seat" : "first-person");
    }
    InitCamera(&MainPlayer);
    footMovement = QuestFoot::movement(0, 0);
    if (onFoot && !NoPlayerControl) {
        constexpr float deadzone = .16f;
        const float radius = std::min(1.f, std::hypot(input.steer, input.forward));
        if (radius > deadzone) {
            const int strength = 1 + std::lround((radius - deadzone) * 14 / (1 - deadzone));
            const int direction = std::lround(std::atan2(input.steer, input.forward) * (4096.0 / 6.28318530718));
            footMovement = QuestFoot::movement(input.headYaw - camera_angle.vy + direction, strength);
        }
    }
    if (Driver1Story::mission(gCurrentMissionNumber)) Driver1Story::captureEventStep();
    if (Driver1::hasEventTraffic(GameLevel)) Driver1::stepMetro();
    QuestCaptureEventStep();
    StepGame();
    if (GameType == GAME_MISSION) QuestStepMissionTitle();
    const bool ownsCamera = playerOwnsCamera();
    const bool changedSubject = onFoot != (MainPlayer.pPed != nullptr);
    if (!ownsCamera || !hadPlayerCamera || changedSubject) {
        flightTick = -1;
        displayedEye.subject = -2;
    }
    if (ownsCamera) {
        if (!hadPlayerCamera || changedSubject)
            selectPlayerView(MainPlayer.pPed ? footView : carView);
        else if (onFoot || MainPlayer.pPed)
            MainPlayer.cameraView = cameraview = playerView; // Preserve the choice during door animations.
    }
    QuestFlushTracks();
    InitCamera(&MainPlayer);
    const auto* seat = DriverSeat::subject;
    if (!seat || mirrorCar != seat || mirrorModel != seat->ap.model) mirrorTick = -1;
    mirrorCar = seat;
    if (seat) mirrorModel = seat->ap.model;
    // Tick count here precedes the increment below. An overdue update stays
    // pending while both mirrors are out of view or the target is unavailable.
    updateMirror = seat && (mirrorTick < 0 || FrameCnt+1-mirrorTick >= 2 || trafficInMirror(*seat));
    CabinAudio::step(DriverSeat::subject != nullptr);
    DriverSeat::stepSteering(FrameCnt == 0);
    if (!pauseflag) {
        const int rain=StepRainIntensity(gWeather);
        CityWeather::step(rain,ownsCamera);
        const int id=MainPlayer.playerCarId;
        DriverSeat::stepRain(unsigned(id)<MAX_CARS ? &car_data[id] : nullptr,rain,FrameCnt==0);
    }
    QuestStepPassEffects();
    QuestBeginPassTick();
    QuestStepLights();
    if (!Driver1::Credits::active()) {
        QuestStepStreets(horn && !gStopPadReads);
        if (!CabinTest::active()) QuestStepCrossTraffic();
    }
    QuestStepCivilianStances();
    SetDispMask(1);
    ++FrameCnt;
}

static void drawDriveWorld(const VECTOR& basePosition, bool rear, bool mirrorCity) {
    ObjectDrawnValue = (ObjectDrawnValue + 1) & 4095;
    if (gLoadedMotionCapture) {
        SetupDrawMapPSX();
        DrawAllPedestrians();
        setupYet = 0; // The bridge pass may change the camera and its visibility cell.
    }
    // Movable bridge and ferry decks live in separate map object lists.
    DrawEvents(1);
    Set_Inv_CameraMatrix();
    SetCameraVector();
    setupYet = 0;
    DrawMapPSX(&ObjectDrawnValue,mirrorCity ? 24 : -1);
    DrawCityEventModels();
    if (Driver1::hasEventTraffic(GameLevel)) Driver1::drawMetro();
    if (Driver1Story::mission(gCurrentMissionNumber)) Driver1Story::drawEvent();
    if (mirrorCity) QuestDrawIncident();
    else QuestDrawStreets();
    DrawSmashable_sprites();
    DrawQuestSkyDome(basePosition);
    if (!mirrorCity) DrawTyreTracks();
    DrawDebris(streetFrameFraction);
    CityWeather::drawRain(streetFrameFraction,!rear && DriverSeat::subject);
    DrawAllTheCars(0);
    if (!rear && DriverSeat::subject) DriverSeat::draw(*DriverSeat::subject,streetFrameFraction);
    if (Driver1::Credits::active()) Driver1::Credits::drawTraffic(streetFrameFraction);
    else if (CabinTest::active()) CabinTest::drawMarkings();
    else QuestDrawCrossTraffic(streetFrameFraction);
    DrawDrivingGames();
    DrawThrownBombs();
    DrawAllExplosions();
    if (!rear && GameType != GAME_TAKEADRIVE && !gShowMap && !NoPlayerControl && !gInGameCutsceneActive && !bMissionTitleFade)
        DrawWorldTargets();
    QuestDrawWater();
}

static void renderView(const VECTOR& skyOrigin, float horizontalHalfAngle, bool rear) {
    InvertMatrix(&camera_matrix, &inv_camera_matrix);
    camera_angle.vy = -ratan2(camera_matrix.m[0][2], camera_matrix.m[2][2]);
    MATRIX billboard = identity;
    RotMatrixY(-camera_angle.vy, &billboard);
    MulMatrix0(&inv_camera_matrix, &billboard, &face_camera);
    FrAng = std::lround(horizontalHalfAngle * (4096.0 / 6.28318530718)) + 32;
    SetGeomScreen(scr_z = 160);
    SetGeomOffset(160, SCREEN_H / 2);
    Set_Inv_CameraMatrix();
    SetCameraVector();
    setupYet = 0;
    ClearCurrentDrawBuffers();
    QuestBeginSceneryEye();
    const bool drawCity = !QuestInPedGallery() && QuestHasCity();
    const bool mirrorCity = rear && drawCity;
    if (QuestInPedGallery()) QuestDrawPedGallery(streetFrameFraction);
    else drawDriveWorld(skyOrigin,rear,mirrorCity);
#ifdef DYNAMIC_LIGHTING
    gNumDlights = 0;
#endif
    // Each eye owns its color image. Match the draw page immediately instead
    // of displaying the previous PSX page as the desktop flip path does.
    DISPENV display = current->disp;
    display.disp.x = current->draw.ofs[0];
    display.disp.y = current->draw.ofs[1];
    PutDispEnv(&display);
    PutDrawEnv(&current->draw);
    const auto& lights = QuestPrepareEyeLights(rear ? camera_position : stereoCentre);
    using QuestGpuProfile::Pass;
    using QuestGpuProfile::Scope;
    const bool drawSilhouette = !rear && DriverSeat::subject && DriverSeat::hasSilhouette();
    if (drawCity || drawSilhouette) {
        auto* world = current->ot + OTSIZE - 2;
        const bool lateSky = drawCity && QuestBenchmarkSelectedEffect() != QuestBenchmarkEffect::BlendedWater;
        auto drawSky = [&] {
            const auto next = *world;
            termPrim(world);
            Scope measure(Pass::Sky);
            QuestSetSkyPass(true,lateSky);
            DrawOTag((u_long*)(world+1));
            QuestSetSkyPass(false,false);
            *world = next;
        };
        // BeginScene clears eye depth. Do this before any opaque surface writes it.
        if (lateSky) PsyX_BeginScene(); else drawSky();
        // The cabin writes real eye-space depth before the city. Only the
        // windows and uncovered road need the expensive world fragment shaders.
        if (drawSilhouette) DriverSeat::drawSilhouette();
        if (drawCity) {
            Scope measure(Pass::City);
            QuestDrawCity(lights,mirrorCity);
        }
        if (lateSky) drawSky();
        {
            Scope measure(Pass::World);
            DrawOTag((u_long*)world);
        }
        if (drawCity) {
            Scope measure(Pass::Fade);
            QuestDrawFadingFacades();
        }
    } else {
        Scope measure(Pass::World);
        DrawOTag((u_long*)(current->ot + OTSIZE - 1));
    }
    {
        Scope measure(Pass::Effects);
        if (drawCity) QuestDrawSearchlightShaft();
        if (!QuestInPedGallery()) QuestDrawEffectSprites();
        if (!rear && DriverSeat::subject && !QuestInPedGallery()) DriverSeat::drawWindscreen();
    }
    const int fade = std::max(Driver1::Flyby::fadeFromBlack(), rear ? 0 : cutsceneSkipFade);
    if (fade) {
        // A screen-space subtractive quad covers the whole eye, including the sky.
        DR_TPAGE blend{};
        POLY_F4 quad{};
        setDrawTPage(&blend, 1, 0, getTPage(0, 2, 0, 0));
        setPolyF4(&quad);
        if (fade < 255) {
            setSemiTrans(&quad, 1);
            setRGB0(&quad, fade, fade, fade);
        }
        setXYWH(&quad, -1024, -1024, 2048, 2048);
        setpgxpindex(&quad, 0xffff);
        catPrim(&blend, &quad);
        termPrim(&quad);
        DrawOTag(reinterpret_cast<u_long*>(&blend));
    }
    PsyX_EndScene();
}

void DrawDriveView(DriveView eye) {
    if (Driver1::Flyby::showingTitle()) return;
    // The street camera and the floating-point cabin transform share this eye.
    if (!QuestInPedGallery()) eye.scalePosition(displayedEye.trackingScale);
    const VECTOR basePosition = camera_position;
    const SVECTOR baseAngles = camera_angle;
    const MATRIX baseCamera = camera_matrix;
    const MATRIX baseInverse = inv_camera_matrix;
    const MATRIX baseFace = face_camera;
    const int baseScreen = scr_z;
    const int baseFrustum = FrAng;

    // Convert tracking metres to the active city’s units and compose each eye
    // with the car camera without writing its pose back into the player.
    int delta[3]{};
    for (int row = 0; row < 3; ++row) {
        float offset = 0;
        for (int k = 0; k < 3; ++k)
            offset += baseCamera.m[row][k] * eye.offset[k];
        delta[row] = std::lround(offset * (float(CityUnitsPerMetre(QuestInPedGallery() ? -1 : GameLevel)) / ONE));
        for (int col = 0; col < 3; ++col) {
            float axis = 0;
            for (int k = 0; k < 3; ++k)
                axis += baseCamera.m[row][k] * eye.rotation[k][col];
            camera_matrix.m[row][col] = std::lround(axis);
        }
    }
    camera_position.vx += delta[0];
    camera_position.vy += delta[1];
    camera_position.vz += delta[2];
    const bool mirrorsVisible = DriverSeat::subject && DriverSeat::placeEye(*DriverSeat::subject, frameSeatYaw, eye, drawingFlight);
    if (updateMirror && mirrorsVisible && !QuestInPedGallery() && CabinMirror::begin()) {
        const VECTOR eyePosition = camera_position;
        const MATRIX eyeMatrix = camera_matrix;
        DriverSeat::placeMirrorCamera(*DriverSeat::subject);
        renderView(camera_position,std::atan(CabinMirror::lens.right),true);
        CabinMirror::end();
        camera_position = eyePosition;
        camera_matrix = eyeMatrix;
        mirrorTick = FrameCnt;
        updateMirror = false;
    }
    renderView(basePosition,eye.horizontalHalfAngle,false);

    camera_position = basePosition;
    camera_angle = baseAngles;
    camera_matrix = baseCamera;
    inv_camera_matrix = baseInverse;
    face_camera = baseFace;
    FrAng = baseFrustum;
    SetGeomScreen(scr_z = baseScreen);
    setupYet = 0;
}
