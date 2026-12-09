#include "driver1/cities.h"
#include "performance.h"
#include "settings.h"
#include "performance_gpu.h"
#include "driver2.h"
#include "facades.h"
#include "scenery.h"
#include <PsyX/PsyX_public.h>
#include "C/cars.h"
#include "C/main.h"
#include "C/glaunch.h"
#include "C/mission.h"
#include "C/players.h"
#include "C/state.h"
#include "C/system.h"
#include "port_log.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {
constexpr struct Route {
    const char* name;
    int city, time, x, z, heading;
    DriveCamera camera = DriveCamera::bumper;
    int duskTicks = 0;
} routes[] = {
    {"chicago-day", 0, TIME_DAY, -188672, -160480, 0},
    {"havana-dusk", 1, TIME_DUSK, -230112, -31488, 1024},
    {"havana-dusk-seat", 1, TIME_DUSK, -230112, -31488, 1024, DriveCamera::seat},
    {"havana-dusk-chase", 1, TIME_DUSK, -230112, -31488, 1024, DriveCamera::chase},
    {"havana-late-dusk-chase", 1, TIME_DUSK, -230112, -31488, 1024, DriveCamera::chase, 4400},
    {"havana-night-chase", 1, TIME_NIGHT, -230112, -31488, 1024, DriveCamera::chase},
    {"havana-dawn-chase", 1, TIME_DAWN, -230112, -31488, 1024, DriveCamera::chase},
    {"miami-day", CITY_MIAMI, TIME_DAY, Driver1::cities[0].x, Driver1::cities[0].z, Driver1::cities[0].heading},
    {"miami-day-seat", CITY_MIAMI, TIME_DAY, Driver1::cities[0].x, Driver1::cities[0].z, Driver1::cities[0].heading, DriveCamera::seat},
    {"frisco-day", CITY_FRISCO, TIME_DAY, Driver1::cities[1].x, Driver1::cities[1].z, Driver1::cities[1].heading},
    // Eastbound approach to the Lucky to the Doc's start, long enough for the full night sample.
    {"la-night", CITY_LA, TIME_NIGHT, -86163, -130012, 1024},
    {"newyork-day", CITY_NEWYORK, TIME_DAY, Driver1::cities[3].x, Driver1::cities[3].z, Driver1::cities[3].heading},
    {"newcastle-day", CITY_NEWCASTLE, TIME_DAY, Driver1::cities[4].x, Driver1::cities[4].z, Driver1::cities[4].heading},
};
constexpr const char* effects[] = {
    "full", "no-grade", "no-haze", "no-grade-haze",
    "no-local-lights", "no-sun-shadows", "no-water-detail", "no-ocean-waves", "blended-water", "low-foveation", "no-disc-cache"
};
const Route* route;
QuestBenchmarkEffect effect = QuestBenchmarkEffect::Full;
bool runtimeOnly;
constexpr int64_t warmupNs = 5500000000LL, sampleNs = 14500000000LL;
int64_t warmupStart, sampleStart, lastFrame;
unsigned frames;
int previousX, previousZ, midpointX, midpointZ;
bool passedMidpoint;
double travelled;
bool done;
struct MissedFrame {
    unsigned frame;
    int x, z;
    int64_t intervalNs;
};
std::vector<MissedFrame> missedFrames;

void logMissedFrames() {
    // One logcat message per interval can overflow Android's logging socket
    // at the end of a slow drive, losing both intervals and the final summary.
    std::string batch;
    for (const auto& miss : missedFrames) {
        if (!batch.empty()) batch += ',';
        batch += std::to_string(miss.frame) + ":" + std::to_string(miss.x) + ":" +
                 std::to_string(miss.z) + ":" + std::to_string(miss.intervalNs);
        if (batch.size() >= 768) {
            PortLog(PortLogLevel::info, "QuestPerf", "GAPS %s", batch.c_str());
            batch.clear();
        }
    }
    if (!batch.empty()) PortLog(PortLogLevel::info, "QuestPerf", "GAPS %s", batch.c_str());
}

void abortRun(const char* reason) {
    done = true;
    QuestGpuProfile::finish();
    PortLog(PortLogLevel::error, "QuestPerf", "ABORT reason=%s", reason);
}

const CAR_DATA* playerCar() {
    const int i = MainPlayer.playerCarId;
    if (MainPlayer.pPed || i < 0 || i >= MAX_CARS || car_data[i].controlType != CONTROL_TYPE_PLAYER)
        return nullptr;
    return &car_data[i];
}
}

DriveCamera QuestBenchmarkCamera() { return route->camera; }
bool QuestBenchmarkActive() { return route != nullptr; }
QuestBenchmarkEffect QuestBenchmarkSelectedEffect() { return effect; }

bool QuestBenchmarkConfigure(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-quest-benchmark") != 0) continue;
        if (i + 2 >= argc) {
            PortLog(PortLogLevel::error, "QuestPerf", "ABORT reason=missing_arguments");
            return false;
        }
        for (const auto& candidate : routes)
            if (std::strcmp(argv[i+1], candidate.name) == 0) route = &candidate;
        if (route && std::strcmp(argv[i+2], "full-runtime") == 0) {
            runtimeOnly = true;
            effect = QuestBenchmarkEffect::Full;
            return true;
        }
        for (int j = 0; route && j < int(sizeof(effects)/sizeof(*effects)); ++j) {
            if (std::strcmp(argv[i+2], effects[j]) != 0) continue;
            effect = static_cast<QuestBenchmarkEffect>(j);
            return true;
        }
        PortLog(PortLogLevel::error, "QuestPerf", "ABORT reason=unknown_route_or_effect");
        return false;
    }
    return true;
}

