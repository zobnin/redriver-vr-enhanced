#include "driver1/cities.h"
#include "drive.h"
#include "game_host.h"
#include "ride_menu.h"
#include "cabin_test.h"
#include "driver1/runtime/credits.h"
#include "pass.h"
#include "performance.h"
#include "ped_gallery.h"
#include "settings.h"
#include "driver2.h"
#include "facades.h"
#include "street_events.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/cutscene.h"
#include "C/denting.h"
#include "C/felony.h"
#include "C/glaunch.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/pause.h"
#include "C/pad.h"
#include "C/players.h"
#include "C/overmap.h"
#include "C/replays.h"
#include "C/pres.h"
#include "C/scores.h"
#include "C/sound.h"
#include "C/state.h"
#include "C/system.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <SDL_timer.h>

namespace {
enum class MenuState { closed, choosing, paused, result, loading };
enum class Destination { selectedRide, retry, frontend };
Destination destination;
bool completed, gallery, cabinTest;
enum MenuItem {
    cityRow, timeRow, weatherRow, spawnRow, policeRow, mainMenuRow, facadesRow,
    restartRow, resetDamageRow, depleteTargetRow, resetFelonyRow, resetTimerRow, fpsRow
};
MenuState state = MenuState::closed;
PAUSEMODE nativeMenuMode = PAUSEMODE_PAUSE;
constexpr const char* cities[] = {"Chicago", "Havana", "Las Vegas", "Rio de Janeiro"};
constexpr int galleryCity = CITY_COUNT;
constexpr int cabinCity = galleryCity + 1;
constexpr int rideCities[] = {CITY_MIAMI, CITY_FRISCO, CITY_LA, CITY_NEWYORK, CITY_NEWCASTLE, 0, 1, 2, 3, cabinCity, galleryCity};
constexpr const char* bayNames[CabinTest::bays] = {"Bay 1", "Bay 2", "Bay 3", "Bay 4 - Police", "Bay 5 - Van", "Bay 6 - Bus"};
int returnCity, returnTime, returnWeather;
constexpr const char* times[] = {"Dawn", "Day", "Dusk", "Night"};
constexpr const char* weatherNames[] = {"Clear", "Rain", "Wet"};
constexpr const char* onOff[] = {"Off", "On"};
constexpr int facadeSpawn = 4;
constexpr const char* spawnNames[] = {"Default", "Pursuit start", "Getaway start", "Gate Race start", "Facade block"};
// Original starts from driving missions 70/102/134 + 8 * city. The heading
// puts the car in its lane and the ordinary level loader streams the region.
struct Spawn {
    int x, z, heading;
};
constexpr Spawn driveStarts[4][3] = {{{-103108, 31982, 512}, {-38693, -42982, 2050}, {-313392, -113462, 0}},
                                     {{6101, -225831, 2050}, {-231840, -222772, 0}, {-94010, -172711, 0}},
                                     {{-93931, 373823, 3075}, {216848, 704353, 0}, {-118183, 580602, 3075}},
                                     {{206060, 236038, 2048}, {192095, 263689, 3070}, {134076, -286881, 2050}}};
int city, timeOfDay, selectedWeather, selectedRow, savedPause, rideSpawn, selectedSpawn;
bool ridePolice = true, selectedPolice, stickReady;
const char* menuMessage;
unsigned framesPerSecond;

struct MenuOption {
    MenuItem item;
    const char* label;
};

struct MenuPage {
    const char* title;
    const MenuOption* options;
    int rows;
};

MenuPage debugPage() {
    static constexpr MenuOption ride[] = {
        {cityRow, "City"}, {timeRow, "Time of day"}, {weatherRow, "Weather"}, {spawnRow, "Spawn"},
        {policeRow, "Police"}, {mainMenuRow, "Main menu"}, {facadesRow, "Facade details"}, {fpsRow, "FPS counter"}
    };
    static constexpr MenuOption mission[] = {
        {resetDamageRow, "Reset damage"}, {depleteTargetRow, "Deplete target health"},
        {resetFelonyRow, "Reset felony"}, {resetTimerRow, "Reset timer"},
        {fpsRow, "FPS counter"}
    };
    static constexpr MenuOption drivingGame[] = {
        {restartRow, "Restart"}, {mainMenuRow, "Main menu"}, {facadesRow, "Facade details"}, {fpsRow, "FPS counter"}
    };
    if (GameType == GAME_MISSION) return {"Debug menu", mission, std::size(mission)};
    if (GameType == GAME_TAKEADRIVE) return {"Debug menu", ride, std::size(ride)};
    return {"Paused", drivingGame, std::size(drivingGame)};
}

CAR_DATA* playerCar() {
    return MainPlayer.playerCarId >= 0 ? &car_data[MainPlayer.playerCarId] : nullptr;
}

void resetMissionStat(MenuItem row) {
    if (row == resetDamageRow) {
        if (auto* car = playerCar()) {
            car->totalDamage = 0;
            std::fill(std::begin(car->ap.damage), std::end(car->ap.damage), 0);
            car->ap.flags &= ~0xf; // Refit missing hubcaps.
            ResetImpactDents(car->id);
            DentCar(car);
            car->ap.needsDenting = 0;
        }
    } else if (row == resetFelonyRow) {
        *GetPlayerFelony(&MainPlayer) = 0;
    } else if (row == resetTimerRow) {
        ResetPlayerMissionTimer();
    }
}

void drawMissionStat(MenuItem row, int y) {
    if (row == resetTimerRow) {
        const auto& timer = Mission.timer[0];
        char time[12] = "--:--";
        if (timer.visible())
            snprintf(time, sizeof(time), "%02d:%02d", timer.minutes(), timer.seconds());
        PrintStringRightAligned(time, 262, y);
        return;
    }
    int value, maximum;
    if (row == resetDamageRow) {
        const auto* car = playerCar();
        if (!car) {
            PrintStringRightAligned("On foot", 262, y);
            return;
        }
        value = car->totalDamage;
        maximum = std::max(1, MaxPlayerDamage[0]);
    } else if (row == resetFelonyRow) {
        value = *GetPlayerFelony(&MainPlayer);
        maximum = FELONY_MAX_VALUE;
    } else {
        return;
    }
    char percent[12];
    snprintf(percent, sizeof(percent), "%d%%", (value * 100 + maximum - 1) / maximum);
    PrintStringRightAligned(percent, 262, y);
}

int selectedRideTime() { return Driver1NightOnlyCity(city) ? TIME_NIGHT : timeOfDay; }

bool rideSettingAvailable(MenuItem item) {
    if (city == galleryCity) return item == cityRow || item == mainMenuRow || item == facadesRow || item == fpsRow;
    if (city == cabinCity && item == policeRow) return false;
    if (item == timeRow) return !Driver1NightOnlyCity(city);
    if (item == spawnRow) return !IsDriver1City(city);
    return true;
}

const char* rideSetting(MenuItem row) {
    if (row == cityRow) {
        if (city == cabinCity) return "Cabin Test";
        if (IsDriver1City(city)) return Driver1::cities[city - CITY_MIAMI].name;
        return city == galleryCity ? "Pedestrian Gallery" : cities[city];
    }
    if (city == galleryCity) return "-";
    switch (row) {
        case timeRow: return times[selectedRideTime()];
        case weatherRow: return weatherNames[selectedWeather];
        case spawnRow: return city == cabinCity ? bayNames[selectedSpawn] : spawnNames[selectedSpawn];
        case policeRow: return onOff[city != cabinCity && selectedPolice];
        default: return "";
    }
}

void openNativePause(PAUSEMODE mode) {
    nativeMenuMode = mode;
    pauseflag = 1;
    PauseSound();
    QuestSilencePassEffects();
    ShowPauseMenu(mode);
    state = MenuState::paused;
}

void rectangle(int x, int y, int w, int h, int r, int g, int b) {
    auto* tile = reinterpret_cast<TILE*>(current->primptr);
    setTile(tile);
    setXY0(tile, x, y);
    setWH(tile, w, h);
    setRGB0(tile, r, g, b);
    addPrim(current->ot + 1, tile);
    current->primptr += sizeof(TILE);
}
}

