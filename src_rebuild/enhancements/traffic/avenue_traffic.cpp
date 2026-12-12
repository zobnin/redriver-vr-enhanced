#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "driver2.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/civ_ai.h"
#include "C/dr2roads.h"
#include "C/main.h"
#include "C/map.h"
#include "C/mission.h"
#include "distant_cars.h"
#include "scenery.h"
#include "traffic_lanes.h"
#include "actor_appearance.h"

namespace quest_traffic {
namespace {
int farEdge() { return CityViewRadius(GameLevel); }
struct Direction {
    float x, z;
};
Direction direction(int yaw) { return {RSIN(yaw) / float(ONE), RCOS(yaw) / float(ONE)}; }
VECTOR_NOPAD offset(VECTOR_NOPAD p, Direction d, float length) {
    p.vx += std::lround(d.x * length);
    p.vz += std::lround(d.z * length);
    return p;
}

struct Node {
    VECTOR_NOPAD p;
    float distance;
    int yaw;
};
struct Corner {
    int junction = -1, arm = 0;
    float stop = 0; // distance along the finished route, just before the intersection
};
struct Route {
    int road, yaw, lastStart = -1000;
    VECTOR_NOPAD middle;
    std::vector<Node> nodes;
    Corner turns[2];
};
struct Stop {
    float arrival, wait;
};
struct Trip {
    const Route* route{};
    int start, model, palette;
    float speed, begin, end, duration;
    Stop stops[2];
    int yieldTick = -1;
};
std::vector<Route> routes;
std::array<Trip, 3> cars;

bool addPoint(std::vector<Node>& nodes, VECTOR_NOPAD p, int main, int side, int junction) {
    int surface;
    if (!QuestRoadDeck(p.vx, p.vz, surface, p.vy) || (surface != main && surface != side && surface != junction))
        return false;
    const float length = nodes.empty() ? 0.f : separation(p, nodes.back().p);
    if (!nodes.empty() && std::abs(p.vy - nodes.back().p.vy) > length * .22f + 24.f) return false;
    if (nodes.empty() || length > 1.f) nodes.push_back({p, 0.f, 0});
    return true;
}

// Construct from the main street outwards at either end. Entry is played in reverse.
bool buildCorner(std::vector<Node>& branch, Corner& turn, int id, bool high, bool entry, VECTOR_NOPAD anchor,
                 Direction outward, int preference, int& stopNode) {
    const int metre = CurrentTrafficDistances().metre(), setback = 4 * metre;
    const auto& street = *GET_STRAIGHT(id);
    const int link = street.ConnectIdx[high ? 0 : 2];
    if (!IS_JUNCTION_SURFACE(link)) return false;
    const auto& junction = *GET_JUNCTION(link);
    int arm = 0;
    while (arm < 4 && junction.ExitIdx[arm] != id)
        ++arm;
    if (arm == 4) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const int sideArm = (arm + ((attempt ^ preference) ? 3 : 1)) % 4;
        const int sideId = junction.ExitIdx[sideArm];
        if (!IS_STRAIGHT_SURFACE(sideId) || sideId == id) continue;
        const auto& side = *GET_STRAIGHT(sideId);
        if (side.length < 18 * metre) continue;
        const Direction axis = direction(side.angle);
        const bool highSide = (anchor.vx - side.Midx) * axis.x + (anchor.vz - side.Midz) * axis.z > 0;
        const Direction away = highSide ? Direction{-axis.x, -axis.z} : axis;
        const float det = outward.x * away.z - outward.z * away.x;
        if (std::abs(det) < .75f) continue;
        for (int lane = 0; lane < int(ROAD_WIDTH_IN_LANES(&side)); ++lane) {
            if (!usable(side, lane, highSide != entry)) continue;
            const auto end = laneEnd(side, lane, highSide);
            const auto b = offset(end, away, setback);
            // Intersection of the two lane tangents is the quadratic control point.
            const int dx = b.vx - anchor.vx, dz = b.vz - anchor.vz;
            const float first = (dx * away.z - dz * away.x) / det;
            const float second = (outward.x * dz - outward.z * dx) / det;
            if (std::min(first, second) < 2 * metre || std::max(first, second) > 38 * metre) continue;
            const auto control = offset(anchor, outward, first);
            branch.clear();
            const int count = std::max(6, int(std::ceil((first + second) / (3 * metre))));
            for (int i = 0; i <= count; ++i) {
                const float t = float(i) / count, u = 1.f - t;
                VECTOR_NOPAD p{int(u * u * anchor.vx + 2 * u * t * control.vx + t * t * b.vx), 0,
                               int(u * u * anchor.vz + 2 * u * t * control.vz + t * t * b.vz)};
                if (!addPoint(branch, p, id, sideId, link)) break;
            }
            if (int(branch.size()) != count + 1) continue;
            const int reach = std::min(36 * metre, int(side.length) - 3 * metre);
            for (int d = setback + 4 * metre; d <= reach; d += 4 * metre)
                if (!addPoint(branch, offset(end, away, d), sideId, -1, -1)) break;
            if (separation(branch.back().p, b) < 12 * metre) continue;
            turn = {link & 0x1fff, entry ? sideArm : arm, 0.f};
            // Keep the stop-line node until cumulative distances have been assigned.
            stopNode = entry ? int(branch.size()) - 1 - count : 0;
            return true;
        }
    }
    branch.clear();
    return false;
}

void buildRoute(int id, bool reverse) {
    const int metre = CurrentTrafficDistances().metre(), setback = 4 * metre;
    const auto& road = *GET_STRAIGHT(id);
    if (road.length < 28 * metre) return;
    int lane = 0;
    while (lane < int(ROAD_WIDTH_IN_LANES(&road)) && !usable(road, lane, reverse))
        ++lane;
    if (lane == int(ROAD_WIDTH_IN_LANES(&road))) return;
    const int yaw = (road.angle + (reverse ? 2048 : 0)) & 4095;
    const Direction forward = direction(yaw), back{-forward.x, -forward.z};
    const auto a = offset(laneEnd(road, lane, reverse), forward, setback);
    const auto b = offset(laneEnd(road, lane, !reverse), back, setback);
    Route route{id, yaw, -1000, {(a.vx + b.vx) / 2, 0, (a.vz + b.vz) / 2}, {}, {}};
    std::vector<Node> entry, exit;
    const auto seed = hash(2u * id + reverse);
    int entryStop = 0, exitStop = 0;
    buildCorner(entry, route.turns[0], id, reverse, true, a, back, seed & 1, entryStop);
    buildCorner(exit, route.turns[1], id, !reverse, false, b, forward, (seed >> 1) & 1, exitStop);
    if (entry.empty() && exit.empty()) return;
    route.nodes.assign(entry.rbegin(), entry.rend());
    const int segments = int(std::ceil(separation(a, b) / (4 * metre)));
    for (int i = 0; i <= segments; ++i) {
        VECTOR_NOPAD p{a.vx + (b.vx - a.vx) * i / segments, 0, a.vz + (b.vz - a.vz) * i / segments};
        if (!addPoint(route.nodes, p, id, -1, -1)) return;
        if (i == segments / 2) route.middle = route.nodes.back().p;
    }
    exitStop += int(route.nodes.size()) - 1;
    if (!exit.empty()) route.nodes.insert(route.nodes.end(), exit.begin() + 1, exit.end());
    auto& nodes = route.nodes;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const auto& prev = nodes[i ? i - 1 : i].p;
        const auto& next = nodes[std::min(i + 1, nodes.size() - 1)].p;
        nodes[i].yaw = ratan2(next.vx - prev.vx, next.vz - prev.vz) & 4095;
        if (i) nodes[i].distance = nodes[i - 1].distance + separation(prev, nodes[i].p);
    }
    if (!entry.empty()) route.turns[0].stop = nodes[entryStop].distance;
    if (!exit.empty()) route.turns[1].stop = nodes[exitStop].distance;
    routes.push_back(std::move(route));
}

