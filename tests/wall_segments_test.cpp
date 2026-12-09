#include "driver2.h"
#include "gte/rcossin_tbl.h"
#include "C/wall_segments.h"
#include <cstdio>
#include <utility>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d, yaw %d: %s\n", __LINE__, yaw, #expr); return 1; } } while (false)

static BUILDING_BOX panel(int yaw, int along, int across = 0) {
    BUILDING_BOX box{};
    box.pos.vx = 300000 + FIXEDH(along * RSIN(yaw) + across * RCOS(yaw));
    box.pos.vz = -200000 + FIXEDH(along * RCOS(yaw) - across * RSIN(yaw));
    box.theta = yaw;
    box.height = 1000;
    box.xsize = 500;
    box.zsize = 60;
    return box;
}

int main() {
    for (int yaw = 0; yaw < 4096; yaw += 64) {
        for (int turn = 0; turn < 4096; turn += 1024) {
            auto a = panel(yaw, 0), b = panel(yaw, -1000);
            b.theta += turn;
            if (turn & 1024) std::swap(b.xsize, b.zsize);
            CHECK(JoinWallSegments(a, b));
            const auto middle = panel(yaw, -500);
            CHECK(ABS(a.xsize - 1000) <= 1 && a.zsize == 60);
            CHECK(ABS(a.pos.vx - middle.pos.vx) <= 1 && ABS(a.pos.vz - middle.pos.vz) <= 1);
        }
        auto a = panel(yaw, 0), next = panel(yaw, 1000);
        CHECK(!JoinWallSegments(a, panel(yaw, 1040)));
        CHECK(!JoinWallSegments(a, panel(yaw, 1000, 30)));
        next.pos.vy += 100;
        CHECK(!JoinWallSegments(a, next));
        next = panel(yaw, 1000);
        next.theta += 1024;
        CHECK(!JoinWallSegments(a, next));

        WallContact blocks[] = {{panel(yaw, 0), nullptr, 0, true}, {panel(yaw, 2000), nullptr, 0, true},
                                {panel(yaw, 3000), nullptr, 1, true}, {panel(yaw, 1000), nullptr, 0, true},
                                {panel(yaw, -1000), nullptr, 0, false}};
        JoinAdjacentWalls(blocks, 5);
        CHECK(ABS(blocks[0].box.xsize - 1500) <= 2 && blocks[1].box.xsize == 0 && blocks[3].box.xsize == 0);
        CHECK(blocks[2].box.xsize == 500 && blocks[4].box.xsize == 500);
    }
}
