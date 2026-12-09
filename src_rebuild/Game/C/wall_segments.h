#pragma once

struct WallContact {
    BUILDING_BOX box;
    CELL_OBJECT* object;
    int flags;
    bool joinable;
};
constexpr int maxWallContacts = 60;

// Join only end-to-end wall sections with matching orientation, elevation and thickness.
// BUILDING_BOX.xsize lies along its first SAT axis (sin(theta), cos(theta)).
inline bool JoinWallSegments(BUILDING_BOX& wall, const BUILDING_BOX& next) {
    constexpr int tolerance = 12;
    if (((wall.theta - next.theta) & 1023) || ABS(wall.pos.vy - next.pos.vy) > tolerance ||
        ABS(wall.height - next.height) > tolerance) return false;

    const bool firstAxis = wall.xsize >= wall.zsize;
    const bool swapAxes = ((wall.theta - next.theta) & 1024) != 0;
    const int half = firstAxis ? wall.xsize : wall.zsize;
    const int width = firstAxis ? wall.zsize : wall.xsize;
    const int otherHalf = firstAxis != swapAxes ? next.xsize : next.zsize;
    const int otherWidth = firstAxis != swapAxes ? next.zsize : next.xsize;
    if (half < 2*width || otherHalf < 2*otherWidth || ABS(width - otherWidth) > tolerance) return false;

    const int yaw = wall.theta + (firstAxis ? 0 : 1024);
    const int tx = RSIN(yaw), tz = RCOS(yaw);
    const int dx = next.pos.vx - wall.pos.vx, dz = next.pos.vz - wall.pos.vz;
    const int across = FIXEDH(int64_t(dx)*tz - int64_t(dz)*tx);
    const int along = FIXEDH(int64_t(dx)*tx + int64_t(dz)*tz);
    if (ABS(across) > tolerance || ABS(ABS(along) - (half + otherHalf)) > tolerance) return false;
    const int left = MIN(-half, along - otherHalf), right = MAX(half, along + otherHalf);
    const int middle = (left + right) / 2;
    wall.pos.vx += FIXEDH(int64_t(middle)*tx);
    wall.pos.vz += FIXEDH(int64_t(middle)*tz);
    (firstAxis ? wall.xsize : wall.zsize) = (right-left+1)/2;
    return true;
}

// Keep the earliest contact at its original position in the solver. Joining one
// neighbour may make a previously disconnected section reachable from this end.
inline void JoinAdjacentWalls(WallContact* walls, int count) {
    for (int i = 0; i < count; ++i) {
        auto& first = walls[i];
        if (!first.joinable || !first.box.xsize) continue;
        for (int j = i + 1; j < count; ++j) {
            auto& other = walls[j];
            if (!other.joinable || !other.box.xsize || first.flags != other.flags) continue;
            if (JoinWallSegments(first.box, other.box)) {
                other.box.xsize = 0;
                j = i;
            }
        }
    }
}