bool QuestInPedGallery() { return gallery; }
int CabinTest::startBay() { return rideSpawn; }
bool CabinTest::active() {
    return cabinTest && !gallery && GameType == GAME_TAKEADRIVE && GameLevel == CabinTest::city && !gLoadedReplay;
}

static void startPedGallery() {
    gallery = true;
    NumPlayers = 1;
    GameType = GAME_TAKEADRIVE;
    GameLevel = 0;
    gWantNight = gSubGameNumber = 0;
    gLoadedReplay = NoPlayerControl = 0;
    wantedTimeOfDay = TIME_DAY;
    wantedWeather = WEATHER_NONE;
    wantedCar[0] = wantedCar[1] = -1;
    CurrentGameMode = WantedGameMode = GAMEMODE_NORMAL;
    gHaveStoredData = 0;
    SetState(STATE_GAMESTART);
}

void QuestLeavePedGallery() {
    QuestSilencePassEffects();
    city = returnCity;
    timeOfDay = returnTime;
    selectedWeather = returnWeather;
    selectedSpawn = rideSpawn;
    selectedPolice = ridePolice;
    destination = Destination::selectedRide;
    state = MenuState::loading;
}

bool QuestRideMenuVisible() { return state != MenuState::closed || game_over; }
bool QuestMapPanelOpaque() {
    return state == MenuState::paused && gShowMap;
}
void QuestApplyRideSpawn(int& x, int& z, int& heading) {
    if (Driver1::Credits::active()) { Driver1::Credits::applySpawn(x, z, heading); return; }
    if (QuestBenchmarkActive()) { QuestBenchmarkSpawn(x, z, heading); return; }
    if (CabinTest::active() || GameType != GAME_TAKEADRIVE || gLoadedReplay || !rideSpawn || unsigned(GameLevel) >= 4)
        return;
    // Westbound through the demo block, with the storefronts on the right.
    constexpr Spawn facadeBlock{-64300, -38912, 3072};
    if (rideSpawn == facadeSpawn && GameLevel != 0) return;
    const auto& p = rideSpawn == facadeSpawn ? facadeBlock : driveStarts[GameLevel][rideSpawn - 1];
    x = p.x;
    z = p.z;
    heading = p.heading;
}
bool QuestRideRequested() {
    return state == MenuState::loading;
}
void QuestDefaultRideSpawn() { cabinTest = false; rideSpawn = 0; }
bool QuestRidePoliceEnabled() {
    if (CabinTest::active() || Driver1::Credits::active() || QuestBenchmarkActive()) return false;
    return GameType != GAME_TAKEADRIVE || QuestRecordedPolice(ridePolice);
}

