#include "game_host.h"
#include "Game/version.h"
#include "drive.h"
#include "driver1/runtime/credits.h"
#include "cabin_mirror.h"
#include "ride_menu.h"
#include "pass.h"
#include "light_gpu.h"
#include "drive_clock.h"
#include "performance.h"
#include "performance_gpu.h"
#include "ped_gallery.h"
#include "projection.h"
#include "city_gpu.h"
#include <SDL.h>
#include <jni.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <openxr/openxr_platform.h>
#include "panel_anchor.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

namespace {
constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr XrPosef identity{{0, 0, 0, 1}, {0, 0, 0}};
constexpr XrViewStateFlags validPose = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
XrInstance instance{};
XrSystemId systemId{};
XrSession session{};
XrGraphicsBindingOpenGLESAndroidKHR graphics{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
EGLSurface renderSurface = EGL_NO_SURFACE;
XrSpace local{}, seat{}, head{};
PanelAnchor menuAnchor;
XrTime localSpaceChange{};
XrActionSet controls{};
XrAction steering{}, throttle{}, brake{}, changeView{}, menuButton{}, pauseButton{}, stickY{}, horn{}, enterExit{}, haptics[2]{};
XrAction wheelspin{}, handbrake{}, fastSteer{};
XrAction footTurn{}, lookBack{}, confirmAction{};
int trackedYaw{};
XrSessionState state{};
bool running{};
bool reportedStereo{};
bool viewButtonReleased{}, menuButtonReleased{};
bool pauseReleased{}, enterExitReleased{}, confirmReleased{}, replayConfirmHeld{}, lookingBack{};
bool wheelspinHeld{}, handbrakeHeld{};
DriveClock driveClock;
struct Target {
    XrSwapchain chain{};
    int width{}, height{};
    GLuint fbo{}, depth{};
    std::vector<XrSwapchainImageOpenGLESKHR> images;
    std::vector<GLuint> framebuffers;

    bool bindImage(uint32_t image) {
        if (framebuffers.empty()) framebuffers.resize(images.size());
        GLuint& cached = framebuffers[image];
        if (!cached) {
            glGenFramebuffers(1,&cached);
            glBindFramebuffer(GL_FRAMEBUFFER,cached);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,images[image].image,0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,depth);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                glDeleteFramebuffers(1,&cached);
                cached = 0;
                return false;
            }
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER,cached);
        }
        fbo = cached;
        return true;
    }
};
Target targets[2];
Target hudTarget;
constexpr int hudScale = 3;
bool showingMovie{};
bool hudDirty = true, drawingFrontend = false, frontStickReady = false;
Target* activeTarget{};
XrFovf activeFov{};

bool checked(XrResult result, const char* operation) {
    if (XR_SUCCEEDED(result)) return true;
    __android_log_print(ANDROID_LOG_ERROR, "REDRIVER2-VR", "%s failed (%d)", operation, result);
    return false;
}
#define XR_OK(call) checked((call), #call)

bool bindGraphics() {
    if (eglGetCurrentContext() == graphics.context && eglGetCurrentSurface(EGL_DRAW) == renderSurface)
        return true;
    if (eglMakeCurrent(graphics.display, renderSurface, renderSurface, graphics.context)) return true;
    __android_log_print(ANDROID_LOG_ERROR, "REDRIVER2-VR", "Cannot bind VR graphics context (EGL %#x)", eglGetError());
    return false;
}

bool prepareGraphics() {
    // Keep PsyCross's textures, shaders and VAOs in their original context.
    // Android can destroy SDL's window surface while the headset is asleep.
    graphics.display = eglGetCurrentDisplay();
    graphics.context = eglGetCurrentContext();
    EGLint id{}, found{};
    if (!eglQueryContext(graphics.display, graphics.context, EGL_CONFIG_ID, &id)) return false;
    const EGLint attributes[] = {EGL_CONFIG_ID, id, EGL_NONE};
    if (!eglChooseConfig(graphics.display, attributes, &graphics.config, 1, &found) || found != 1) return false;
    const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    renderSurface = eglCreatePbufferSurface(graphics.display, graphics.config, size);
    if (renderSurface == EGL_NO_SURFACE || !bindGraphics()) return false;
    // OpenXR owns presentation from here. Keep SDL's pause handler from
    // rebinding this context to a replacement Android window mid-frame.
    return SDL_SetHint(SDL_HINT_VIDEO_EXTERNAL_CONTEXT, "1") == SDL_TRUE;
}

