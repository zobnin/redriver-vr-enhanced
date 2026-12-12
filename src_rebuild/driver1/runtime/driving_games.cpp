#include "driver2.h"
#include "driving_games.h"
#include "driver1/game_import.h"
#include "chase_replay.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/cop_ai.h"
#include "C/drivinggames.h"
#include "C/glaunch.h"
#include "C/main.h"
#include "C/map.h"
#include "C/overmap.h"
#include "C/overlay.h"
#include "C/players.h"
#include "C/mission.h"
#include "C/scores.h"
#include "C/system.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
Driver1::DrivingGame game;
Driver1::PoliceRules policeRules;
Driver1::ChaseRange pursuitRange;
int nextPoint, laps;
bool started, ambush, seen;
SCORE_ENTRY scores[58][5];
bool scoresLoaded;
} // namespace

int Driver1GameNumber(int type, int city, int route) {
    const int c = city - CITY_MIAMI;
    if (type == GAME_SECRET && city == CITY_TRAIN && unsigned(route) < 8) return Driver1::gameBase + 106 + route;
    if (unsigned(c) >= 4 || unsigned(route) > 1) return -1;
    int n;
    switch (type) {
    case GAME_GETAWAY:
        if (route) return -1;
        n = 56 + c;
        break;
    case GAME_CHECKPOINT:
        n = 60 + 2 * c + route;
        break;
    case GAME_TRAILBLAZER:
        n = 68 + 2 * c + route;
        break;
    case GAME_SURVIVAL:
        if (route) return -1;
        n = 76 + c;
        break;
    case GAME_PURSUIT:
        n = 80 + 2 * c + route;
        break;
    default:
        return -1;
    }
    return Driver1::gameBase + n;
}

int Driver1GameRoute(int type, int city, int mission) {
    if (!Driver1::drivingGame(mission)) return -1;
    for (int route = 0; route < 8; ++route)
        if (Driver1GameNumber(type, city, route) == mission) return route;
    return -1;
}

const Driver1::DrivingGame& Driver1CurrentGame() {
    return game;
}

bool Driver1LoadGame(int mission) {
    const int script = mission - Driver1::gameBase;
    policeRules = {};
    pursuitRange = {};
    // Current user packs contain the original program as well as the older
    // predecoded course. Read the live rules from the same source as the importer.
    char archivePath[] = "D1PACK1\\MISSION.BLK";
    if (FileExists(archivePath)) {
        std::vector<unsigned char> archive(Driver1::missionArchiveLimit);
        const int bytes = LoadfileSeg(archivePath, reinterpret_cast<char*>(archive.data()), 0, int(archive.size()));
        if (bytes <= 0 || !Driver1::missionArchiveComplete(archive.data(), size_t(bytes))) return false;
        archive.resize(size_t(bytes));
        try {
            game = Driver1::readDrivingGame(archive, script, &policeRules, &pursuitRange);
        } catch (const std::runtime_error&) {
            return false;
        }
    } else {
        char path[48];
        snprintf(path, sizeof(path), "D1PACK1\\G%d.BIN", script);
        game = {};
        const int bytes = LoadfileSeg(path, reinterpret_cast<char*>(&game), 0, sizeof(game));
        if (!((game.version == 1 && bytes == offsetof(Driver1::DrivingGame, chaseCar)) ||
              (game.version == 2 && bytes == sizeof(game)))) return false;
        if (script == 82) pursuitRange.finish = 100000000; // San Francisco course 1 in legacy packs.
        policeRules.speed = game.copSpeed;
        policeRules.power = game.copPower;
        if (GameType == GAME_SURVIVAL || GameType == GAME_GETAWAY) {
            policeRules.respawnTicks = GameType == GAME_SURVIVAL ? 0 : 100000;
            policeRules.speedGain = policeRules.powerGain = GameType == GAME_SURVIVAL ? 1024 : 0;
            policeRules.respawnGain = 0;
            policeRules.batterFelony = GameType == GAME_SURVIVAL ? 0 : 2048;
            policeRules.immortal = 1;
        }
    }
    if (game.script != script || unsigned(game.count) > 100 ||
        (GameType == GAME_TRAILBLAZER ? game.count != 100 : game.count > MAX_MISSION_TARGETS))
        return false;
    game.finish[63] = game.instruction[63] = 0;
    nextPoint = laps = 0;
    started = ambush = seen = false;
    const int city = Driver1::gameCity(script);
    const int route = Driver1GameRoute(GameType, city, mission);
    if (route < 0) return false;
    gSubGameNumber = route;
    auto& header = *MissionHeader;
    header.city = city;
    header.playerStartPosition = {game.x, game.z};
    header.playerStartRotation = game.heading;
    header.playerCarModel = Driver1::playerBody(0);
    header.playerCarColour = 0;
    header.maxDamage = game.damage;
    header.timer = game.seconds;
    header.timerFlags = game.seconds ? 0 : MISSIONTIMER_FLAG_COUNTER;
    header.type = city == CITY_TRAIN ? 4 : 0;
    header.cops.min = game.minimumCops;
    header.cops.max = game.cops;
    header.cops.speed = game.copSpeed;
    header.cops.power = game.copPower;
    memset(MissionTargets, 0, MAX_MISSION_TARGETS * sizeof(*MissionTargets));
    if (GameType == GAME_CHECKPOINT || city == CITY_TRAIN) {
        for (int i = 0; i < game.count; ++i) {
            auto& t = MissionTargets[i];
            t.type = Target_Point;
            t.s.display_flags = 0x70;
            t.s.point.posX = game.points[i].x;
            t.s.point.posZ = game.points[i].z;
            t.s.point.radius = game.points[i].radius;
            t.s.point.loseTailMessage = -1;
        }
    }
    if (GameType == GAME_PURSUIT) {
        // Fifteen original takes per course in groups of twenty directory entries.
        const int entry = 120 + 20 * (script - 80) + unsigned(gRandomChase) % 15;
        auto& t = MissionTargets[0];
        t.type = Target_Car;
        t.s.display_flags = 0x70;
        auto& car = t.s.car;
        if (!Driver1::loadChase(entry, car.posX, car.posZ, car.rotation)) return false;
        car.slot = -1;
        const int body = Driver1::missionBody(game.chaseCar, header.playerCarModel);
        if (body < 0) return false;
        car.model = body;
        car.palette = unsigned(game.chaseColour) < 6 ? game.chaseColour : 0;
        car.type = 3;
        car.chasing.maxDamage = game.targetDamage;
        car.chasing.gettingFarMessage = 255;
        car.chasing.tooFarMessage = -1;
    }
    return true;
}

