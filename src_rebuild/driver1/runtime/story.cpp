#include "driver2.h"
#include "story.h"
#include "credits.h"
#include "C/fmvplay.h"
#include "C/glaunch.h"
#include "C/loadsave.h"
#include "C/mission.h"
#include "C/state.h"
#include "C/system.h"
#include "ride_menu.h"
#include "disc_media.h"
#include "driver1/driving_games.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <string>

namespace Driver1Story {
namespace {
enum Command { setCity, room, drive, movie, trigger, ifFlag, ifOk, jump, stop, quitOnFail };
struct Node {
    int type, data, next, otherwise;
};
struct Offer {
    unsigned short type, message;
    int node;
};
constexpr unsigned saveVersion = 4;
struct Progress {
    unsigned version = saveVersion;
    int node = -1; // The PSX frontend runs the interview before entering node zero.
    unsigned flags = 0;
    int passed = 1;
    Spawn spawn{}, target{};
    CarCondition playerState{}, targetState{};
};
Progress progress, beforeMission;
std::array<Node, 182> nodes;
std::array<std::array<Offer, 4>, 28> rooms;
std::array<int, Driver1::missionArchiveLimit / 4> archive;
int archiveBytes;
std::array<Script, 118> scripts;
std::array<Offer, 4> choicesAt;
int playingChoice = -1;
int replayMission = -1;
int replayNext = -1; // The ladder node of the stage that follows the replayed one.
int count;
bool ready, pending, atRoom, finishedMission, introPending;
int scriptIndex(int id) {
    return id >= 53 && id <= 64 ? id - 9 : id >= 1 && id <= 44 ? id - 1 : -1;
}
// Scripts 44 to 55 have no title: the ladder runs them as later stages of a listed job.
constexpr int firstContinuation = presidentsRun - base + 1;
// The next stage of a passed job, if the ladder reaches one before the job ends.
// A phone room, another listed job, a city change or the end of the story ends it.
int continuationAfter(int node) {
    for (unsigned steps = 0, i = unsigned(nodes[node].next); steps < nodes.size() && i < nodes.size(); ++steps) {
        const Node& n = nodes[i];
        if (n.type == drive) return scriptIndex(n.data) >= firstContinuation ? int(i) : -1;
        if (n.type != movie && n.type != quitOnFail && n.type != jump) return -1;
        i = unsigned(n.next);
    }
    return -1;
}

bool decode(int index) {
    auto& result = scripts[index];
    result = {};
    int begin = archive[index], end = archive[index + 1];
    if (begin < archive[0] || end < begin || end > archiveBytes || (begin | end) % 4) return false;
    for (int pos = begin / 4; pos < end / 4;) {
        const int* p = archive.data() + pos;
        const int remaining = end / 4 - pos;
        int n = 0;
        const char* text = nullptr;
        switch (p[0]) {
        case 1:
        case 7:
        case 8:
        case 10:
        case 11:
        case 26:
        case 28:
        case 29:
        case 30:
        case 31:
        case 36:
        case 37:
        case 39:
        case 40:
        case 48:
        case 49:
        case 50:
        case 55:
        case 58:
        case 61:
        case 63:
        case 66:
        case 77:
        case 78:
        case 87:
        case 88:
        case 89:
        case 90:
        case 91:
        case 102:
            n = 1;
            break;
        case 9:
        case 24:
        case 34:
        case 35:
        case 38:
        case 51:
        case 52:
        case 53:
        case 64:
        case 65:
        case 67:
        case 68:
        case 74:
        case 84:
        case 108:
        case 111:
        case 114:
            n = 2;
            break;
        case 19:
        case 83:
        case 92:
        case 96:
        case 97:
        case 113:
            n = 3;
            break;
        case 25:
        case 98:
        case 103:
        case 112:
            n = 4;
            break;
        case 69:
            n = 5;
            break;
        case 71:
        case 82:
            n = 6;
            break;
        case 4:
        case 54:
            n = 7;
            break;
        case 80:
            n = 8;
            break;
        case 20:
        case 104: {
            if (remaining < 2 || unsigned(p[1]) > unsigned(remaining - 2) / (p[0] == 20 ? 3 : 1)) return false;
            n = 2 + p[1] * (p[0] == 20 ? 3 : 1);
            break;
        }
        case 2:
        case 22:
        case 70: {
            n = p[0] == 70 ? 4 : 3;
            if (remaining < n) return false;
            if (p[0] == 2 && p[1] != 0 && p[1] != 5 && p[1] != 7 && p[1] != 17 && p[1] != 20 && p[1] != 21 &&
                p[1] != 22 && p[1] != 23 && p[1] != 36 && p[1] != 64 && p[1] != 65)
                break;
            const int bytes = p[n - 1];
            if (bytes <= 0 || bytes % 4 || bytes / 4 > remaining - n) return false;
            text = reinterpret_cast<const char*>(p + n);
            if (!memchr(text, 0, bytes)) return false;
            n += bytes / 4;
            break;
        }
        default:
            return false;
        }
        if (n > remaining) return false;
        result.records.push_back({p[0], p + 1, text});
        switch (p[0]) {
        case 19:
            result.hasStart = true;
            result.x = p[1];
            result.z = p[2];
            break;
        case 22:
            if (!result.title) result.title = text;
            break;
        case 34: {
            constexpr int cityIds[] = {CITY_MIAMI, CITY_FRISCO, CITY_GARAGE, CITY_LA, -1, CITY_NEWYORK};
            if (unsigned(p[1]) >= std::size(cityIds)) return false;
            result.city = cityIds[p[1]];
            break;
        }
        case 52:
            result.heading = p[1] & 4095;
            break;
        case 30:
            result.weather = WEATHER_RAIN;
            break;
        case 31:
            result.time = TIME_NIGHT;
            break;
        case 39:
            result.time = TIME_DUSK;
            break;
        case 40:
            result.time = TIME_DAWN;
            break;
        case 64:
            result.playerCar = p[1];
            break;
        case 66:
            result.weather = WEATHER_SNOW;
            break;
        case 67:
            result.chaseCar = p[1];
            break;
        case 89:
            result.resumeCar = true;
            break;
        case 68:
            result.chaseColour = unsigned(p[1]) < 6 ? p[1] : 0;
            break;
        }
        pos += n;
    }
    if (index == 117) result.title = "The Interview";
    if (Driver1NightOnlyCity(result.city)) result.time = TIME_NIGHT;
    return result.city >= 0 && result.title && !result.records.empty() && result.records.back().op == 1;
}

std::string savePath() {
    char dir[2048];
    GetGameProfilePath(dir);
    return std::string(dir) + "/driver1-story.dat";
}
bool readSave(Progress& data) {
    FILE* f = fopen(savePath().c_str(), "rb");
    if (!f) return false;
    const size_t bytes = fread(&data, 1, sizeof(data), f);
    const size_t expected = data.version == 1 ? offsetof(Progress, target) :
                            data.version == 2 || data.version == 3 ? offsetof(Progress, playerState) : sizeof(data);
    const bool supported = data.version >= 1 && data.version <= saveVersion;
    // Version 2 stored Miami's civilian model for Jean-Paul's police escort.
    if (data.version == 2 && data.target.valid && data.target.model == 2) data.target.model = 0;
    auto valid = [](const Spawn& s) {
        return unsigned(s.valid) <= 1 && unsigned(s.model) <= 12 && unsigned(s.colour) <= 7;
    };
    auto validState = [](const CarCondition& state) {
        for (short panel : state.panels) if (panel < 0) return false;
        return state.damage >= 0 && unsigned(state.felony) <= 4096 && unsigned(state.clock) <= 3600 * 16384;
    };
    bool ok = supported && bytes == expected && fgetc(f) == EOF && data.node >= -1 &&
              data.node < int(nodes.size()) && data.flags < 4 && unsigned(data.passed) <= 1 && valid(data.spawn) &&
              valid(data.target) && validState(data.playerState) && validState(data.targetState);
    data.version = saveVersion;
    fclose(f);
    return ok;
}
bool writeSave(const Progress& data) {
    const auto path = savePath(), tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(&data, sizeof(data), 1, f) == 1;
    ok = fclose(f) == 0 && ok;
    return ok && rename(tmp.c_str(), path.c_str()) == 0;
}
bool playMovie(int id) {
    char file[64];
    snprintf(file, sizeof(file), "D1PACK1\\FMV\\RENDER%d.STR", id);
    if (!FileExists(file)) return true; // Data-only ISO, or a render absent from this pressing.
    RENDER_ARGS args{};
    args.nRenders = 1;
    args.Args[0].render = 128 + id;
    return PlayRender(&args);
}

bool launchMission(int number) {
    const Script& s = scripts[number - base];
    if (const char* error = QuestPrepareRide(s.city, s.time == TIME_NIGHT)) {
        QuestStoryError(error);
        return false;
    }
    beforeMission = progress;
    finishedMission = false;
    gHaveStoredData = 0;
    gCurrentMissionNumber = number;
    GameType = GAME_MISSION;
    GameLevel = s.city;
    gWantNight = s.time == TIME_NIGHT;
    wantedCar[0] = wantedCar[1] = wantedTimeOfDay = wantedWeather = -1;
    ResetCityType();
    NewLevel = 1;
    if (replayMission < 0 && !writeSave(progress)) QuestStoryError("Could not save Driver 1 progress");
    SetState(STATE_GAMELAUNCH);
    return true;
}
} // namespace

bool installed() {
    if (ready) return true;
    int n, r;
    char ladder[] = "D1PACK1\\MLADDER.PSX";
    if (!FileExists(ladder) || LoadfileSeg(ladder, (char*)&n, 0, 4) != 4 || n != int(nodes.size()) ||
        LoadfileSeg(ladder, (char*)nodes.data(), 4, sizeof(nodes)) != sizeof(nodes) ||
        LoadfileSeg(ladder, (char*)&r, 4 + sizeof(nodes), 4) != 4 || r != int(rooms.size()) ||
        LoadfileSeg(ladder, (char*)rooms.data(), 8 + sizeof(nodes), sizeof(rooms)) != sizeof(rooms))
        return false;
    archiveBytes = LoadfileSeg("D1PACK1\\MISSION.BLK", (char*)archive.data(), 0, sizeof(archive));
    if (archiveBytes <= 0 ||
        !Driver1::missionArchiveComplete(reinterpret_cast<const unsigned char*>(archive.data()), size_t(archiveBytes)))
        return false;
    for (const auto& node : nodes) {
        if (node.type == stop) continue;
        if (unsigned(node.next) >= nodes.size() || unsigned(node.otherwise) >= nodes.size() ||
            unsigned(node.type) > quitOnFail || (node.type == room && unsigned(node.data) >= rooms.size()) ||
            (node.type == drive && scriptIndex(node.data) < 0) ||
            ((node.type == trigger || node.type == ifFlag) && unsigned(node.data) >= 2))
            return false;
    }
    for (const auto& row : rooms)
        for (const auto& offer : row)
            if (offer.type == 2 && (unsigned(offer.node) >= nodes.size() || nodes[offer.node].type != drive))
                return false;
    for (int i = 0; i < 56; ++i)
        if (!decode(i)) {
            printError("Invalid Driver 1 script %d\n", i);
            return false;
        }
    ready = decode(117) && FileExists(CityLevelFile(CITY_GARAGE)) && FileExists("D1PACK1\\IVIEW.BIN");
    return ready;
}
const Script* script(int number) {
    return mission(number) && installed() ? &scripts[number - base] : nullptr;
}
Checkpoint checkpoint() {
    Progress data;
    if (!installed() || !readSave(data)) return Checkpoint::none;
    return data.node >= 0 && nodes[data.node].type == stop ? Checkpoint::complete : Checkpoint::active;
}
const char* start(bool resume) {
    if (!installed()) return "Import the Driver 1 disc to play Undercover";
    Progress next;
    if (resume && !readSave(next)) return "No Driver 1 saved game";
    progress = next;
    replayMission = -1;
    pending = true;
    atRoom = false;
    introPending = !resume;
    GameType = GAME_MISSION;
    return nullptr;
}
const char* replay(int number) {
    if ((unsigned(number - base) > unsigned(presidentsRun - base) && number != interview) ||
        checkpoint() != Checkpoint::complete)
        return "This mission is unavailable";
    progress = {};
    if (number != interview)
        for (int i = 0; i < int(nodes.size()); ++i)
            if (nodes[i].type == drive && base + scriptIndex(nodes[i].data) == number) {
                progress.node = i;
                break;
            }
    replayMission = number;
    replayNext = -1;
    pending = true;
    atRoom = introPending = false;
    GameType = GAME_MISSION;
    return nullptr;
}
const char* replayStage(int number, const Spawn& car) {
    if (!installed() || !mission(number)) return "This Driver 1 stage is unavailable";
    progress = {};
    progress.spawn = car;
    replayNext = -1;
    for (int i = 0; i < int(nodes.size()); ++i)
        if (nodes[i].type == drive && base + scriptIndex(nodes[i].data) == number) progress.node = i;
    replayMission = number;
    pending = true;
    atRoom = introPending = false;
    GameType = GAME_MISSION;
    return nullptr;
}
bool replaying() { return replayMission >= 0; }
bool continueReplay() {
    const int stage = replayNext;
    replayNext = -1;
    if (!replaying() || stage < 0 || progress.node < 0) return false;
    // Play the films between the stages, as the story does.
    for (int i = nodes[progress.node].next; i != stage; i = nodes[i].next)
        if (nodes[i].type == movie && !playMovie(nodes[i].data)) return true;
    progress.node = stage;
    replayMission = base + scriptIndex(nodes[stage].data);
    if (!launchMission(replayMission)) SetState(STATE_INITFRONTEND);
    return true;
}
bool launching() {
    return pending;
}
void preview(int i) {
    if (i == playingChoice) return;
    playingChoice = i;
    QuestPlayPhoneMessage(atRoom && unsigned(i) < unsigned(count) ? choicesAt[i].message : 0);
}
void leave() {
    preview(-1);
    pending = atRoom = false;
}
int choices() {
    return count;
}
const char* choiceTitle(int i) {
    return scripts[scriptIndex(nodes[choicesAt[i].node].data)].title;
}
bool showRoom() {
    return atRoom;
}
const char* choose(int i) {
    if (!atRoom || unsigned(i) >= unsigned(count)) return "Invalid Driver 1 job";
    preview(-1);
    progress.node = choicesAt[i].node;
    atRoom = false;
    pending = true;
    GameType = GAME_MISSION;
    return nullptr;
}
void dispatch() {
    pending = atRoom = false;
    if (replaying()) {
        if (!launchMission(replayMission)) SetState(STATE_INITFRONTEND);
        return;
    }
    if (introPending) {
        introPending = false;
        if (!playMovie(0)) return;
    }
    for (unsigned steps = 0; steps <= nodes.size(); ++steps) {
        const bool garage = progress.node < 0;
        const Node node = garage ? Node{drive, 0, 0, 0} : nodes[progress.node];
        int next = node.next;
        if (node.type == room) {
            count = 0;
            for (const auto& offer : rooms[node.data])
                if (offer.type == 2) choicesAt[count++] = offer;
            if (!count) break;
            atRoom = true;
            if (!writeSave(progress)) QuestStoryError("Could not save Driver 1 progress");
            SetState(STATE_INITFRONTEND);
            return;
        }
        if (node.type == drive) {
            const int number = garage ? interview : base + scriptIndex(node.data);
            if (launchMission(number)) return;
            break;
        }
        switch (node.type) {
        case movie:
            if (!playMovie(node.data)) return;
            break;
        case trigger:
            progress.flags |= 1u << node.data;
            break;
        case ifFlag:
            if (!(progress.flags & (1u << node.data))) next = node.otherwise;
            break;
        case ifOk:
            if (!progress.passed) next = node.otherwise;
            break;
        case quitOnFail:
            if (!progress.passed) {
                SetState(STATE_INITFRONTEND);
                return;
            }
            break;
        case stop:
            if (!writeSave(progress)) QuestStoryError("Could not save Driver 1 progress");
            if (Driver1::Credits::launch()) return;
            QuestStoryError("Undercover complete. Reimport the Driver 1 disc to watch the credits.");
            SetState(STATE_INITFRONTEND);
            return;
        }
        progress.node = next;
    }
    SetState(STATE_INITFRONTEND);
}
Spawn& carriedCar() {
    return progress.spawn;
}
Spawn& carriedTarget() {
    return progress.target;
}
CarCondition& playerCondition() { return progress.playerState; }
CarCondition& targetCondition() { return progress.targetState; }
bool optionalFailure() {
    return mission(gCurrentMissionNumber) && beforeMission.node >= 0 &&
           nodes[nodes[beforeMission.node].next].type == ifOk;
}
bool finish(bool success) {
    if (replaying()) {
        replayNext = success && progress.node >= 0 ? continuationAfter(progress.node) : -1;
        return true;
    }
    if (!success && !optionalFailure()) return true;
    if (!finishedMission) {
        progress.passed = success;
        progress.node = beforeMission.node < 0 ? 0 : nodes[beforeMission.node].next;
        finishedMission = true;
    }
    return writeSave(progress);
}
bool save() {
    return replaying() || writeSave(finishedMission ? progress : beforeMission);
}
void restartMission() {
    progress = beforeMission;
    finishedMission = false;
}
} // namespace Driver1Story