bool createSpace(XrReferenceSpaceType type, XrPosef pose, XrSpace& space) {
    XrReferenceSpaceCreateInfo info{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    info.referenceSpaceType = type;
    info.poseInReferenceSpace = pose;
    return XR_OK(xrCreateReferenceSpace(session, &info, &space));
}

bool createAction(const char* name, XrActionType type, XrAction& action) {
    XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
    snprintf(info.actionName, sizeof(info.actionName), "%s", name);
    snprintf(info.localizedActionName, sizeof(info.localizedActionName), "%s", name);
    info.actionType = type;
    return XR_OK(xrCreateAction(controls, &info, &action));
}

bool createControls() {
    XrActionSetCreateInfo info{XR_TYPE_ACTION_SET_CREATE_INFO};
    snprintf(info.actionSetName, sizeof(info.actionSetName), "drive");
    snprintf(info.localizedActionSetName, sizeof(info.localizedActionSetName), "Driving");
    if (!XR_OK(xrCreateActionSet(instance, &info, &controls)) ||
        !createAction("steer", XR_ACTION_TYPE_FLOAT_INPUT, steering) ||
        !createAction("fast_steer", XR_ACTION_TYPE_BOOLEAN_INPUT, fastSteer) ||
        !createAction("accelerate", XR_ACTION_TYPE_FLOAT_INPUT, throttle) ||
        !createAction("brake", XR_ACTION_TYPE_FLOAT_INPUT, brake) ||
        !createAction("change_view", XR_ACTION_TYPE_BOOLEAN_INPUT, changeView) ||
        !createAction("wheelspin", XR_ACTION_TYPE_FLOAT_INPUT, wheelspin) ||
        !createAction("handbrake", XR_ACTION_TYPE_FLOAT_INPUT, handbrake) ||
        !createAction("confirm", XR_ACTION_TYPE_BOOLEAN_INPUT, confirmAction) ||
        !createAction("look_back", XR_ACTION_TYPE_FLOAT_INPUT, lookBack) ||
        !createAction("horn", XR_ACTION_TYPE_BOOLEAN_INPUT, horn) ||
        !createAction("pause_game", XR_ACTION_TYPE_BOOLEAN_INPUT, pauseButton) ||
        !createAction("ride_menu", XR_ACTION_TYPE_BOOLEAN_INPUT, menuButton) ||
        !createAction("enter_exit_car", XR_ACTION_TYPE_BOOLEAN_INPUT, enterExit) ||
        !createAction("menu_vertical", XR_ACTION_TYPE_FLOAT_INPUT, stickY) ||
        !createAction("foot_turn", XR_ACTION_TYPE_FLOAT_INPUT, footTurn) ||
        !createAction("rumble_left", XR_ACTION_TYPE_VIBRATION_OUTPUT, haptics[0]) ||
        !createAction("rumble_right", XR_ACTION_TYPE_VIBRATION_OUTPUT, haptics[1])) return false;

    const struct { XrAction action; const char* path; } touch[] = {
        {steering, "/user/hand/left/input/thumbstick/x"},
        {fastSteer, "/user/hand/left/input/thumbstick/click"},
        {stickY, "/user/hand/left/input/thumbstick/y"},
        {footTurn, "/user/hand/right/input/thumbstick/x"},
        {lookBack, "/user/hand/right/input/thumbstick/y"},
        {menuButton, "/user/hand/right/input/thumbstick/click"},
        {throttle, "/user/hand/right/input/trigger/value"},
        {brake, "/user/hand/left/input/trigger/value"},
        {wheelspin, "/user/hand/left/input/squeeze/value"},
        {handbrake, "/user/hand/right/input/squeeze/value"},
        {confirmAction, "/user/hand/right/input/a/click"},
        {changeView, "/user/hand/right/input/b/click"},
        {enterExit, "/user/hand/left/input/x/click"},
        {horn, "/user/hand/left/input/y/click"},
        {pauseButton, "/user/hand/left/input/menu/click"},
        {haptics[0], "/user/hand/left/output/haptic"},
        {haptics[1], "/user/hand/right/output/haptic"},
    };
    XrActionSuggestedBinding bindings[std::size(touch)]{};
    for (size_t i = 0; i < std::size(touch); ++i) {
        bindings[i].action = touch[i].action;
        if (!XR_OK(xrStringToPath(instance, touch[i].path, &bindings[i].binding))) return false;
    }
    XrInteractionProfileSuggestedBinding profile{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    if (!XR_OK(xrStringToPath(instance, "/interaction_profiles/oculus/touch_controller", &profile.interactionProfile))) return false;
    profile.countSuggestedBindings = std::size(bindings);
    profile.suggestedBindings = bindings;
    if (!XR_OK(xrSuggestInteractionProfileBindings(instance, &profile))) return false;
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &controls;
    return XR_OK(xrAttachSessionActionSets(session, &attach));
}

constexpr const char* foveationExtensions[] = {
    XR_FB_FOVEATION_EXTENSION_NAME, XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME,
    XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME
};
bool foveationAvailable() {
    if (!SDL_GL_ExtensionSupported("GL_QCOM_texture_foveated")) return false;
    uint32_t count{};
    if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr,0,&count,nullptr))) return false;
    std::vector<XrExtensionProperties> props(count,{XR_TYPE_EXTENSION_PROPERTIES});
    if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr,count,&count,props.data()))) return false;
    for (const char* name : foveationExtensions)
        if (std::none_of(props.begin(),props.end(),[&](const auto& p) { return std::strcmp(name,p.extensionName)==0; }))
            return false;
    return true;
}
bool enableFoveation;
bool createEyeChains(XrSwapchainCreateInfo ci, bool foveate) {
    XrSwapchainCreateInfoFoveationFB attachment{XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB};
    attachment.flags = XR_SWAPCHAIN_CREATE_FOVEATION_SCALED_BIN_BIT_FB;
    PFN_xrCreateFoveationProfileFB create{};
    PFN_xrDestroyFoveationProfileFB destroy{};
    PFN_xrUpdateSwapchainFB update{};
    XrFoveationProfileFB profile{};
    if (foveate) {
        XrFoveationLevelProfileCreateInfoFB level{XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB};
        level.level = XR_FOVEATION_LEVEL_LOW_FB;
        level.dynamic = XR_FOVEATION_DYNAMIC_DISABLED_FB;
        XrFoveationProfileCreateInfoFB info{XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB,&level};
        if (XR_FAILED(xrGetInstanceProcAddr(instance,"xrCreateFoveationProfileFB",reinterpret_cast<PFN_xrVoidFunction*>(&create))) ||
            XR_FAILED(xrGetInstanceProcAddr(instance,"xrDestroyFoveationProfileFB",reinterpret_cast<PFN_xrVoidFunction*>(&destroy))) ||
            XR_FAILED(xrGetInstanceProcAddr(instance,"xrUpdateSwapchainFB",reinterpret_cast<PFN_xrVoidFunction*>(&update))) ||
            !XR_OK(create(session,&info,&profile))) return false;
        ci.next = &attachment;
    }
    XrSwapchainStateFoveationFB foveation{XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB};
    foveation.profile = profile;
    bool complete = true;
    for (auto& target : targets) {
        ci.width = target.width;
        ci.height = target.height;
        if (!XR_OK(xrCreateSwapchain(session,&ci,&target.chain)) ||
            (profile && !XR_OK(update(target.chain,reinterpret_cast<XrSwapchainStateBaseHeaderFB*>(&foveation))))) {
            complete = false;
            break;
        }
    }
    if (profile) destroy(profile);
    if (!complete) {
        for (auto& target : targets) {
            if (target.chain) xrDestroySwapchain(target.chain);
            target.chain = XR_NULL_HANDLE;
        }
    }
    return complete;
}