const char* QuestPrepareRide(int level, bool night) {
    char file[64];
    snprintf(file, sizeof(file), "%s%s", night && !IsDriver1City(level) ? "N" : "", CityLevelFile(level));
    if (!FileExists(file)) return "Level data unavailable";
    return nullptr;
}

void QuestShowGameResult(bool complete) {
    if (Driver1::Credits::active()) return;
    if (state != MenuState::closed) return;
    if (NoPlayerControl && (gLoadedReplay || AttractMode)) {
        EndGame(GAMEMODE_QUIT);
        return;
    }
    if (GameType == GAME_MISSION) {
        if (!NoPlayerControl && !gOutOfTape) ReplayParameterPtr->RecordingEnd = CameraCnt;
        openNativePause(complete ? PAUSEMODE_COMPLETE : PAUSEMODE_GAMEOVER);
        return;
    }
    // Timed cone runs and Survival can set a record when the run ends in failure.
    if (complete || GameType == GAME_SURVIVAL || GameType == GAME_TRAILBLAZER || GameType == GAME_GATERACE) {
        SCORE_ENTRY* table = nullptr;
        const int place = OnScoreTable(&table);
        if (place >= 0) AddScoreToTable(table, place);
    }
    completed = complete;
    state = MenuState::result;
    pauseflag = 1;
    PauseSound();
    QuestSilencePassEffects();
}

