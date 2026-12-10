#pragma once
#include <algorithm>
#include <cmath>

// Simulation lifetimes, interpolated once per headset frame. 255 is fully visible.
namespace QuestAppearance {
// Civilians and pedestrians are retired here. Busy streets admits them farther out, so they leave later, still
// inside the streamed map.
inline int pedestrianRange(bool busyStreets) { return busyStreets ? 24576 : 20496; }
inline int trafficRange(bool busyStreets) { return busyStreets ? 26000 : 24000; }
inline float ease(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t*t*(3.f-2.f*t);
}
inline unsigned char opacity(float unit) { return static_cast<unsigned char>(std::lround(255.f * ease(unit))); }
inline float entrance(float age) { return age / 19.f; } // 0.63 s at 30 Hz
constexpr int nearSpawnRadius = 40 * 256;
int spawnFrame(int x, int z);
inline float spawnEntrance(int born, float clock) { return born < 0 ? 1.f : entrance(clock - born); }
inline float inside(float distance, float edge, float band) { return (edge-distance)/band; }

extern unsigned char drawing;
class Draw {
public:
    explicit Draw(unsigned char opacity) : previous(drawing) { drawing = opacity; }
    ~Draw() { drawing = previous; }
    Draw(const Draw&) = delete;
    Draw& operator=(const Draw&) = delete;
private:
    unsigned char previous;
};
void resetCars();
void createdCar(int id);
void beginFrame(float fraction);
unsigned char car(int id);
}
