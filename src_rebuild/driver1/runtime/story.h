#pragma once
#include "Game/dr2types.h"
#include <vector>

namespace Driver1Story {
constexpr int base = 1200, interview = base + 117, presidentsRun = base + 43;
inline bool blackPursuerSlot(int mission, int slot) {
    return mission == presidentsRun && slot == SPECIAL_CAR_SLOT;
}
inline bool mission(int number) {
    return number == interview || unsigned(number - base) < 56;
}
inline int discMissionId(int number) {
    const int index = number - base;
    return number == interview ? 174 : index < 44 ? index + 1 : index + 9;
}
struct Record {
    int op;
    const int* args;
    const char* text;
};
struct Script {
    std::vector<Record> records;
    const char* title = nullptr;
    int city = -1, x = 0, z = 0, heading = 0;
    int time = TIME_DAY, weather = WEATHER_NONE, playerCar = -1;
    int chaseCar = -1, chaseColour = 0;
    bool hasStart = false, resumeCar = false;
};
struct Spawn {
    int valid, x, z, heading, model, colour;
};
bool installed();
enum class Checkpoint { none, active, complete };
Checkpoint checkpoint();
const char* start(bool resume);
const char* replay(int number);
// Testing aid: replays any story script, including a later stage, from a given car.
const char* replayStage(int number, const Spawn& car);
bool replaying();
// After a replayed stage: plays the films and launches the job's next stage, if it has one.
bool continueReplay();
const char* choose(int index);
int choices();
const char* choiceTitle(int index);
bool showRoom();
void preview(int choice);
void leave();
bool launching();
void dispatch();
bool save();
bool finish(bool success);
bool optionalFailure();
void clearMission();
bool load(int number);
bool initChase();
void initGarageDoor();
int policeModelSlot();
bool step();
void resetTimer();
bool depleteChaseTarget();
// A car the script still tracks. Traffic and police housekeeping must leave it in the world.
bool protectedCar(int slot);
// The slot is about to hold a different car.
void forgetCar(int slot);
bool nearRoadblockDestination(int x, int z, int footprint);
const char* title();
const char* failureText();
const Script* script(int number);
Spawn& carriedCar();
Spawn& carriedTarget();
struct CarCondition {
    short panels[6]{};
    short damage = 0, felony = 0;
    int clock = 0;
};
CarCondition& playerCondition();
CarCondition& targetCondition();
bool sceneCameraActive();
bool sceneCamera(VECTOR& eye, SVECTOR& direction);
int loadSpeechBank(int number);
bool scenePed(const PEDESTRIAN* ped);
void taxiPedJump();
void forgetPed(PEDESTRIAN* ped);
void restartMission();
void controlLead(CAR_DATA* car);
void resetEvent(int number);
void activateEventMarker(int slot);
void stepEvent();
void captureEventStep();
void prepareEventFrame(float fraction);
void startEvent();
bool eventFinished();
bool eventTargetPosition(const MS_TARGET* target, VECTOR& position);
// The mission's helicopter or boat, for a scene camera that follows it.
bool eventPosition(VECTOR& position);
void drawEvent();
} // namespace Driver1Story