// Returns true when the cached HUD texture needs redrawing.
bool QuestUpdateRideMenu(bool toggle, bool confirm, float x, float y) {
    if (Driver1::Credits::active()) {
        if (FrameCnt > 15 && (confirm || toggle)) Driver1::Credits::finish();
        return true;
    }
    if (state == MenuState::loading || state == MenuState::paused) return false;
    if (state == MenuState::result) {
        if (!confirm && !toggle) return false;
        destination = toggle ? Destination::frontend : Destination::retry;
        state = MenuState::loading;
        return true;
    }
    if (toggle && FrameCnt > 0) {
        if (state == MenuState::closed) {
            if (!EnhancementEnabled(Enhancement::debugMenu)) return false;
            if (GameType == GAME_MISSION &&
                (!Mission.active || Mission.gameover_delay >= 0 || NoPlayerControl || gInGameCutsceneActive))
                return false;
            city = returnCity = CabinTest::active() ? cabinCity : GameLevel;
            timeOfDay = returnTime = gTimeOfDay;
            selectedWeather = returnWeather = unsigned(gWeather) <= WEATHER_WET ? gWeather : WEATHER_NONE;
            selectedPolice = ridePolice;
            selectedSpawn = rideSpawn;
            selectedRow = 0;
            stickReady = false;
            menuMessage = nullptr;
            savedPause = pauseflag;
            pauseflag = 1;
            if (!savedPause) PauseSound();
            QuestSilencePassEffects();
            state = MenuState::choosing;
        } else {
            state = MenuState::closed;
            pauseflag = savedPause;
            if (!savedPause) UnPauseSound();
        }
        return true;
    }
    if (state != MenuState::choosing) return false;
    const bool ride = GameType == GAME_TAKEADRIVE;
    const auto page = debugPage();
    const MenuItem item = page.options[selectedRow].item;
    auto toggleFacades = [] {
        menuMessage = QuestSetFacadeDetails(!QuestFacadeDetailsEnabled()) ? nullptr : "Could not save facade setting";
        return true;
    };
    auto toggleFps = [] {
        menuMessage = SetEnhancementEnabled(Enhancement::fps, !EnhancementEnabled(Enhancement::fps))
                        ? nullptr : "Could not save FPS setting";
        return true;
    };
    if (confirm) {
        if (item == fpsRow) return toggleFps();
        if (GameType == GAME_MISSION) {
            if (item == depleteTargetRow)
                menuMessage = DepleteMissionChaseTarget() ? "Target health depleted" : "No damageable chase target";
            else
                resetMissionStat(item);
            return true;
        }
        if (item == facadesRow) return toggleFacades();
        if (item == restartRow)
            destination = Destination::retry;
        else if (item == mainMenuRow)
            destination = Destination::frontend;
        else {
            menuMessage = city == galleryCity ? (FileExists(LevelFiles[0]) ? nullptr : "Chicago character data unavailable")
                                           : QuestPrepareRide(city == cabinCity ? CabinTest::city : city, selectedRideTime() >= TIME_DUSK);
            if (menuMessage) return true;
            destination = Destination::selectedRide;
        }
        state = MenuState::loading;
        return true;
    }
    const float ax = std::fabs(x), ay = std::fabs(y);
    if (ax < .35f && ay < .35f) stickReady = true;
    if (!stickReady || (ax < .65f && ay < .65f)) return false;
    stickReady = false;
    menuMessage = nullptr;
    if (ay > ax) {
        const int direction = y < 0 ? 1 : page.rows - 1;
        do {
            selectedRow = (selectedRow + direction) % page.rows;
        } while (ride && !rideSettingAvailable(page.options[selectedRow].item));
    } else if (item == facadesRow) {
        return toggleFacades();
    } else if (item == fpsRow) {
        return toggleFps();
    } else if (!ride || item == mainMenuRow) {
        return false;
    } else if (item == weatherRow) {
        const int count = std::size(weatherNames);
        selectedWeather = (selectedWeather + (x > 0 ? 1 : count - 1)) % count;
    } else if (item == policeRow) {
        selectedPolice = !selectedPolice;
    } else if (item == cityRow) {
        const bool leavingTest = city == cabinCity;
        const int count = std::size(rideCities);
        int index = std::find(std::begin(rideCities), std::end(rideCities), city) - std::begin(rideCities);
        const int step = x > 0 ? 1 : count - 1;
        do {
            index = (index + step) % count;
            city = rideCities[index];
        } while (IsDriver1City(city) && !FileExists(CityLevelFile(city)));
        if (leavingTest || city == cabinCity || IsDriver1City(city) || (city != 0 && selectedSpawn == facadeSpawn)) selectedSpawn = 0;
    } else {
        int& choice = item == timeRow ? timeOfDay : selectedSpawn;
        const int count = item == timeRow ? std::size(times) : city == cabinCity ? CabinTest::bays :
                          city == 0 ? facadeSpawn + 1 : facadeSpawn;
        choice = (choice + (x > 0 ? 1 : count - 1)) % count;
    }
    return true;
}

