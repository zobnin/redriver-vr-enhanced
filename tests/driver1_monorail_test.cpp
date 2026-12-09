#include <cmath>
#include <stdexcept>
#include "driver2.h"
#include "driver1/runtime/monorail.h"
#include "rigid_render_pose.h"

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int yawChange(int a, int b) {
    return std::abs(((a - b + 6144) % 4096) - 2048);
}
}

int main() {
    Driver1::MonorailPath path;
    const XYPAIR track[]{{0, 0}, {0, 5000}, {7000, 5000}, {7000, 5000}, {7000, 1000}};
    check(path.build(track, 5) && path.length() == 16000, "waypoint clock changed");
    const auto middle = path.sample(5000, false);
    check(middle.x == 366 && middle.z == 4634 && middle.heading == 512, "first bend misses the rail");
    const auto next = path.sample(12000, false);
    check(next.x == 6634 && next.z == 4634 && next.heading == 1536, "opposite rail orientation");
    const auto end = path.sample(20000, false);
    check(end.x == 7000 && end.z == 1000, "mission train overshoots its stop");

    // At 72 Hz a 30 Hz train must move even on frames without a simulation tick.
    auto tickPose = [&](int tick) {
        const auto sample = path.sample(tick * 160.0, false);
        return RigidRenderPose{{sample.x, 0, sample.z}, sample.heading};
    };
    auto last = tickPose(0);
    for (int frame = 1; frame <= 240; ++frame) {
        const int tick = frame * 30 / 72;
        const float fraction = (frame * 30 % 72) / 72.f;
        const auto p = InterpolateRigidPose(tickPose(tick), tickPose(tick + 1), fraction);
        const double step = std::hypot(p.position.vx - last.position.vx, p.position.vz - last.position.vz);
        check(step >= 44 && step <= 68 && yawChange(p.heading, last.heading) <= 36,
              "mission train stalls or snaps between presented frames");
        last = p;
    }

    const RigidRenderPose before{{0, 0, 0}, 4080, -12, 12}, after{{100, -20, 80}, 16, 4, -4};
    const auto halfway = InterpolateRigidPose(before, after, .5f);
    check(halfway.position.vx == 50 && halfway.position.vy == -10 && halfway.position.vz == 40 &&
          (halfway.heading & 4095) == 0 && halfway.pitch == -4 && halfway.roll == 4,
          "pose does not blend through the angle seam");
    const RigidRenderPose relocated{{0, 0, 10000}, 1024};
    const auto reset = InterpolateRigidPose(before, relocated, .5f);
    check(reset.position.vz == relocated.position.vz && reset.heading == relocated.heading, "train sweeps across a route reset");

    const RigidRenderPose doorClosed{{600, 20, 300}, 1024}, doorOpening{{600, 20, 300}, 984};
    const auto door = InterpolateRigidPose(doorClosed, doorOpening, .25f);
    check(door.position.vx == 600 && door.position.vy == 20 && door.position.vz == 300 &&
          door.heading == 1014, "hinged door moves its pivot or snaps to the next tick");

    for (int distance = 0; distance <= 16000; distance += 17) {
        const auto out = path.sample(distance, true);
        const auto back = path.sample(32000 - distance, true);
        check(out.x == back.x && out.z == back.z && out.heading == back.heading, "body flipped on return");
    }
    check(path.sample(16020, true).z - end.z <= 1, "shuttle reversed at full speed");
    check(path.build(track, 1) == false && path.length() == 0, "invalid route reused after reset");
}