bool createTargets() {
    XrViewConfigurationView config[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t count{};
    if (!XR_OK(xrEnumerateViewConfigurationViews(instance, systemId, stereo, 2, &count, config)) || count != 2) return false;
    if (!XR_OK(xrEnumerateSwapchainFormats(session, 0, &count, nullptr))) return false;
    std::vector<int64_t> formats(count);
    if (!XR_OK(xrEnumerateSwapchainFormats(session, count, &count, formats.data()))) return false;
    auto format = std::find(formats.begin(), formats.end(), GL_SRGB8_ALPHA8);
    if (format == formats.end()) format = std::find(formats.begin(), formats.end(), GL_RGBA8);
    if (format == formats.end()) return false;

    for (int i = 0; i < 2; ++i) {
        targets[i].width = config[i].recommendedImageRectWidth;
        targets[i].height = config[i].recommendedImageRectHeight;
    }
    hudTarget.width = driveHudWidth * hudScale;
    hudTarget.height = driveHudHeight * hudScale;
    XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    ci.format = *format;
    ci.faceCount = ci.arraySize = ci.mipCount = ci.sampleCount = 1;
    const bool foveated = enableFoveation && createEyeChains(ci,true);
    if (!foveated && !createEyeChains(ci,false)) return false;
    __android_log_print(ANDROID_LOG_INFO,"REDRIVER2-VR","Eye foveation: %s",foveated ? "low" : "off");
    ci.width = hudTarget.width;
    ci.height = hudTarget.height;
    if (!XR_OK(xrCreateSwapchain(session,&ci,&hudTarget.chain))) return false;
    for (Target* targetPtr : {&targets[0], &targets[1], &hudTarget}) {
        auto& target = *targetPtr;
        if (!XR_OK(xrEnumerateSwapchainImages(target.chain,0,&count,nullptr))) return false;
        target.images.assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        if (!XR_OK(xrEnumerateSwapchainImages(target.chain, count, &count,
                    reinterpret_cast<XrSwapchainImageBaseHeader*>(target.images.data())))) return false;
        glGenRenderbuffers(1, &target.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, target.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, target.width, target.height);
    }
    // PsyCross outputs display-encoded palette colors. Keep their bytes intact
    // in the sRGB eye textures that OpenXR samples for presentation.
    if (*format == GL_SRGB8_ALPHA8 && SDL_GL_ExtensionSupported("GL_EXT_sRGB_write_control"))
        glDisable(GL_FRAMEBUFFER_SRGB_EXT);
    return true;
}

bool events() {
    XrEventDataBuffer buffer{XR_TYPE_EVENT_DATA_BUFFER};
    XrResult result;
    while ((result = xrPollEvent(instance, &buffer)) == XR_SUCCESS) {
        if (buffer.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) return false;
        if (buffer.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            const auto& change = reinterpret_cast<const XrEventDataReferenceSpaceChangePending&>(buffer);
            if (change.referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
                localSpaceChange = change.changeTime;
        }
        if (buffer.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            QuestSilencePassEffects();
            state = reinterpret_cast<const XrEventDataSessionStateChanged*>(&buffer)->state;
            if (state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo info{XR_TYPE_SESSION_BEGIN_INFO};
                info.primaryViewConfigurationType = stereo;
                if (!XR_OK(xrBeginSession(session, &info))) return false;
                running = true;
                reportedStereo = false;
                hudDirty = true;
                menuAnchor = {};
            } else if (state == XR_SESSION_STATE_STOPPING) {
                if (!XR_OK(xrEndSession(session))) return false;
                running = false;
                viewButtonReleased = menuButtonReleased = pauseReleased = enterExitReleased = confirmReleased = false;
                replayConfirmHeld = wheelspinHeld = handbrakeHeld = lookingBack = false;
                driveClock.reset();
            } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) return false;
        }
        buffer = {XR_TYPE_EVENT_DATA_BUFFER};
    }
    return XR_OK(result);
}

float value(XrAction action) {
    XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
    info.action = action;
    XrActionStateFloat result{XR_TYPE_ACTION_STATE_FLOAT};
    return XR_OK(xrGetActionStateFloat(session, &info, &result)) && result.isActive ? result.currentState : 0;
}

bool gripHeld(XrAction action, bool wasHeld) {
    return value(action) > (wasHeld ? .40f : .65f);
}

// Latch edges at headset cadence, including taps between simulation ticks.
bool held(XrAction action) {
    XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
    info.action = action;
    XrActionStateBoolean button{XR_TYPE_ACTION_STATE_BOOLEAN};
    return XR_OK(xrGetActionStateBoolean(session, &info, &button)) && button.isActive && button.currentState;
}

bool pressed(XrAction action, bool& released, bool* down = nullptr) {
    XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
    info.action = action;
    XrActionStateBoolean button{XR_TYPE_ACTION_STATE_BOOLEAN};
    const bool active = XR_OK(xrGetActionStateBoolean(session, &info, &button)) && button.isActive;
    if (down) *down = active && button.currentState;
    const bool edge = active && button.currentState && released;
    released = active && !button.currentState;
    return edge;
}

void simulate(XrTime time, GameMenuKey* frontKey) {
    if (state != XR_SESSION_STATE_FOCUSED) {
        driveClock.reset();
        replayConfirmHeld = wheelspinHeld = handbrakeHeld = lookingBack = false;
        viewButtonReleased = menuButtonReleased = pauseReleased = enterExitReleased = confirmReleased = false;
        return;
    }
    XrActiveActionSet active{controls, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    if (xrSyncActions(session, &sync) != XR_SUCCESS) return;
    const float steer = value(steering);
    const bool wasOpen = !frontKey && QuestRideMenuVisible();
    const bool toggle = pressed(menuButton, menuButtonReleased);
    bool confirmDown;
    const bool confirm = pressed(confirmAction, confirmReleased, &confirmDown);
    const bool bPressed = pressed(changeView, viewButtonReleased);
    const bool menuBack = (frontKey || wasOpen) && bPressed;
    if (!confirmDown || frontKey || wasOpen) replayConfirmHeld = false;
    const bool interact = pressed(enterExit, enterExitReleased);
    const float y = value(stickY);
    const bool pause = pressed(pauseButton, pauseReleased);
    GameMenuKey key = GameMenuKey::none;
    {
        const float ax = std::fabs(steer), ay = std::fabs(y);
        if (ax < .35f && ay < .35f) frontStickReady = true;
        if (menuBack || (toggle && wasOpen)) key = GameMenuKey::back;
        else if (confirm) key = GameMenuKey::confirm;
        else if (frontStickReady && std::max(ax, ay) >= .65f) {
            frontStickReady = false;
            if (ay > ax) key = y > 0 ? GameMenuKey::up : GameMenuKey::down;
            else key = steer > 0 ? GameMenuKey::right : GameMenuKey::left;
        }
    }
    if (frontKey) {
        wheelspinHeld = handbrakeHeld = lookingBack = false;
        *frontKey = key;
        return;
    }
    if (QuestInPedGallery() && (bPressed || pause || toggle)) {
        QuestLeavePedGallery();
        hudDirty = true;
    }
    if (!QuestBenchmarkActive() && !QuestInPedGallery() && (QuestUpdatePause(pause, key, steer, y, interact) || QuestUpdateRideMenu(toggle || menuBack, confirm, steer, y)))
        hudDirty = true;
    if (wasOpen || QuestRideMenuVisible()) {
        wheelspinHeld = handbrakeHeld = lookingBack = false;
        driveClock.reset();
        return;
    }
    DriveInput input;
    input.steer = steer;
    input.fastSteer = held(fastSteer);
    input.forward = y;
    input.turn = value(footTurn);
    input.headYaw = seat ? trackedYaw : 0;
    input.gas = value(throttle);
    input.brake = value(brake);
    input.horn = held(horn);
    if (confirm) replayConfirmHeld = !DriveSkipCutscene();
    input.replayConfirm = replayConfirmHeld;
    lookingBack = value(lookBack) < (lookingBack ? -.45f : -.7f);
    input.lookBack = lookingBack;
    wheelspinHeld = gripHeld(wheelspin, wheelspinHeld);
    handbrakeHeld = gripHeld(handbrake, handbrakeHeld);
    input.wheelspin = wheelspinHeld;
    input.handbrake = handbrakeHeld;
    input.enterExit = interact;
    input.changeView = QuestInPedGallery() ? confirm : bPressed;
    if (driveClock.advance(time, input)) hudDirty = true;
}

// Capture yaw and position at entry. Pitch and roll always remain tracked.
bool locateSeat(XrTime time) {
    if (seat) return true;
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    if (!XR_OK(xrLocateSpace(head, local, time, &location)) ||
        (location.locationFlags & (XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) !=
        (XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) return false;
    const auto& q = location.pose.orientation;
    float yaw = atan2f(2 * (q.w*q.y + q.x*q.z), 1 - 2 * (q.y*q.y + q.x*q.x));
    location.pose.orientation = {0, sinf(yaw / 2), 0, cosf(yaw / 2)};
    trackedYaw = 0;
    return createSpace(XR_REFERENCE_SPACE_TYPE_LOCAL, location.pose, seat);
}

DriveView convertEye(const XrView& view) {
    const auto [x,y,z,w] = view.pose.orientation;
    const auto& p = view.pose.position;
    // B R B, where B = diag(1,-1,-1) changes OpenXR axes to the GTE axes.
    return {{{1-2*(y*y+z*z), -2*(x*y-z*w), -2*(x*z+y*w)},
             {-2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)},
             {-2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)}},
            {p.x,-p.y,-p.z}, std::max(-view.fov.angleLeft, view.fov.angleRight)};
}

void finishTargetDraw(const Target& target) {
    // OpenXR consumes only colour. Depth and stencil are local to this draw
    // and cleared on the next acquisition, so they can stay in tile memory.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target.fbo);
    const GLenum transient[] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
    glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 2, transient);
}

template<typename Draw>
bool renderTarget(Target& target, Draw draw, bool blackout = false) {
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    uint32_t image{};
    if (!XR_OK(xrAcquireSwapchainImage(target.chain, &acquire, &image)) ||
        !XR_OK(xrWaitSwapchainImage(target.chain, &wait))) return false;
    const bool complete = target.bindImage(image);
    if (complete) {
        activeTarget = &target;
        glViewport(0, 0, target.width, target.height);
        const bool scissor = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDepthMask(GL_TRUE);
        glStencilMask(0xff);
        if (&target == &hudTarget) glClearColor(0, 0, 0, QuestMapPanelOpaque() ? 1.f : 0.f);
        else if (blackout) glClearColor(0, 0, 0, 1);
        else {
            float sky[3];
            DriveClearColor(sky);
            glClearColor(sky[0], sky[1], sky[2], 1);
        }
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        draw();
        finishTargetDraw(target);
        activeTarget = nullptr;
    }
    glFlush();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    return XR_OK(xrReleaseSwapchainImage(target.chain, &release)) && complete;
}

bool drawEye(int index, const XrView& view, XrCompositionLayerProjectionView& layer, bool blackout) {
    Target& target = targets[index];
    activeFov = view.fov;
    DriveView camera = convertEye(view);
    if (QuestBenchmarkActive()) {
        QuestBenchmarkPose(camera, index == 0 ? -.032f : .032f);
        QuestGpuProfile::setEye(index);
    }
    if (!renderTarget(target, [&]{
        QuestGpuProfile::Scope measure(QuestGpuProfile::Pass::Eye);
        if (!blackout) DrawDriveView(camera);
    }, blackout)) return false;
    layer.pose = view.pose;
    layer.fov = view.fov;
    layer.subImage.swapchain = target.chain;
    layer.subImage.imageRect.extent = {target.width, target.height};
    return true;
}
} // namespace