Node at(const Route& r, float distance) {
    const auto& nodes = r.nodes;
    auto it = std::upper_bound(nodes.begin() + 1, nodes.end() - 1, distance,
                               [](float d, const Node& n) { return d < n.distance; });
    const auto& a = *(it - 1);
    const auto& b = *it;
    const float t = std::clamp((distance - a.distance) / (b.distance - a.distance), 0.f, 1.f);
    auto lerp = [&](int x, int y) { return x + int(t * (y - x)); };
    return {{lerp(a.p.vx, b.p.vx), lerp(a.p.vy, b.p.vy), lerp(a.p.vz, b.p.vz)},
            distance,
            (a.yaw + int(t * DIFF_ANGLES(a.yaw, b.yaw))) & 4095};
}

float travelled(const Trip& trip, float elapsed) {
    float moving = elapsed;
    for (const auto& stop : trip.stops)
        moving -= std::clamp(elapsed - stop.arrival, 0.f, stop.wait);
    return std::clamp(trip.begin + moving * trip.speed, trip.begin, trip.end);
}

bool concealed(const VECTOR_NOPAD& eye, const Node& n) {
    return separation(eye, n.p) >= farEdge() || hidden(eye, n.p, n.yaw);
}
bool occupied(const VECTOR_NOPAD& p, int radius) {
    const int metre = CurrentTrafficDistances().metre();
    for (int i = 0; i < MAX_CARS; ++i) {
        const auto& car = car_data[i];
        if (car.controlType == CONTROL_TYPE_NONE) continue;
        const auto& t = car.hd.where.t;
        if (std::abs(t[1] + p.vy) < 4 * metre && std::abs(t[0] - p.vx) < radius && std::abs(t[2] - p.vz) < radius)
            return true;
    }
    return false;
}

