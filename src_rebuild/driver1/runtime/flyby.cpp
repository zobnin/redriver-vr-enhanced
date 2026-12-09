#include "driver2.h"
#include "flyby.h"
#include "C/system.h"
#include <array>
#include <cstdio>
#include <cstdint>

namespace Driver1::Flyby {
namespace {
constexpr int ticksPerSegment = 20;
constexpr int maxPoints = 32;
// The count is followed by the positions, then the unwrapped Euler angles.
using Point = std::array<int32_t, 4>;
struct Recording {
    int32_t count;
    Point points[2 * maxPoints];
} recording;
static_assert(sizeof(Recording) == 4 + 32 * maxPoints);
int tick = -1, lastTick;
bool skipped;

// PS1 0x6d348 truncates each Catmull-Rom coefficient before the dot product.
std::array<int, 4> weights(int t) {
    constexpr int d = ticksPerSegment;
    const int square = t * t, cube = square * t;
    return {(-cube + 2*square*d - t*d*d) / d, (3*cube - 5*square*d + 2*d*d*d) / d,
            (-3*cube + 4*square*d + t*d*d) / d, (cube - square*d) / d};
}
int sample(const Point* points, int axis, const std::array<int, 4>& w) {
    int64_t sum = 0;
    for (int i = 0; i < 4; ++i) sum += int64_t(w[i]) * points[i][axis];
    return int((sum >> 1) / (ticksPerSegment * ticksPerSegment));
}
}

bool start(int id, int titleTicks) {
    reset();
    if (id < 1 || id > 44) return false;
    char path[48];
    snprintf(path, sizeof(path), "D1PACK1\\FLYBY\\FB%d.FB", id);
    if (!FileExists(path)) return false;
    const int bytes = LoadfileSeg(path, reinterpret_cast<char*>(&recording), 0, sizeof(recording));
    const int count = recording.count;
    if (bytes < 4 || count < 4 || count > maxPoints || bytes != 4 + 32 * count) return false;
    // The retail loader cuts the two unused final points from mission 13.
    const int segments = count - 3 - (id == 13 ? 2 : 0);
    if (segments <= 0) return false;
    lastTick = segments * ticksPerSegment;
    tick = -titleTicks;
    return true;
}
bool active() { return lastTick > 0; }
bool skipping() { return active() && skipped; }
bool cameraActive() { return active() && tick <= lastTick; }
bool showingTitle() { return active() && tick < 0; }
int fadeFromBlack() {
    return active() && tick >= 0 && tick <= lastTick && tick < 64 ? 255 - 4 * tick : 0;
}
bool camera(VECTOR& eye, SVECTOR& angles) {
    if (!cameraActive()) return false;
    // The title card covers the first pose while the map streams around it.
    const int frame = tick < 0 ? 0 : tick;
    // At a knot the last frame of the preceding segment is still valid.
    const int segment = frame ? (frame - 1) / ticksPerSegment : 0;
    const auto w = weights(frame - segment * ticksPerSegment);
    const Point* position = recording.points + segment;
    const Point* rotation = position + recording.count;
    eye = {sample(position, 0, w), sample(position, 1, w), sample(position, 2, w)};
    angles = {short(sample(rotation, 0, w) & 4095), short(sample(rotation, 1, w) & 4095),
              short(sample(rotation, 2, w) & 4095)};
    return true;
}
void advance() {
    if (!active()) return;
    // The original returns to the driving camera for ten ticks before releasing the script.
    if (skipped || ++tick > lastTick + 10) reset();
}
void skip() { skipped = true; }
void reset() {
    lastTick = 0;
    tick = -1;
    skipped = false;
}
}
