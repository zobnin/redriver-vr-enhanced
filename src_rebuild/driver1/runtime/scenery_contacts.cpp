#include "driver2.h"
#include "scenery_contacts.h"
#include "driver1/cities.h"
#include "C/bcollide.h"
#include "C/dr2roads.h"
#include "C/mission.h"
#include "C/wall_segments.h"

namespace Driver1 {
// The PS1 resolves adjacent wall sections as a single box on the side facing
// the car. Hitting each section independently gives a second angular impulse.
static void alignBox(BUILDING_BOX& b) {
    if (!(b.theta & 1024)) {
        const int half = b.xsize;
        b.xsize = b.zsize;
        b.zsize = half;
        b.theta = 1024;
    }
}

static bool facesMeet(int car, int a, int aw, int b, int bw, int otherDistance, int otherWidth) {
    const int sign = car > a ? 1 : -1;
    return (car > a) == (car > b) && ABS(a - b + sign * (aw - bw)) < 50 && ABS(otherDistance) < otherWidth + 50;
}

static bool mergeWalls(const CAR_DATA& car, BUILDING_BOX& a, BUILDING_BOX& b) {
    if ((a.theta | b.theta) & 1023) return false;
    if (ABS(car.hd.where.t[1] + a.pos.vy) > a.height / 2 || ABS(car.hd.where.t[1] + b.pos.vy) > b.height / 2)
        return false;
    alignBox(a);
    alignBox(b);
    if (!facesMeet(car.hd.where.t[0], a.pos.vx, a.xsize, b.pos.vx, b.xsize, a.pos.vz - b.pos.vz,
                   a.zsize + b.zsize) &&
        !facesMeet(car.hd.where.t[2], a.pos.vz, a.zsize, b.pos.vz, b.zsize, a.pos.vx - b.pos.vx,
                   a.xsize + b.xsize))
        return false;
    const int xmin = MIN(a.pos.vx - a.xsize, b.pos.vx - b.xsize);
    const int xmax = MAX(a.pos.vx + a.xsize, b.pos.vx + b.xsize);
    const int zmin = MIN(a.pos.vz - a.zsize, b.pos.vz - b.zsize);
    const int zmax = MAX(a.pos.vz + a.zsize, b.pos.vz + b.zsize);
    const int ymin = MIN(a.pos.vy - a.height / 2, b.pos.vy - b.height / 2);
    const int ymax = MAX(a.pos.vy + a.height / 2, b.pos.vy + b.height / 2);
    a.pos.vx = (xmin + xmax) / 2;
    a.pos.vy = (ymin + ymax) / 2;
    a.pos.vz = (zmin + zmax) / 2;
    a.xsize = (xmax - xmin) / 2;
    a.zsize = (zmax - zmin) / 2;
    a.height = ymax - ymin;
    b.xsize = 0;
    return true;
}

void resolveWalls(CAR_DATA& car, WallContact* walls, int count) {
    for (int i = 0; i < count; ++i) {
        if (!walls[i].box.xsize) continue;
        for (int j = i + 1; j < count; ++j)
            if (walls[j].box.xsize && mergeWalls(car, walls[j].box, walls[i].box)) break;
    }
    for (int i = 0; i < count; ++i)
        if (walls[i].box.xsize && CarBuildingCollision(&car, &walls[i].box, walls[i].object, 0))
            car.ap.needsDenting = 1;
}

void positionSceneryBox(BUILDING_BOX& box, const CAR_DATA& car, const CELL_OBJECT& object,
                        const COLLISION_PACKET& packet, int offsetX, int offsetZ) {
    // Boxes use signed division. Cylinder centres use the GTE arithmetic shift.
    const bool cylinder = packet.type == COLLISION_CYLINDER;
    box.pos.vx = object.pos.vx + (cylinder ? offsetX >> 12 : offsetX / ONE);
    box.pos.vz = object.pos.vz + (cylinder ? offsetZ >> 12 : offsetZ / ONE);
    box.theta = (object.yang + (cylinder ? 0 : packet.yang)) * 64 & 4095;
    if (cylinder) box.xsize = box.zsize = packet.xsize / 2;
    if (GameLevel == CITY_MIAMI || !(packet.flags & roadBarrierFlag) || !car.ap.carCos ||
        car.controlType == CONTROL_TYPE_CAMERACOLLIDER || car.controlType == CONTROL_TYPE_TANNERCOLLIDER) return;
    VECTOR here{car.hd.where.t[0], car.hd.where.t[1], car.hd.where.t[2]};
    const int top = -box.pos.vy + box.height / 2;
    if (here.vy > top && MapHeight(&here) <= top + 64) {
        const int rise = here.vy - top + car.ap.carCos->colBox.vy;
        box.pos.vy -= rise;
        box.height += 2 * rise;
    }
}
} // namespace Driver1
