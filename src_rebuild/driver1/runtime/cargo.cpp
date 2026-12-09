#include "driver2.h"
#include "cargo.h"
#include "C/camera.h"
#include "C/convert.h"
#include "C/debris.h"
#include "C/draw.h"
#include "C/job_fx.h"
#include "C/models.h"
#include "scenery.h"
#include <algorithm>
#include <cmath>

namespace Driver1Story {
namespace {
struct PickupCargo {
    bool active = false;
    int model = -1, damage = 0;
    float x = 20, y = 0, z = 300, vx = 0, vy = 0, vz = 0;
    int previous[3]{};
} crate;

VECTOR position(const CAR_DATA& car) {
    // The pickup's detailed mesh puts the load floor at local Y=25.
    SVECTOR offset{short(crate.x), short(crate.y + 25), short(crate.z)};
    VECTOR p;
    MATRIX rotation = car.hd.drawCarMat;
    ApplyMatrix(&rotation, &offset, &p);
    p.vx += car.hd.where.t[0];
    p.vy -= car.hd.where.t[1];
    p.vz += car.hd.where.t[2];
    return p;
}

void slide(float& pos, float& speed, float acceleration, float min, float max) {
    const float next = speed + acceleration / 4500.f;
    speed = speed * next < 0 ? 0 : next;
    pos += speed;
    if (pos < min || pos > max) {
        crate.damage += 5 * int(std::abs(speed));
        pos = std::clamp(pos, min, max);
        speed = 0;
    }
}
} // namespace

void resetCargo() {
    crate = {};
}

void loadCargo(const CAR_DATA& car) {
    resetCargo();
    crate.active = true;
    crate.model = FindModelIdxWithName("CRATE");
    std::copy_n(car.st.n.linearVelocity, 3, crate.previous);
}

bool stepCargo(const CAR_DATA& car) {
    if (!crate.active) return true;
    const auto& v = car.st.n.linearVelocity;
    const float dx = v[0] - crate.previous[0], dy = v[1] - crate.previous[1], dz = v[2] - crate.previous[2];
    std::copy_n(v, 3, crate.previous);
    const float cs = RCOS(car.hd.direction) / 4096.f, sn = RSIN(car.hd.direction) / 4096.f;
    float ax = dx * cs - dz * sn, az = dx * sn + dz * cs;
    const float speed = std::hypot(crate.vx, crate.vz);
    if (speed > 0) {
        ax -= crate.vx * 7500.f / speed;
        az -= crate.vz * 7500.f / speed;
    } else {
        const float acceleration = std::hypot(ax, az);
        const float slip = acceleration > 7500 ? 1.f - 7500.f / acceleration : 0.f;
        ax *= slip;
        az *= slip;
    }
    if (ax + az > 3000) ++crate.damage;
    const int rearDent = (car.ap.damage[3] + car.ap.damage[4]) >> 6;
    slide(crate.x, crate.vx, ax, -50, 45);
    slide(crate.z, crate.vz, az, 230, std::max(230, 390 - rearDent));
    crate.vy += (crate.y < 0 ? 3000.f : std::min(0.f, dy + 3000.f)) / 800.f;
    crate.y += crate.vy;
    if (crate.y >= 0) crate.y = crate.vy = 0;
    VECTOR p = position(car);
    if ((crate.damage >> 6) >= 80 || car.hd.where.m[1][1] < 2896) {
        crate.active = false;
        AddExplosion(p, HEY_MOMMA);
        return false;
    }
    const int damage = crate.damage >> 6;
    if (damage > 40 && (damage >= 70 || (damage >= 55 && (CameraCnt & 2)) || (CameraCnt & 6) == 6)) {
        VECTOR drift{};
        Setup_Smoke(&p, 100, 500, SMOKE_BLACK, car.hd.speed, &drift, 0);
    }
    return true;
}

void drawCargo(const CAR_DATA& car) {
    if (!crate.active || crate.model < 0) return;
    auto* model = modelpointers[crate.model];
    if (!model || !model->num_vertices) return;
    const VECTOR p = position(car);
    const VECTOR_NOPAD centre{p.vx, p.vy, p.vz};
    if (!QuestEyeSphereInView(centre, model->bounding_sphere)) return;
    MATRIX transform;
    MATRIX rotation = car.hd.drawCarMat;
    // The 500-unit street crate is also used as the smaller cargo in the
    // open bed. In the PS1 rear view it spans about two fifths of the bed.
    for (auto& row : rotation.m)
        for (auto& axis : row)
            axis /= 3;
    MulMatrix0(&inv_camera_matrix, &rotation, &transform);
    gte_SetRotMatrix(&transform);
    QuestTranslateScenery(centre);
    QuestDrawRigidMesh(model, combointensity);
}
} // namespace Driver1Story
