#include <SDL.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include "game_host.h"
#include "Game/version.h"
#include "drive.h"
#include "driver1/runtime/credits.h"
#include "cabin_mirror.h"
#include "ride_menu.h"
#include "pass.h"
#include "light_gpu.h"
#include "projection.h"
#include "drive_clock.h"
#include "ped_gallery.h"
#include "city_gpu.h"
#include "performance.h"
#include "performance_gpu.h"
#include "driver2.h"
#include "C/camera.h"
#include "C/pad.h"
#include "C/mission.h"
#include "C/main.h"
#include <psx/libpad.h>

void SwitchMappings(int menu);

namespace {
enum class Layer { idle, city, hud, frontend, movie };
SDL_Window* window;
Layer layer = Layer::idle;
DriveClock simulation;
int width, height;
int previousButtons;
bool previousDebug, previousMenu, stickReady, wasFocused;
QuestLightView lens;
struct Viewport { int x, y, w, h; };
Viewport panel;
struct Motor { Uint16 strength; Uint64 until; };
Motor motors[2];

int64_t clockNs() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

void updateRumble(bool changed = false) {
    const Uint64 now = SDL_GetTicks64();
    for (auto& motor : motors) {
        if (motor.strength && motor.until <= now) {
            motor = {};
            changed = true;
        }
    }
    if (changed) {
        const Uint64 end = std::max(motors[0].until, motors[1].until);
        if (auto* controller = PsyX_GetSDLController(0))
            SDL_GameControllerRumble(controller, motors[0].strength, motors[1].strength,
                                     end > now ? static_cast<Uint32>(end - now) : 0);
    }
}

float axis(float analogue, int buttons, int positive, int negative) {
    const int digital = int((buttons & positive) != 0) - int((buttons & negative) != 0);
    return digital ? float(digital) : std::abs(analogue) > .12f ? analogue : 0.f;
}

float pressure(int key, int binding) {
    int keyCount;
    const Uint8* state = SDL_GetKeyboardState(&keyCount);
    if (key > 0 && key < keyCount && state[key]) return 1.f;
    return std::clamp(PsyX_GetControllerPressure(0, binding) / 32767.f, 0.f, 1.f);
}

struct Controls {
    DriveInput drive;
    GameMenuKey key = GameMenuKey::none;
    bool pause, debug, confirm, interact;
    float menuX, menuY;
};

Controls sampleControls(bool menu, bool focused) {
    SwitchMappings(menu || CurrentGameMode == GAMEMODE_DIRECTOR);
    PsyX_UpdateInput();
    const auto& raw = *reinterpret_cast<const PADRAW*>(padbuffer[0]);
    const int buttons = raw.status ? 0 : (~(raw.buttons[0] << 8 | raw.buttons[1])) & 0xffff;
    const bool debug = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_F2];
    // One physical press can map to different actions on each side of a menu.
    const bool accept = focused && wasFocused && menu == previousMenu;
    const int edge = accept ? buttons & ~previousButtons : 0;
    Controls in{};
    in.debug = accept && debug && !previousDebug;
    previousButtons = buttons;
    previousDebug = debug;
    previousMenu = menu;
    wasFocused = focused;