const GameControlHints& GetGameControlHints() {
    static constexpr GameControlHints hints{
        "A  Retry      B  Main menu", "A  Select     B  Resume", "X  Previous     A  Next     B  Exit"
    };
    return hints;
}

bool StartPresentation() {
    if (!prepareGraphics()) return false;
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    JavaVM* vm{};
    env->GetJavaVM(&vm);
    PFN_xrInitializeLoaderKHR initialize{};
    if (!activity || !vm) return false;
    if (!XR_OK(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                                     reinterpret_cast<PFN_xrVoidFunction*>(&initialize)))) {
        env->DeleteLocalRef(activity);
        return false;
    }
    XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loader.applicationVM = vm;
    loader.applicationContext = activity;
    XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = vm;
    android.applicationActivity = activity;
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO, &android};
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1,0,0);
    snprintf(ci.applicationInfo.applicationName, XR_MAX_APPLICATION_NAME_SIZE, "%s", GAME_TITLE);
    bool initialized = XR_OK(initialize(reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&loader)));
    if (initialized) {
        std::vector<const char*> extensions{XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME};
        enableFoveation = QuestBenchmarkSelectedEffect() == QuestBenchmarkEffect::LowFoveation && foveationAvailable();
        if (enableFoveation) extensions.insert(extensions.end(),std::begin(foveationExtensions),std::end(foveationExtensions));
        ci.enabledExtensionCount = extensions.size();
        ci.enabledExtensionNames = extensions.data();
        initialized = XR_OK(xrCreateInstance(&ci,&instance));
    }
    env->DeleteLocalRef(activity);
    if (!initialized) return false;
    XrSystemGetInfo system{XR_TYPE_SYSTEM_GET_INFO};
    system.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    PFN_xrGetOpenGLESGraphicsRequirementsKHR requirements{};
    XrGraphicsRequirementsOpenGLESKHR caps{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    if (!XR_OK(xrGetSystem(instance, &system, &systemId)) ||
        !XR_OK(xrGetInstanceProcAddr(instance, "xrGetOpenGLESGraphicsRequirementsKHR",
                                     reinterpret_cast<PFN_xrVoidFunction*>(&requirements))) ||
        !XR_OK(requirements(instance, systemId, &caps))) return false;
    XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO, &graphics};
    sessionInfo.systemId = systemId;
    return XR_OK(xrCreateSession(instance, &sessionInfo, &session)) &&
           createSpace(XR_REFERENCE_SPACE_TYPE_LOCAL, identity, local) &&
           createSpace(XR_REFERENCE_SPACE_TYPE_VIEW, identity, head) && createControls() && createTargets();
}