// Check the continuous approach during red lights as well as the moving segments.
bool safeSegment(float x, float z, float nextX, float nextZ, int clearance) {
    const float dx = nextX - x, dz = nextZ - z;
    const float t = std::clamp(-(x * dx + z * dz) / std::max(1.f, dx * dx + dz * dz), 0.f, 1.f);
    return std::hypot(x + t * dx, z + t * dz) >= clearance;
}
bool schedule(Trip& trip, const Route& r, size_t first, const VECTOR_NOPAD& eye, int vx, int vz, int now,
              unsigned seed) {
    const auto distances = CurrentTrafficDistances();
    const int metre = distances.metre(), clearance = (distances.backgroundStartMetres() + 23) * metre;
    const auto& nodes = r.nodes;
    trip = {};
    trip.route = &r;
    trip.start = now;
    trip.speed = (10.f + (seed % 6)) * metre / 30.f;
    trip.begin = nodes[first].distance;
    bool visible = false;
    int nextTurn = 0;
    float delay = 0.f, x = nodes[first].p.vx - eye.vx, z = nodes[first].p.vz - eye.vz;
    float visibleLength = 0.f;
    for (size_t i = first; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        float t = (n.distance - trip.begin) / trip.speed + delay;
        VECTOR_NOPAD view{eye.vx + int(vx * t), eye.vy, eye.vz + int(vz * t)};
        const float nx = n.p.vx - view.vx, nz = n.p.vz - view.vz;
        if (!safeSegment(x, z, nx, nz, clearance) || occupied(n.p, 4 * metre)) return false;
        x = nx;
        z = nz;
        while (nextTurn < 2) {
            const int j = nextTurn;
            const auto& turn = r.turns[j];
            if (turn.junction >= 0 && n.distance < turn.stop) break;
            ++nextTurn;
            if (turn.junction < 0 || turn.stop < trip.begin) continue;
            const int phase = (now + int(std::ceil(t)) - frameStart - ((turn.arm & 1) ? 0 : 256)) & 511;
            const float wait = (Driver2JunctionsPtr[turn.junction].flags & 1) && phase >= 145 ? 512 - phase : 0;
            // Reserve the junction while the body is turning through it.
            const int crossing = now + int(t + wait);
            if (crossingUsesJunction(turn.junction, crossing, crossing + 64) ||
                avenueUsesJunction(turn.junction, crossing, crossing + 64))
                return false;
            trip.stops[j] = {t, wait};
            if (!safeSegment(x, z, x - vx * wait, z - vz * wait, clearance)) return false;
            x -= vx * wait;
            z -= vz * wait;
            t += wait;
            delay += wait;
            view.vx = eye.vx + int(vx * t);
            view.vz = eye.vz + int(vz * t);
        }
        const float d = std::hypot(x, z);
        const bool onStreet = std::abs(DIFF_ANGLES(n.yaw, r.yaw)) < 90;
        if (onStreet && d < farEdge() - 8 * metre && !hidden(view, n.p, n.yaw)) {
            visible = true;
            if (i > first) visibleLength += n.distance - nodes[i - 1].distance;
        }
        // Leave just around the corner, or as the car recedes beyond the skyline.
        const bool turned = r.turns[1].junction >= 0 && n.distance > r.turns[1].stop && !onStreet;
        if (visible && visibleLength >= 8 * metre && (turned || d >= farEdge()) && concealed(view, n)) {
            trip.end = n.distance;
            trip.duration = t;
            trip.model = seed % 3;
            trip.palette = (seed >> 8) % 6;
            return gCarCleanModelPtr[trip.model] != nullptr;
        }
    }
    return false;
}

bool plan(Trip& trip, const Route& r, const VECTOR_NOPAD& eye, int vx, int vz, int now, unsigned seed) {
    const int metre = CurrentTrafficDistances().metre();
    const auto& nodes = r.nodes;
    // If the whole block is beyond the skyline there can already be a car partway
    // along it. This particularly matters when the player gains on outbound cars.
    for (float fraction : {.5f, .78f, .22f}) {
        const size_t i = size_t((nodes.size() - 1) * fraction);
        if (separation(eye, nodes[i].p) >= farEdge() + 3 * metre && schedule(trip, r, i, eye, vx, vz, now, seed))
            return true;
    }
    if (!concealed(eye, nodes.front())) return false;
    size_t first = 0;
    while (first + 1 < nodes.size() && concealed(eye, nodes[first + 1]))
        ++first;
    if (first + 1 == nodes.size()) first = 0;
    return schedule(trip, r, first, eye, vx, vz, now, seed);
}
} // namespace