bool QuestUpdatePause(bool menu, GameMenuKey key, float stickX, float stickY, bool rotateMap) {
    const bool back = key == GameMenuKey::back;
    if (Driver1::Credits::active()) {
        if (FrameCnt > 15 && (menu || back)) Driver1::Credits::finish();
        return menu || back;
    }
    if (state == MenuState::closed && NoPlayerControl && FrameCnt > 0 && (menu || back)) {
        if (gLoadedReplay || AttractMode) EndGame(GAMEMODE_QUIT);
        else QuestShowGameResult(gMissionCompletionState == PAUSEMODE_COMPLETE);
        return true;
    }
    if (state == MenuState::closed && FrameCnt > 0 && (menu || (GameType == GAME_MISSION && back))) {
        openNativePause(PAUSEMODE_PAUSE);
        return true;
    }
    if (state != MenuState::paused) return false;

    static const unsigned short buttons[] = {0, MPAD_D_UP, MPAD_D_DOWN, MPAD_D_LEFT, MPAD_D_RIGHT, MPAD_CROSS, MPAD_TRIANGLE};
    Pads[0].dirnew = Pads[0].direct = menu || back ? MPAD_START | MPAD_TRIANGLE : buttons[int(key)];
    bool moveMap = false;
    if (gShowMap) {
        if (rotateMap) Pads[0].dirnew |= MPAD_CIRCLE;
        static uint64_t lastPan;
        const auto now = SDL_GetTicks64();
        if (now - lastPan >= 33 && (std::fabs(stickX) > .35f || std::fabs(stickY) > .35f)) {
            if (stickX < -.35f) Pads[0].direct |= MPAD_D_LEFT;
            if (stickX > .35f) Pads[0].direct |= MPAD_D_RIGHT;
            if (stickY < -.35f) Pads[0].direct |= MPAD_D_DOWN;
            if (stickY > .35f) Pads[0].direct |= MPAD_D_UP;
            lastPan = now;
            moveMap = true;
        }
    }
    pad_connected = 1;
    const int result = UpdatePauseMenu(nativeMenuMode);
    if (result == MENU_QUIT_CONTINUE) {
        Pads[0].dirnew = Pads[0].direct = 0;
        state = MenuState::closed;
        pauseflag = 0;
        UnPauseSound();
    } else if (GameType == GAME_MISSION && result != MENU_QUIT_NONE) {
        GAMEMODE mode;
        switch (result) {
            case MENU_QUIT_NEXTMISSION: mode = GAMEMODE_NEXTMISSION; break;
            case MENU_QUIT_RESTART: mode = GAMEMODE_RESTART; break;
            case MENU_QUIT_DIRECTOR: mode = GAMEMODE_DIRECTOR; break;
            case MENU_QUIT_QUICKREPLAY: mode = GAMEMODE_REPLAY; break;
            case MENU_QUIT_QUIT: mode = GAMEMODE_QUIT; break;
            default: return false;
        }
        state = MenuState::closed;
        EndGame(mode);
    } else if (result == MENU_QUIT_RESTART || result == MENU_QUIT_QUIT) {
        destination = result == MENU_QUIT_RESTART ? Destination::retry : Destination::frontend;
        state = MenuState::loading;
    }
    return menu || key != GameMenuKey::none || (gShowMap && (moveMap || rotateMap));
}

void QuestStartSelectedRide() {
    state = MenuState::closed;
    pauseflag = game_over = 0;
    UnPauseSound();
    CurrentGameMode = WantedGameMode = GAMEMODE_NORMAL;
    gHaveStoredData = 0;
    if (destination == Destination::frontend) {
        gallery = false;
        QuestDefaultRideSpawn();
        lead_car = NoPlayerControl = 0;
        SetState(STATE_INITFRONTEND);
        return;
    }
    if (destination == Destination::selectedRide) {
        if (city == galleryCity) {
            startPedGallery();
            return;
        }
        gallery = false;
        cabinTest = city == cabinCity;
        rideSpawn = selectedSpawn;
        if (!cabinTest) ridePolice = selectedPolice;
        GameType = GAME_TAKEADRIVE;
        GameLevel = cabinTest ? CabinTest::city : city;
        wantedTimeOfDay = selectedRideTime();
        gWantNight = wantedTimeOfDay >= TIME_DUSK;
        gSubGameNumber = 0;
        wantedCar[0] = wantedCar[1] = -1;
        wantedWeather = selectedWeather;
    }
    SetState(STATE_GAMESTART);
}