bool PresentGameFrame(bool frontend, GameMovie* movie) {
    SDL_PumpEvents();
    // SDL waits for these notifications to be consumed before completing a
    // pause. An idle XR session may spend many frames without a PsyCross draw.
    SDL_FlushEvents(SDL_APP_WILLENTERBACKGROUND, SDL_APP_DIDENTERFOREGROUND);
    if (SDL_HasEvent(SDL_QUIT) || !events()) return false;
    if (!running) {
        if (QuestBenchmarkActive()) QuestBenchmarkAfterFrame(0, false, 0, 0);
        if (movie) movie->update(false, false);
        SDL_Delay(10);
        return true;
    }
    if (!bindGraphics()) return false;
    XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frame{XR_TYPE_FRAME_STATE};
    XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
    if (!XR_OK(xrWaitFrame(session, &wait, &frame)) || !XR_OK(xrBeginFrame(session, &begin))) return false;
    if (localSpaceChange && frame.predictedDisplayTime >= localSpaceChange) {
        if (seat) { xrDestroySpace(seat); seat = XR_NULL_HANDLE; }
        menuAnchor = {};
        localSpaceChange = 0;
    }
    if (frontend != drawingFrontend || showingMovie != (movie != nullptr)) {
        showingMovie = movie != nullptr;
        drawingFrontend = frontend;
        hudDirty = true;
        frontStickReady = false;
        driveClock.reset();
        reportedStereo = false;
        if (seat) { xrDestroySpace(seat); seat = XR_NULL_HANDLE; }
    }
    GameMenuKey frontKey = GameMenuKey::none;
    simulate(frame.predictedDisplayTime, (frontend || movie) ? &frontKey : nullptr);
    if (movie) movie->update(state == XR_SESSION_STATE_FOCUSED, frontKey == GameMenuKey::confirm);
    const bool panelVisible = frontend || movie || QuestRideMenuVisible();
    if (!panelVisible) {
        menuAnchor = {};
    } else if (frame.shouldRender) {
        XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
        constexpr auto valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if (XR_OK(xrLocateSpace(head, local, frame.predictedDisplayTime, &location)) &&
            (location.locationFlags & valid) == valid)
            menuAnchor.follow(location.pose, frame.predictedDisplayTime);
    }
    XrCompositionLayerProjectionView layers[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerQuad hud{XR_TYPE_COMPOSITION_LAYER_QUAD};
    const XrCompositionLayerBaseHeader* headers[] = {
        reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection),
        reinterpret_cast<const XrCompositionLayerBaseHeader*>(&hud)
    };
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = frame.predictedDisplayTime;
    end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    bool ok = true;
    if (frame.shouldRender && (frontend || movie)) {
        ok = renderTarget(hudTarget, [&]{
            if (movie) movie->draw(hudTarget.width, hudTarget.height);
            else QuestFrontendFrame(frontKey);
        });
        hud.space = local;
        hud.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        hud.pose = menuAnchor.pose(1.4f);
        hud.size = {1.68f, 1.26f};
        hud.subImage.swapchain = hudTarget.chain;
        hud.subImage.imageRect.extent = {hudTarget.width, hudTarget.height};
        end.layerCount = ok && menuAnchor.lastUpdate ? 1 : 0;
        end.layers = headers + 1;
    } else if (frame.shouldRender && DriveSceneReady() && locateSeat(end.displayTime)) {
        XrViewLocateInfo info{XR_TYPE_VIEW_LOCATE_INFO};
        info.viewConfigurationType = stereo;
        info.space = seat;
        info.displayTime = end.displayTime;
        XrView views[2]{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        XrViewState tracking{XR_TYPE_VIEW_STATE};
        uint32_t count{};
        ok = XR_OK(xrLocateViews(session, &info, &tracking, 2, &count, views));
        if (ok && count == 2 && (tracking.viewStateFlags & validPose) == validPose) {
            DriveView listener = convertEye(views[0]);
            const DriveView right = convertEye(views[1]);
            const float x = listener.rotation[0][2] + right.rotation[0][2];
            const float z = listener.rotation[2][2] + right.rotation[2][2];
            // Keep the last horizontal heading when looking straight up or down.
            if (x*x + z*z > .04f)
                trackedYaw = std::lround(std::atan2(x, z) * (4096.0 / 6.28318530718));
            for (int i=0; i<3; ++i) listener.offset[i] = (listener.offset[i]+right.offset[i])*.5f;
            if (QuestBenchmarkActive()) {
                QuestBenchmarkPose(listener, 0.f);
                QuestBenchmarkBeginFrame();
            }
            QuestGpuProfile::Scope measureFrame(QuestGpuProfile::Pass::Frame);
            const int fade = driveClock.cutsceneFade();
            const bool blackout = fade == 255;
            if (!blackout) BeginDriveFrame(driveClock.fraction(), listener, fade);
            ok = drawEye(0, views[0], layers[0], blackout) && drawEye(1, views[1], layers[1], blackout);
            if (QuestBenchmarkActive()) QuestGpuProfile::setEye(-1);
            if (!blackout) EndDriveFrame();
            if (ok) {
                projection.space = seat;
                projection.viewCount = 2;
                projection.views = layers;
                end.layerCount = 1;
                end.layers = headers;
                if (QuestSampleFps()) hudDirty = true;
                if (QuestRideMenuVisible() || (!blackout && DriveHudVisible())) {
                    if (hudDirty) {
                        QuestGpuProfile::Scope measure(QuestGpuProfile::Pass::Hud);
                        ok = renderTarget(hudTarget, DriveDrawHud);
                        hudDirty = !ok;
                    }
                    if (ok) {
                        hud.space = panelVisible ? local : seat;
                        hud.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                        hud.layerFlags = QuestMapPanelOpaque() ? 0 : XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                        hud.pose = panelVisible ? menuAnchor.pose(1.25f) : XrPosef{identity.orientation, {0, 0, -1.25f}};
                        // Place the game's HUD corners within the forward view of both eyes.
                        constexpr float width = 1.44f;
                        if (Driver1::Credits::active()) hud.pose.position.x += width / 4;
                        hud.size = {width, width * driveHudHeight / driveHudWidth};
                        hud.subImage.swapchain = hudTarget.chain;
                        hud.subImage.imageRect.extent = {hudTarget.width, hudTarget.height};
                        if (!panelVisible || menuAnchor.lastUpdate) end.layerCount = 2;
                    }
                }
            }
        }
    }
    if (QuestBenchmarkActive()) QuestGpuProfile::endFrame();
    const bool submitted = XR_OK(xrEndFrame(session, &end)) && ok;
    if (QuestBenchmarkActive()) {
        const bool valid = submitted && state == XR_SESSION_STATE_FOCUSED && end.layers == headers &&
                           end.layerCount && projection.viewCount == 2 && !panelVisible;
        QuestBenchmarkAfterFrame(end.displayTime, valid, targets[0].width, targets[0].height);
    }
    if (!submitted) return false;
    if (end.layerCount && !reportedStereo) {
        if (movie) {
            __android_log_print(ANDROID_LOG_INFO, "REDRIVER2-VR", "Movie layer submitted");
        } else if (frontend) {
            __android_log_print(ANDROID_LOG_INFO, "REDRIVER2-VR", "Frontend frame submitted");
        } else {
            __android_log_print(ANDROID_LOG_INFO, "REDRIVER2-VR", "First stereo frame submitted (%d x %d per eye, %u layers)",
                                targets[0].width, targets[0].height, end.layerCount);
        }
        reportedStereo = true;
    }
    if (QuestRideRequested()) reportedStereo = false;
    return true;
}

QuestLightView GetPresentationLightView() {
    if (CabinMirror::capturing) return CabinMirror::lens;
    return {tanf(activeFov.angleLeft), tanf(activeFov.angleRight),
            tanf(activeFov.angleDown), tanf(activeFov.angleUp), activeTarget->width, activeTarget->height};
}

bool DrawingGameTarget() { return activeTarget != nullptr; }
bool DrawingGameHud() { return activeTarget == &hudTarget; }
bool PresentationOwnsSwap() { return renderSurface != EGL_NO_SURFACE; }

bool SetGameHudScissor(int x, int y, int width, int height) {
    if (activeTarget != &hudTarget) return false;
    const int w = drawingFrontend ? 640 : driveHudWidth;
    const int h = drawingFrontend ? 512 : driveHudHeight;
    glScissor(x * hudTarget.width / w, (h - y - height) * hudTarget.height / h,
              width * hudTarget.width / w, height * hudTarget.height / h);
    return true;
}

void SetGameProjection(int perspective, int ortho, int width, int height) {
    if (CabinMirror::capturing) {
        CabinMirror::bindTarget();
        setSceneProjection(perspective, ortho, width, height, CabinMirror::lens);
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, activeTarget->fbo);
    glViewport(0, 0, activeTarget->width, activeTarget->height);
    if (activeTarget == &hudTarget) setPanelProjection(ortho);
    else setSceneProjection(perspective, ortho, width, height, GetPresentationLightView());
}

void RumbleController(int side, float amplitude, int durationMs) {
    if (state != XR_SESSION_STATE_FOCUSED) return;
    XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
    info.action = haptics[side];
    if (amplitude == 0.f) {
        xrStopHapticFeedback(session, &info);
        return;
    }
    XrHapticVibration pulse{XR_TYPE_HAPTIC_VIBRATION};
    pulse.amplitude = amplitude;
    pulse.duration = XrDuration(durationMs) * 1000000;
    pulse.frequency = XR_FREQUENCY_UNSPECIFIED;
    xrApplyHapticFeedback(session, &info, reinterpret_cast<const XrHapticBaseHeader*>(&pulse));
}

void StopPresentation() {
    QuestBenchmarkStop();
    CabinMirror::release();
    QuestReleaseCityGPU();
    QuestClosePassEffects();
    for (Target* targetPtr : {&targets[0], &targets[1], &hudTarget}) {
        auto& target = *targetPtr;
        glDeleteFramebuffers(GLsizei(target.framebuffers.size()),target.framebuffers.data());
        glDeleteRenderbuffers(1, &target.depth);
        if (target.chain) xrDestroySwapchain(target.chain);
        target = {};
    }
    if (seat) xrDestroySpace(seat);
    if (head) xrDestroySpace(head);
    if (local) xrDestroySpace(local);
    if (session) xrDestroySession(session);
    if (controls) xrDestroyActionSet(controls);
    if (instance) xrDestroyInstance(instance);
    if (renderSurface != EGL_NO_SURFACE) {
        // EGL defers destruction while current, until SDL releases its context.
        eglDestroySurface(graphics.display, renderSurface);
        renderSurface = EGL_NO_SURFACE;
        SDL_ResetHint(SDL_HINT_VIDEO_EXTERNAL_CONTEXT);
    }
}
