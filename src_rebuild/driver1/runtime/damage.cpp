#include "driver2.h"
#include "damage.h"
#include "C/bcollide.h"
#include "C/mission.h"
#include "C/wheelforces.h"
#include <algorithm>

namespace Driver1 {
static bool policeCar(const CAR_DATA& car) {
    return car.controlType == CONTROL_TYPE_PURSUER_AI ||
           (car.controlType == CONTROL_TYPE_CIV_AI && (car.controlFlags & CONTROL_FLAG_COP));
}

int scaleDamage(const CAR_DATA& car, int damage) {
    if (car.controlType == CONTROL_TYPE_PLAYER)
        damage = int(FIXEDH(int64_t(damage) * gPlayerDamageFactor));
    if (handlingType[car.hndType].fourWheelDrive) {
        if (gCopDifficultyLevel == 1) return damage * 12 / 16;
        if (gCopDifficultyLevel == 2) return damage * 7 / 16;
    }
    return damage;
}

// US PS1 DamageCar3D, 0x3f998. The replay car always uses the NPC impact
// curve. Only contact with Tanner adds to its mission damage counter.
bool damageFromCar(CAR_DATA& car, const int* lever, int impact, const CAR_DATA& other) {
    if (impact < 4096) return false;
    const auto& m = car.hd.where.m;
    const int nose = FIXEDH(m[0][2]*lever[0] + m[1][2]*lever[1] + m[2][2]*lever[2]);
    const int door = FIXEDH(m[0][0]*lever[0] + m[1][0]*lever[1] + m[2][0]*lever[2]);
    const bool player = car.controlType == CONTROL_TYPE_PLAYER;
    const int damage = player ? std::min(1143, (impact / 350 + 512) * 3 / 8)
                              : (impact / 400 + 1024) * 7 / 8;
    const bool cosmeticOnly = car.controlType == CONTROL_TYPE_LEAD_AI ? other.controlType != CONTROL_TYPE_PLAYER
                                                                      : policeCar(car) && policeCar(other);
    ApplyDamage(&car, CarDamageRegion(nose, door, 260), damage, cosmeticOnly);
    return true;
}

bool damageFromWall(CAR_DATA& car, const CDATA2D& box, const CRET2D& contact, int impact) {
    if (impact <= 0 || car.hd.speed < 10 || car.controlType == CONTROL_TYPE_LEAD_AI) return false;
    const int dx = contact.hit.vx - box.x.vx, dz = contact.hit.vz - box.x.vz;
    const int nose = FIXEDH(box.axis[0].vx * dx + box.axis[0].vz * dz);
    const int door = FIXEDH(box.axis[1].vx * dx + box.axis[1].vz * dz);
    const int region = CarDamageRegion(nose, door, 260);
    const int damage = std::min(2048, impact / 300);
    ApplyDamage(&car, region, damage - (damage * car.ap.damage[region] >> 13), false);
    return damage != 0;
}
}