void QuestBenchmarkStop() {
    if (route && !done) abortRun("session_ended");
}

void QuestBenchmarkStartRide() {
    if (IsDriver1City(route->city) && !FileExists(CityLevelFile(route->city))) {
        abortRun("missing_driver1_level");
        return;
    }
    GameType = GAME_TAKEADRIVE;
    GameLevel = route->city;
    gWantNight = route->time == TIME_DUSK || route->time == TIME_NIGHT;
    gSubGameNumber = 0;
    wantedCar[0] = wantedCar[1] = -1;
    wantedTimeOfDay = route->time;
    wantedWeather = WEATHER_NONE;
    gLoadedReplay = NoPlayerControl = 0;
    SetState(STATE_GAMESTART);
}

void QuestBenchmarkSpawn(int& x, int& z, int& heading) {
    if (route->duskTicks) DawnCount = route->duskTicks;
    x = route->x;
    z = route->z;
    heading = route->heading;
}

DriveInput QuestBenchmarkInput() {
    DriveInput input{};
    const auto* car = playerCar();
    if (!car || done) return input;
    const int x = car->hd.where.t[0] - route->x, z = car->hd.where.t[2] - route->z;
    const int unitsPerMetre = CityUnitsPerMetre(route->city);
    const int lateral = FIXED(x*RCOS(route->heading) - z*RSIN(route->heading));
    const int desired = route->heading - std::clamp(lateral * 256 / (5 * unitsPerMetre), -160, 160);
    input.steer = std::clamp(DIFF_ANGLES(car->hd.direction, desired)/200.f, -.45f, .45f);
    const auto& v = car->st.n.linearVelocity;
    const float speed = std::hypot(float(v[0]), float(v[2])) * (float(driveGameHz) / (ONE * unitsPerMetre));
    input.gas = .48f * std::clamp((12.f-speed)/1.2f, 0.f, 1.f);
    return input;
}

void QuestBenchmarkPose(DriveView& view, float offset) {
    // Keep the runtime projection and a fixed 64 mm eye separation while repeating the same gaze.
    for (int i = 0; i < 3; ++i) {
        view.offset[i] = i == 0 ? offset : 0.f;
        for (int j = 0; j < 3; ++j) view.rotation[i][j] = float(i == j);
    }
}

void QuestBenchmarkBeginFrame() {
    if (sampleStart && !done && !runtimeOnly) QuestGpuProfile::beginFrame(frames);
}

void QuestBenchmarkAfterFrame(int64_t time, bool focusedStereo, int width, int height) {
    if (done) return;
    const auto* car = playerCar();
    if (!focusedStereo || !car || (lastFrame && time <= lastFrame)) {
        if (sampleStart) {
            if (!focusedStereo) abortRun("focused_stereo_lost");
            else if (!car) abortRun("player_car_missing");
            else abortRun("nonmonotonic_display_time");
        }
        warmupStart = lastFrame = 0;
        return;
    }
    if (car->felonyRating != 0) { abortRun("wanted_level"); return; }
    const int64_t interval = time - lastFrame;
    // Restart a disrupted warmup. Once measuring, a long stall in focused
    // gameplay belongs in the result, including its missed display periods.
    if (!sampleStart && interval > 500000000) warmupStart = 0;
    lastFrame = time;
    if (!warmupStart) warmupStart = time;
    if (time-warmupStart < warmupNs) return;
    const int x = car->hd.where.t[0], z = car->hd.where.t[2];
    if (!sampleStart) {
        sampleStart = time;
        missedFrames.clear();
        missedFrames.reserve(1024);
        const auto& settings = GetEnhancementSettings();
        PortLog(PortLogLevel::info, "QuestPerf", "START city=%s effect=%s width=%d height=%d "
                    "facades=%d skyline=1 distant=1 bilinear=%d "
                    "treeVariation=%d streetDensity=%d eventFrequency=%d ambienceVolume=%d start_x=%d start_z=%d "
                    "lights=%d sky_ticks=%d",
                    route->name, runtimeOnly ? "full-runtime" : effects[static_cast<int>(effect)], width, height,
                    int(QuestFacadeDetailsEnabled()),
                    g_cfg_bilinearFiltering, settings.treeVariation, settings.streetDensity,
                    settings.eventFrequency, settings.ambienceVolume, x, z, gLightsOn, DawnCount);
    } else {
        travelled += std::hypot(double(x-previousX), double(z-previousZ))/CityUnitsPerMetre(route->city);
        // Allow normal timestamp jitter. The target is one submission per 72 Hz refresh.
        if (interval > 1500000000LL / 72) missedFrames.push_back({frames, x, z, interval});
        ++frames;
        if (!passedMidpoint && time-sampleStart >= sampleNs/2) {
            midpointX = x;
            midpointZ = z;
            passedMidpoint = true;
        }
        if (time-sampleStart >= sampleNs) {
            if (travelled < 45.) { abortRun("insufficient_distance"); return; }
            done = true;
            QuestGpuProfile::finish();
            logMissedFrames();
            PortLog(PortLogLevel::info, "QuestPerf", "END frames=%u elapsed_ns=%lld metres=%.3f "
                                "mid_x=%d mid_z=%d end_x=%d end_z=%d gaps=%zu lights=%d sky_ticks=%d",
                                frames, static_cast<long long>(time-sampleStart), travelled,
                                midpointX, midpointZ, x, z, missedFrames.size(), gLightsOn, DawnCount);
        }
    }
    previousX = x;
    previousZ = z;
}