bool Driver1StepGame(MR_THREAD* thread) {
    if (Mission.gameover_delay >= 0 || MainPlayer.playerCarId < 0) return false;
    if (!started) {
        started = true;
        policeRules.apply();
        car_data[MainPlayer.playerCarId].felonyRating = game.heat;
        if (game.instruction[0] && GameType != GAME_TRAILBLAZER && GameLevel != CITY_TRAIN)
            SetMissionMessage(game.instruction, 2, 3);
    }
    if (game.cops && !ambush) {
        LONGVECTOR4 pos{game.ambushX, 10000, game.ambushZ, 0};
        int slot = CreateStationaryCivCar(game.ambushHeading, 0, 0, &pos, 0, 0, CONTROL_FLAG_COP);
        if (slot >= 0) {
            auto& cop = car_data[slot];
            InitCopState(&cop, nullptr);
            cop.ai.p.justPinged = 0;
            --numCivCars;
            ++numActiveCops;
            ambush = true;
        }
    }
    if (GameType == GAME_GETAWAY) {
        if (copsAreInPursuit) seen = true;
        return seen && !copsAreInPursuit;
    }
    if (GameType == GAME_SURVIVAL) return false;
    if (GameType == GAME_TRAILBLAZER) return gTrailblazerConeIndex >= game.count;
    if (GameType == GAME_PURSUIT) {
        auto& target = MissionTargets[0].s.car;
        if (target.slot < 0) {
            MRProcessTarget(thread, MissionTargets); // Ask the shared engine to create the replay car.
            return false;
        }
        MissionTargets[0].s.target_flags |= TARGET_FLAG_ACTIVE_P1 | TARGET_FLAG_VISIBLE_P1;
        const auto& lead = car_data[target.slot];
        target.posX = lead.hd.where.t[0];
        target.posZ = lead.hd.where.t[2];
        DamageBar.position = std::min<int>(game.targetDamage, lead.totalDamage);
        Driver1::showChaseTimer();
        const auto result = pursuitRange.check(int64_t(target.posX) - MainPlayer.pos[0],
                                               int64_t(target.posZ) - MainPlayer.pos[2],
                                               Driver1::chaseFramesLeft() == 0, lead.totalDamage >= game.targetDamage);
        if (result == Driver1::ChaseRange::escaped) {
            SetMissionMessage("You lost him!", 2, 2);
            SetMissionFailed(FAILED_MESSAGESET);
        }
        return result == Driver1::ChaseRange::caught;
    }
    if (nextPoint >= game.count || !MRProcessTarget(thread, &MissionTargets[nextPoint])) return false;
    if (GameLevel == CITY_TRAIN && nextPoint == 0) Mission.timer[0].count = 0;
    if (++nextPoint < game.count) return false;
    if (GameLevel != CITY_TRAIN) return true;
    gPlayerScore.items = ++laps;
    if (laps >= game.laps) return true;
    // The first target starts the clock. The last target is the same finish line.
    nextPoint = 1;
    for (int i = nextPoint; i < game.count; ++i)
        MissionTargets[i].s.target_flags = 0;
    return false;
}

SCORE_ENTRY* Driver1ScoreTable() {
    if (!scoresLoaded) {
        for (auto& table : scores)
            ResetTable(table);
        if (FILE* file = fopen("driver1-scores.dat", "rb")) {
            if (fread(scores, sizeof(scores), 1, file) != 1)
                for (auto& table : scores)
                    ResetTable(table);
            fclose(file);
        }
        scoresLoaded = true;
    }
    return scores[gCurrentMissionNumber - Driver1::gameBase - 56];
}

void Driver1SaveScoreTable() {
    if (FILE* file = fopen("driver1-scores.tmp", "wb")) {
        bool ok = fwrite(scores, sizeof(scores), 1, file) == 1;
        if (fclose(file) == 0 && ok) rename("driver1-scores.tmp", "driver1-scores.dat");
    }
}