    auto stick = [&](int index) { return raw.status ? 0.f : (int(raw.analog[index]) - 128) / 128.f; };
    in.menuX = axis(stick(2), buttons, MPAD_D_RIGHT, MPAD_D_LEFT);
    in.menuY = axis(-stick(3), buttons, MPAD_D_UP, MPAD_D_DOWN);
    in.pause = (edge & MPAD_START) != 0;
    in.confirm = (edge & MPAD_CROSS) != 0;
    in.interact = (edge & MPAD_R3) != 0;
    if (edge & MPAD_TRIANGLE) in.key = GameMenuKey::back;
    else if (in.confirm) in.key = GameMenuKey::confirm;
    else if (edge & MPAD_D_UP) in.key = GameMenuKey::up;
    else if (edge & MPAD_D_DOWN) in.key = GameMenuKey::down;
    else if (edge & MPAD_D_LEFT) in.key = GameMenuKey::left;
    else if (edge & MPAD_D_RIGHT) in.key = GameMenuKey::right;
    const float ax = std::abs(in.menuX), ay = std::abs(in.menuY);
    if (std::max(ax, ay) < .35f) stickReady = true;
    else if (std::max(ax, ay) > .65f) {
        if (accept && stickReady && in.key == GameMenuKey::none)
            in.key = ay > ax ? (in.menuY > 0 ? GameMenuKey::up : GameMenuKey::down)
                             : (in.menuX > 0 ? GameMenuKey::right : GameMenuKey::left);
        stickReady = false;
    }
    in.drive.steer = in.menuX;
    in.drive.forward = axis(-stick(3), buttons, TANNER_PAD_GOFORWARD, TANNER_PAD_GOBACK);
    in.drive.lookBack = !raw.status && stick(1) > .7f;
    in.drive.turn = axis(stick(0), buttons, MPAD_R2, MPAD_L2);
    in.drive.gas = pressure(g_cfg_keyboardMapping.kc_cross, g_cfg_controllerMapping.gc_cross);
    in.drive.brake = pressure(g_cfg_keyboardMapping.kc_square, g_cfg_controllerMapping.gc_square);
    in.drive.changeView = edge & MPAD_SELECT;
    in.drive.horn = buttons & MPAD_R1;
    in.drive.handbrake = buttons & CAR_PAD_HANDBRAKE;
    in.drive.enterExit = in.interact || ((edge & CAR_PAD_LEAVECAR) && (buttons & CAR_PAD_LEAVECAR) == CAR_PAD_LEAVECAR);
    in.drive.extraButtons = buttons & (MPAD_L1 | MPAD_L2 | MPAD_R2 | MPAD_L3 | TANNER_PAD_POWER | TANNER_PAD_ACTION);
    in.drive.directorButtons = buttons;
    in.drive.replayConfirm = buttons & MPAD_CROSS;
    return in;
}

void clearWindow(bool city) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    const bool scissor = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glStencilMask(0xff);
    float rgb[3]{};
    if (city) DriveClearColor(rgb);
    glClearColor(rgb[0], rgb[1], rgb[2], 1.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}

void drawGame(int cutsceneFade) {
    using namespace QuestGpuProfile;
    const bool blackout = cutsceneFade == 255;
    if (QuestBenchmarkActive()) QuestBenchmarkBeginFrame();
    Scope frame(Pass::Frame);
    if (!blackout) {
        DriveView camera = {{{1,0,0},{0,1,0},{0,0,1}}, {}, std::atan(lens.right)};
        BeginDriveFrame(simulation.fraction(), camera, cutsceneFade);
        layer = Layer::city;
        {
            setEye(0);
            Scope eye(Pass::Eye);
            DrawDriveView(camera);
            setEye(-1);
        }
        EndDriveFrame();
        QuestSampleFps();
    }
    if ((!blackout && DriveHudVisible()) || QuestRideMenuVisible()) {
        Scope hud(Pass::Hud);
        layer = Layer::hud;
        if (QuestMapPanelOpaque()) clearWindow(false);
        DriveDrawHud();
    }
}
}

bool StartPresentation() {
    window = SDL_GL_GetCurrentWindow();
    if (!window) return false;
    SDL_SetWindowTitle(window, GAME_TITLE);
    SDL_GL_SetSwapInterval(g_cfg_swapInterval ? 1 : 0);
    return true;
}