bool avenueUsesJunction(int junction, int fromTick, int toTick) {
    for (const auto& car : cars) {
        if (!car.route) continue;
        for (int i = 0; i < 2; ++i) {
            const auto& turn = car.route->turns[i];
            if (turn.junction != junction || turn.stop < car.begin || turn.stop > car.end) continue;
            const int entry = car.start + int(car.stops[i].arrival + car.stops[i].wait);
            if (fromTick <= entry + 64 && entry <= toTick) return true;
        }
    }
    return false;
}

void clearAvenueCars() { cars = {}; }

void buildAvenues() {
    clearAvenueCars();
    routes.clear();
    if (!QuestHasCity() || !Driver2StraightsPtr || !Driver2JunctionsPtr) return;
    for (int id = 0; id < NumDriver2Straights; ++id) {
        buildRoute(id, false);
        buildRoute(id, true);
    }
    std::sort(routes.begin(), routes.end(),
              [](const Route& a, const Route& b) { return a.middle.vx < b.middle.vx; });
}

int stepAvenues(const VECTOR_NOPAD& eye, int vx, int vz, int now, int available, bool haveCrossings) {
    const auto distances = CurrentTrafficDistances();
    const int metre = distances.metre();
    int active = 0;
    for (auto& car : cars) {
        if (!car.route) continue;
        const float age = now - car.start;
        const auto here = at(*car.route, travelled(car, age));
        if (age < 0 || age >= car.duration || separation(eye, here.p) <= distances.backgroundStartMetres() * metre ||
            (car.yieldTick >= 0 && now - car.yieldTick >= 16)) {
            car = {};
            continue;
        }
        if (car.yieldTick < 0 && (now & 3) == 0 && occupied(here.p, 8 * metre)) car.yieldTick = now;
        ++active;
    }
    if ((now & 15) || active >= available || active == int(cars.size())) return active;
    // Scan only the local band of the sorted street index. Prefer the road in view.
    const auto forward = direction(-camera_angle.vy);
    const float reach = farEdge() + std::min(100.f * metre, 120.f * std::hypot(float(vx), float(vz)));
    const auto start = std::lower_bound(routes.begin(), routes.end(), int(eye.vx - reach),
                                        [](const Route& r, int x) { return r.middle.vx < x; });
    Trip chosen{};
    Route* selected = nullptr;
    float best = -1.f;
    for (auto it = start; it != routes.end() && it->middle.vx <= eye.vx + reach; ++it) {
        Route& r = *it;
        if (now >= r.lastStart && now - r.lastStart < 480) continue;
        const auto dx = float(r.middle.vx - eye.vx), dz = float(r.middle.vz - eye.vz);
        const float d = std::hypot(dx, dz);
        if (d < 148 * metre || d > reach) continue;
        const auto axis = direction(r.yaw);
        // When there are no through crossings (e.g. Newcastle), side streets also need avenue cars.
        if (haveCrossings && std::abs(dx * axis.z - dz * axis.x) > 22 * metre) continue;
        const unsigned seed = hash(unsigned(r.road) * 8191u + r.yaw + unsigned(now >> 4) * 0x9e3779b9u);
        const float score = (seed >> 16) / 65536.f + (dx * forward.x + dz * forward.z) / d + 1.f;
        if (score <= best) continue;
        if (std::any_of(cars.begin(), cars.end(), [&](const Trip& c) { return c.route == &r; })) continue;
        Trip candidate{};
        if (plan(candidate, r, eye, vx, vz, now, seed)) {
            chosen = candidate;
            selected = &r;
            best = score;
        }
    }
    if (!selected) return active;
    selected->lastStart = now;
    *std::find_if(cars.begin(), cars.end(), [](const Trip& c) { return !c.route; }) = chosen;
    return active + 1;
}

void drawAvenues(const VECTOR_NOPAD& eye, float tick) {
    const auto distances = CurrentTrafficDistances();
    const int metre = distances.metre();
    for (const auto& car : cars) {
        if (!car.route) continue;
        const auto node = at(*car.route, travelled(car, tick - car.start));
        const float d = separation(eye, node.p);
        const float yield = car.yieldTick >= 0 ? 1.f - (tick - car.yieldTick) / 16.f : 1.f;
        const float coverage = std::clamp(std::min({QuestAppearance::entrance(tick - car.start), (d / metre - distances.backgroundStartMetres()) / 23.f, (farEdge() - d) / (24 * metre),
                                                    (car.duration - (tick - car.start)) / 14.f, yield}),
                                          0.f, 1.f);
        if (coverage > 0.f) QuestDrawCrossingBody(car.model, car.palette, node.p, node.yaw, coverage);
    }
}
} // namespace quest_traffic
