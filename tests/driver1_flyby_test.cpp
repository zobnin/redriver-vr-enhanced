#include <algorithm>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include "driver2.h"
#include "driver1/runtime/flyby.h"

namespace flyby = Driver1::Flyby;
namespace {
constexpr int points = 7;
int32_t recording[1 + 8 * points]{points};
int length = sizeof(recording);

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void advance(int ticks) {
    for (int i = 0; i < ticks; ++i) flyby::advance();
}
}

int FileExists(char* path) {
    return !std::strcmp(path, "D1PACK1\\FLYBY\\FB1.FB") || !std::strcmp(path, "D1PACK1\\FLYBY\\FB13.FB");
}
int LoadfileSeg(char*, char* dest, int offset, int requested) {
    const int bytes = std::min(length - offset, requested);
    std::memcpy(dest, reinterpret_cast<char*>(recording) + offset, bytes);
    return bytes;
}

int main() {
    const int x[points]{100, 120, 340, 480, 550, 670, 780};
    const int yaw[points]{4000, 4050, 4250, 4400, 4500, 4600, 4700};
    for (int i = 0; i < points; ++i) {
        recording[1 + 4*i] = x[i];
        recording[2 + 4*i] = -100000 - 1111*i;
        recording[2 + 4*(points+i)] = yaw[i];
    }
    VECTOR eye{};
    SVECTOR angle{};
    check(flyby::start(1, 2) && flyby::showingTitle(), "missing title");
    advance(1);
    check(flyby::camera(eye, angle) && eye.vx == 120 && angle.vy == 4050, "title used the driving camera");
    advance(1);
    check(!flyby::showingTitle() && flyby::fadeFromBlack() == 255, "first flyby frame not black");
    check(flyby::camera(eye, angle) && eye.vx == 120 && angle.vy == 4050, "wrong starting point");
    advance(7);
    check(flyby::fadeFromBlack() == 227, "flyby did not fade in");
    check(flyby::camera(eye, angle) && eye.vx == 185 && eye.vy == -101501 && angle.vy == 15,
          "intermediate position or wrapped angle diverged");
    advance(73);
    check(!flyby::fadeFromBlack(), "fade continued beyond the introduction");
    check(flyby::camera(eye, angle) && eye.vx == 670, "wrong endpoint");
    advance(10);
    check(flyby::active() && !flyby::camera(eye, angle), "wrong transition to the driving camera");
    advance(1);
    check(!flyby::active(), "mission still waiting");
    check(flyby::start(13, 0), "missing mission 13 flyby");
    advance(40);
    check(flyby::camera(eye, angle) && eye.vx == 480, "wrong mission 13 endpoint");
    advance(1);
    check(!flyby::camera(eye, angle), "played unused mission 13 segments");
    check(!flyby::fadeFromBlack(), "short flyby darkened the driving camera");
    for (const int title : {0, 60}) {
        check(flyby::start(1, title), "could not restart");
        flyby::skip();
        advance(1);
        check(!flyby::active(), "skip did not release the mission");
    }
    check(!flyby::start(2, 60) && !flyby::active(), "missing track blocked the mission");
    --length;
    check(!flyby::start(1, 60) && !flyby::active(), "accepted truncated track");
}