bool PresentGameFrame(bool frontend, GameMovie* movie) {
    SDL_PumpEvents();
    if (SDL_HasEvent(SDL_QUIT)) return false;
    const auto flags = SDL_GetWindowFlags(window);
    const bool focused = (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
    const bool menu = frontend || movie || QuestRideMenuVisible();
    Controls in = sampleControls(menu, focused);
    const int64_t now = clockNs();
    if (frontend || movie || !focused) simulation.reset();
    const bool minimized = (flags & SDL_WINDOW_MINIMIZED) != 0;
    if (movie) movie->update(focused && !minimized, in.confirm || in.key == GameMenuKey::back);
    if (minimized) {
        if (QuestBenchmarkActive()) QuestBenchmarkAfterFrame(now, false, 0, 0);
        SDL_Delay(20);
        return true;
    }
    if (!focused) QuestSilencePassEffects();
    if (focused && !frontend && !movie) {
        if (QuestInPedGallery() && (in.debug || in.pause)) QuestLeavePedGallery();
        if (!QuestBenchmarkActive() && !QuestInPedGallery()) {
            const bool paused = QuestUpdatePause(in.pause, menu ? in.key : GameMenuKey::none,
                                                 in.menuX, in.menuY, in.interact);
            if (!paused)
                QuestUpdateRideMenu(in.debug || (menu && in.key == GameMenuKey::back), in.confirm, in.menuX, in.menuY);
        }
        if (QuestRideMenuVisible() || menu) simulation.reset();
        else {
            if (in.drive.changeView && DriveSkipCutscene()) in.drive.changeView = false;
            simulation.advance(now, in.drive);
        }
    }
    SDL_GL_GetDrawableSize(window, &width, &height);
    if (width <= 0 || height <= 0) return true;
    // The original camera is calibrated to a 320x240 display. Preserve its
    // vertical field on wide windows, widening visibility and the light grid.
    const float vertical = .5f * driveHudHeight / gCameraDefaultScrZ;
    const float horizontal = vertical * width / height;
    lens = {-horizontal, horizontal, -vertical, vertical, width, height};
    panel.w = std::min(width, height * 4 / 3);
    panel.h = std::min(height, width * 3 / 4);
    panel.x = Driver1::Credits::active() ? width - panel.w : (width - panel.w) / 2;
    panel.y = (height - panel.h) / 2;
    const int fade = simulation.cutsceneFade();
    clearWindow(!frontend && !movie && DriveSceneReady() && fade != 255);
    if (movie) {
        layer = Layer::movie;
        movie->draw(width, height);
    } else if (frontend) {
        layer = Layer::frontend;
        QuestFrontendFrame(in.key);
    } else if (DriveSceneReady()) {
        drawGame(fade);
    }
    layer = Layer::idle;
    if (QuestBenchmarkActive()) {
        QuestGpuProfile::endFrame();
        QuestBenchmarkAfterFrame(now, !menu && focused && DriveSceneReady(), width, height);
    }
    SDL_GL_SwapWindow(window);
    updateRumble();
    return true;
}

bool DrawingGameTarget() { return layer != Layer::idle; }
bool DrawingGameHud() { return layer == Layer::hud || layer == Layer::frontend || layer == Layer::movie; }
bool PresentationOwnsSwap() { return window != nullptr; }
QuestLightView GetPresentationLightView() { return CabinMirror::capturing ? CabinMirror::lens : lens; }

bool SetGameHudScissor(int x, int y, int w, int h) {
    if (!DrawingGameHud()) return false;
    const int logicalW = layer == Layer::frontend ? 640 : driveHudWidth;
    const int logicalH = layer == Layer::frontend ? 512 : driveHudHeight;
    glScissor(panel.x + x * panel.w / logicalW, panel.y + (logicalH-y-h)*panel.h / logicalH,
              w * panel.w / logicalW, h * panel.h / logicalH);
    return true;
}

void SetGameProjection(int perspective, int ortho, int w, int h) {
    if (CabinMirror::capturing) {
        CabinMirror::bindTarget();
        setSceneProjection(perspective, ortho, w, h, CabinMirror::lens);
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (DrawingGameHud()) {
        glViewport(panel.x, panel.y, panel.w, panel.h);
        setPanelProjection(ortho);
    } else {
        glViewport(0, 0, width, height);
        setSceneProjection(perspective, ortho, w, h, lens);
    }
}

void RumbleController(int side, float amplitude, int durationMs) {
    if (side < 0 || side > 1) return;
    auto& motor = motors[side];
    motor.strength = static_cast<Uint16>(std::clamp(amplitude, 0.f, 1.f) * 65535);
    motor.until = motor.strength ? SDL_GetTicks64() + std::max(durationMs, 0) : 0;
    updateRumble(true);
}

void StopPresentation() {
    QuestBenchmarkStop();
    if (window) {
        CabinMirror::release();
        QuestReleaseCityGPU();
        QuestClosePassEffects();
        window = nullptr;
    }
}

const GameControlHints& GetGameControlHints() {
    static constexpr GameControlHints hints{
        "Confirm: retry    Back: main menu",
        "Confirm: select    Back: resume",
        "Interact: previous    View: next    Pause: exit"
    };
    return hints;
}