void QuestDrawRideMenu() {
    if (state == MenuState::paused) {
        if (gShowMap) DrawFullscreenMap();
        else DrawPauseMenus();
        return;
    }
    SetTextColour(128, 128, 112);
    if (state == MenuState::loading || game_over) {
        PrintStringCentred("Loading...", 110);
        return;
    }
    if (state == MenuState::result) {
        PrintStringCentred(completed ? "Completed" : "Game over", 74);
        if (GameType != GAME_TAKEADRIVE) {
            char score[64];
            const int t = gPlayerScore.time;
            snprintf(score, sizeof(score), "Time  %d:%02d.%02d", t / 180000, t / 3000 % 60, t / 30 % 100);
            PrintStringCentred(score, 100);
            if (GameType == GAME_GATERACE || GameType == GAME_TRAILBLAZER || GameType == GAME_CHECKPOINT) {
                const char* units = GameType == GAME_GATERACE ? "Gates" : GameType == GAME_CHECKPOINT ? "Checks" : "Cones";
                snprintf(score, sizeof(score), "%s  %d", units, gPlayerScore.items);
                PrintStringCentred(score, 119);
            }
        }
        PrintStringCentred(GetGameControlHints().result, 148);
        rectangle(32, 62, 256, 110, 18, 23, 30);
        return;
    }
    const bool ride = GameType == GAME_TAKEADRIVE;
    const auto page = debugPage();
    PrintString(page.title, 46, 38);
    const int rowHeight = ride ? 15 : 19;
    for (int row = 0; row < page.rows; ++row) {
        const int y = 53 + row * rowHeight;
        const bool selected = row == selectedRow;
        SetTextColour(128, selected ? 122 : 112, selected ? 78 : 108);
        const auto& option = page.options[row];
        PrintString(ride && city == cabinCity && option.item == spawnRow ? "Start car" : option.label, 46, y);
        if (option.item == fpsRow) {
            PrintStringRightAligned(onOff[EnhancementEnabled(Enhancement::fps)], 262, y);
        } else if (GameType == GAME_MISSION) {
            drawMissionStat(option.item, y);
        } else if (option.item == facadesRow) {
            PrintStringRightAligned(onOff[QuestFacadeDetailsEnabled()], 262, y);
        } else if (ride && option.item != mainMenuRow) {
            PrintStringRightAligned(rideSetting(option.item), 262, y);
        }
        if (selected) PrintString(">", 269, y);
    }
    SetTextColour(112, 112, 104);
    PrintString(GetGameControlHints().rideMenu, 46, 178);
    if (menuMessage) PrintString(menuMessage, 46, 198);
    rectangle(39, 51 + selectedRow * rowHeight, 242, rowHeight, 49, 58, 65);
    rectangle(32, 32, 256, menuMessage ? 186 : 168, 18, 23, 30);
}

bool QuestSampleFps() {
    static uint64_t started;
    static unsigned frames;
    if (!EnhancementEnabled(Enhancement::fps)) {
        started = frames = framesPerSecond = 0;
        return false;
    }
    const auto now = SDL_GetTicks64();
    const auto elapsed = now - started;
    if (!started || elapsed >= 1500) {
        started = now;
        frames = 0;
    } else {
        ++frames;
        if (elapsed < 500) return false;
        const unsigned fps = (frames * 1000 + elapsed / 2) / elapsed;
        started = now;
        frames = 0;
        if (fps != framesPerSecond) {
            framesPerSecond = fps;
            return true;
        }
    }
    return false;
}

void QuestDrawFps() {
    if (!EnhancementEnabled(Enhancement::fps) || !framesPerSecond) return;
    char label[24];
    snprintf(label, sizeof(label), "%u FPS", framesPerSecond);
    SetTextColour(128, 128, 112);
    PrintStringRightAligned(label, driveHudWidth - 16, 9);
}
