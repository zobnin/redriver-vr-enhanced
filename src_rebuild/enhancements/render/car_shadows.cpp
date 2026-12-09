#include <algorithm>
#include <cmath>
#include "city_gpu.h"
#include "driver2.h"
#include "actor_appearance.h"
#include "C/cars.h"
#include "C/mission.h"
#include "C/glaunch.h"
#include "scenery.h"

namespace {
std::array<bool, MAX_CARS> included;
std::vector<ShadowPoint> triangles;

void appendCar(const CAR_DATA& car, const MODEL& source, const CAR_MODEL& body, const SVECTOR* vertices,
               bool separateWheels) {
    const auto& cosmetics = *car.ap.carCos;
    const auto& cog = cosmetics.cog;
    const auto& m = car.hd.drawCarMat.m;
    const float owner = car.id + 1 + (255-QuestAppearance::car(car.id))/512.f;
    auto world = [&](float x, float y, float z) -> ShadowPoint {
        auto dot = [&](int i) { return (m[i][0]*x + m[i][1]*y + m[i][2]*z) / ONE; };
        return {car.hd.where.t[0]+dot(0), -car.hd.where.t[1]+dot(1), car.hd.where.t[2]+dot(2), owner};
    };
    const float scale = ActiveCheats.cheat13 ? .5f : 1.f;
    std::array<ShadowPoint, MAX_DENTING_VERTS> points;
    const int count = std::min<int>(source.num_vertices, points.size());
    for (int i = 0; i < count; ++i) {
        const auto& v = vertices[i];
        points[i] = world(cog.vx + scale*v.vx, cog.vy + scale*v.vy, cog.vz + scale*v.vz);
    }
    auto faces = [&](const CAR_POLY* polys, int size) {
        for (int i = 0; i < size; ++i) {
            unsigned indices = polys[i].vindices;
            unsigned a = indices & 255, b = (indices >> 8) & 255, c = (indices >> 16) & 255;
            if (std::max({a,b,c}) < unsigned(count))
                triangles.insert(triangles.end(), {points[a], points[b], points[c]});
        }
    };
    faces(body.pGT3, body.numGT3);
    faces(body.pFT3, body.numFT3);
    faces(body.pB3, body.numB3);
    if (!separateWheels) return; // The low-detail fallback contains its own wheels.

    // Wheel silhouettes follow the suspension and steering used by DrawCarWheels.
    // Two octagonal faces and their tread close each tyre even when the car rolls.
    constexpr float ring[][2] = {{1,0},{.7071f,.7071f},{0,1},{-.7071f,.7071f},
                                 {-1,0},{-.7071f,-.7071f},{0,-1},{.7071f,-.7071f}};
    for (int w = 0; w < 4; ++w) {
        const auto& disp = cosmetics.wheelDisp[w];
        const float r = cosmetics.wheelSize;
        const float cx = CarWheelRenderX(cosmetics, w);
        const float cy = -r - disp.vy - car.hd.wheel[w].susCompression + WheelRestCompression(GameLevel);
        const float cz = -disp.vz;
        const float angle = w & 1 ? 0.f : car.wheel_angle*(6.2831853f/4096.f);
        const float sn = std::sin(angle), cs = std::cos(angle);
        ShadowPoint wheel[2][8];
        for (int side = 0; side < 2; ++side) {
            const float x = (side ? 1.f : -1.f)*r*.30f;
            for (int j = 0; j < 8; ++j) {
                const float z = ring[j][1]*r;
                wheel[side][j] = world(cx + x*cs + z*sn, cy + ring[j][0]*r, cz - x*sn + z*cs);
            }
            for (int j = 1; j < 7; ++j)
                triangles.insert(triangles.end(), {wheel[side][0], wheel[side][j], wheel[side][j+1]});
        }
        for (int j = 0; j < 8; ++j) {
            int k = (j+1) & 7;
            triangles.insert(triangles.end(), {wheel[0][j],wheel[1][j],wheel[0][k],wheel[1][j],wheel[1][k],wheel[0][k]});
        }
    }
}
} // namespace

bool QuestCarInShadowMap(int id) {
    return unsigned(id) < included.size() && included[id];
}

const std::vector<ShadowPoint>& QuestCarShadowMesh(const SunProjection& sun) {
    triangles.clear();
    included.fill(false);
    for (int id = 0; id < MAX_CARS; ++id) {
        const auto& car = car_data[id];
        if (car.controlType == CONTROL_TYPE_NONE || !QuestAppearance::car(id) || !car.ap.carCos) continue;
        const auto& pos = car.hd.where.t;
        const float x = pos[0] + pos[1]*sun.slopeX - sun.x;
        const float z = pos[2] + pos[1]*sun.slopeZ - sun.z;
        if (std::max(std::abs(x),std::abs(z)) > questShadowHalfWidth + 3072) continue;
        const int model = car.ap.model;
        if (unsigned(model) >= MAX_CAR_RESIDENT_MODELS) continue;
        const auto* source = gCarCleanModelPtr[model];
        const bool full = source != nullptr;
        if (!full) source = gCarLowModelPtr[model];
        if (!source) continue;
        const auto& body = full ? NewCarModel[model] : NewLowCarModel[model];
        if (body.numGT3 + body.numFT3 + body.numB3 == 0) continue;
        appendCar(car, *source, body, full ? gTempCarVertDump[id] : body.vlist, full);
        included[id] = std::max(std::abs(x),std::abs(z)) < questShadowHalfWidth;
    }
    return triangles;
}
