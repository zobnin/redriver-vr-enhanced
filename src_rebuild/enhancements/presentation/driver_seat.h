#pragma once
#include <algorithm>
#include "driver2.h"

struct DriveView;
struct QuestEyePoint;

namespace DriverSeat {
// A stretched limousine still has passenger-car windows.
inline bool tallCabin(float bodyLength, float glassHeight, float metre) {
    return bodyLength > 6.f * metre && glassHeight > .9f * metre;
}

struct SeatFit {
    float advance, wheelReach;
};

inline SeatFit fitSeat(float setback, float reach, float metre) {
    // Keep clearance behind the windscreen header and stop sliding the seat
    // forward when the wheel is 40 cm away. Extend the column in longer cars.
    const float advance = std::min({.08f * metre, .5f * setback, std::max(0.f, reach - .40f * metre)});
    return {advance, std::min(reach - advance, .42f * metre)};
}

// Cleared on each player camera update, including cuts to a scripted camera.
extern CAR_DATA* subject;
extern int lookYaw;
void prepare(int slot, MODEL& model, const CAR_MODEL& body, const unsigned char* polygons);
bool available(const CAR_DATA& car);
VECTOR eye(const CAR_DATA& car);
void placeMirrorCamera(const CAR_DATA& car);
void stepSteering(bool firstTick);
void stepRain(const CAR_DATA* car, int intensity, bool firstTick);
bool sheltersRain(const CAR_DATA& car, const QuestEyePoint& head, const QuestEyePoint& tail);
// Prepare this eye's cabin transform and report whether either mirror is visible.
bool inCabin(const CAR_DATA& car, const VECTOR& eye);
bool placeEye(const CAR_DATA& car, float yaw, const DriveView& tracking, bool flying);
void draw(CAR_DATA& car, float fraction);
bool hasSilhouette();
void drawSilhouette();
void drawWindscreen();
}
