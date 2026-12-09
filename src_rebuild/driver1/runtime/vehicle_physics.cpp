#include "driver2.h"
#include "vehicle_physics.h"
#include "C/debris.h"
#include "C/dr2roads.h"
#include "C/gamesnd.h"
#include "C/handling.h"
#include "C/mission.h"
#include "C/wheelforces.h"
#ifdef REDRIVER2_ENHANCED
#include "surface.h"
#endif
#include <algorithm>

namespace Driver1 {
static bool lightPoliceHull(const CAR_DATA& car, const CAR_DATA& other) {
    return handlingType[car.hndType].fourWheelDrive && !handlingType[other.hndType].fourWheelDrive &&
           other.controlType != CONTROL_TYPE_PLAYER;
}

OrientedBox collisionBox(const CAR_DATA& car, const CAR_DATA& other) {
    const bool policeHull = lightPoliceHull(car, other);
    const MATRIX& pose = car.hd.where;
    OrientedBox box{};
    box.location = {pose.t[0], pose.t[1], pose.t[2]};
    box.length[0] = policeHull ? 162 : 186;
    box.length[1] = 90;
    box.length[2] = policeHull ? 468 : 520;
    for (int axis = 0; axis < 3; ++axis) {
        const int len = box.length[axis];
        box.radii[axis] = {short(FIXEDH(len * pose.m[0][axis])), short(FIXEDH(len * pose.m[1][axis])),
                           short(FIXEDH(len * pose.m[2][axis]))};
    }
    return box;
}

// The PS1 replay car keeps the recorded velocity when it hits another car.
// The other body still receives the full impulse and the mission counts the hit.
void applyCarImpact(RigidBodyState& delta, const CAR_DATA& car, const CAR_DATA& other, const int* lever,
                    const int* normal, int strike, int sign) {
    if (car.controlType == CONTROL_TYPE_LEAD_AI) return;
    int impulse[3];
    const bool lightCop = lightPoliceHull(car, other);
    for (int a = 0; a < 3; ++a) {
        int v = ((strike >> 3) * (normal[a] >> 3)) >> 6;
        if (lightCop) v = v * (7 - gCopDifficultyLevel) / 8;
        impulse[a] = sign * v;
        delta.n.linearVelocity[a] += impulse[a];
    }
    for (int a = 0; a < 3; ++a) {
        const int b = (a + 1) % 3, c = (a + 2) % 3;
        delta.n.angularVelocity[a] += 55 * FIXEDH(lever[b] * impulse[c] - lever[c] * impulse[b]);
    }
}

// The converted plane still provides D2 effect and event metadata. Water uses
// the port's drowning logic, including sea cells inferred from visible water.
int findSurface(VECTOR* pos, int* normal, VECTOR* out, sdPlane** plane) {
    FindSurfaceD2(pos, (VECTOR*)normal, out, plane);
#ifdef REDRIVER2_ENHANCED
    if (!*plane || ((*plane)->surface != SURF_WATER && (*plane)->surface != SURF_DEEPWATER &&
                    unsigned((*plane)->surface - 16) >= 16))
        return Driver1::groundContact(pos->vx, pos->vz, normal, out->vy);
#endif
    return 0;
}

// Driver 1 resolves every penetrating chassis point against the road before
// applying the deepest vertical displacement and stepping the four springs.
static int bodyContact(CAR_DATA& car, const int* linear, const int* angular, const int* arm, const int* normal) {
    int velocity[3], reaction[3];
    const int limits[3] = {1440 * ONE, 8640 * ONE, 1440 * ONE};
    GetContactVelocity(linear, angular, arm, velocity);
    const int projection = FIXEDH(arm[0] * normal[0] + arm[1] * normal[1] + arm[2] * normal[2]);
    const int inertia =
        4096 + FIXEDH(110 * (arm[0] * arm[0] + arm[1] * arm[1] + arm[2] * arm[2] - projection * projection));
    const int impact = FIXEDH(int64_t(velocity[0]) * normal[0] + int64_t(velocity[1]) * normal[1] +
                              int64_t(velocity[2]) * normal[2]);
    const int impulse = inertia > 0 ? -2048 * (impact / inertia) : 0;
    for (int i = 0; i < 3; ++i) {
        int loss = MAX(-limits[i], MIN(limits[i], velocity[i] * 96));
        reaction[i] = FIXEDH(int64_t(impulse) * normal[i] - loss);
        car.hd.acc[i] += reaction[i];
    }
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        car.hd.aacc[i] += FIXEDH(arm[j] * reaction[k]) - FIXEDH(arm[k] * reaction[j]);
    }
    return impulse;
}

bool resolveBodyContacts(CAR_DATA& car, const int* velocity, const int* angularVelocity) {
    int lift = 0;
    const int points = car.hd.where.m[1][1] > 2048 ? 4 : 12;
    for (int i = points - 1; i >= 0; --i) {
        VECTOR point, contact, normal;
        sdPlane* plane;
        gte_ldv0(&car.ap.carCos->cPoints[i]);
        gte_rtv0tr();
        gte_stlvnl(&point);
        const int friction = findSurface(&point, &normal.vx, &contact, &plane);
        if (!friction && plane && plane->surface == SURF_GRASS)
            contact.vy += (RSIN((contact.vx + contact.vz) * 2) >> 8) / 3;
        const int depth = contact.vy - point.vy;
        if (depth <= 0) continue;
        lift = std::max(lift, depth);
        const int lever[] = {point.vx - car.hd.where.t[0], point.vy - car.hd.where.t[1],
                             point.vz - car.hd.where.t[2]};
        const int impact = bodyContact(car, velocity, angularVelocity, lever, &normal.vx);
        if (impact > 20000 && plane && plane->surface != SURF_DEEPWATER) {
            VECTOR direction{0, gNight ? 50 : 40, 0};
            if (gNight)
                Setup_Sparks(&contact, &direction, 15, 1);
            else
                Setup_Debris(&contact, &direction, 10, 0);
            if (impact > 30000 &&
                (car.controlType == CONTROL_TYPE_PLAYER || car.controlType == CONTROL_TYPE_LEAD_AI))
                CollisionSound(GetPlayerId(&car), &car, impact / 48, 0);
        }
    }
    if (lift) {
        car.hd.where.t[1] += lift;
        car.st.n.fposition[1] += lift * 16;
        gte_SetTransMatrix(&car.hd.where);
        if (lift > 120) car.st.n.linearVelocity[1] = 0;
    }
    return lift != 0;
}
} // namespace Driver1
