#include "driver2.h"
#include "chase_ai.h"
#include "surface.h"
#include "C/cars.h"
#include "C/dr2roads.h"
#include "C/objcoll.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <queue>
#include <vector>

namespace {
constexpr int cell = 1024; // Precision of the PS1 replay waypoints.
constexpr int side = 65;
constexpr int centre = side / 2;
constexpr int firstSample = 150, samplePeriod = 101;
std::vector<XZPAIR> waypoints, path;
size_t waypoint, node;
int reverseTicks, stalled, retryTicks, elapsed;
bool correcting, reachesSample;
size_t recoveryWaypoint;
int closestDistance, ticksWithoutProgress;
int resumeTick;
XZPAIR startPosition;

int distance(XZPAIR a, XZPAIR b) {
    return int(std::hypot(a.x - b.x, a.z - b.z));
}

int decodePosition(const unsigned char* data) {
    int16_t coordinate;
    memcpy(&coordinate, data, sizeof(coordinate));
    // The recorder stores (world + 512) / 1024 with truncation towards zero.
    return int(coordinate) * cell - (coordinate < 0 ? cell : 0);
}

bool parkedCarAt(XZPAIR point, int height, int clearance, const CAR_DATA& driver) {
    for (const auto& other : car_data) {
        if (&other == &driver || other.controlType != CONTROL_TYPE_CIV_AI || other.hd.speed > 20) continue;
        const auto& box = other.ap.carCos->colBox;
        const int dx = point.x - other.hd.where.t[0], dz = point.z - other.hd.where.t[2];
        const int reach = box.vz + box.vx + clearance;
        if (std::abs(dx) > reach || std::abs(dz) > reach ||
            std::abs(height - other.hd.where.t[1]) > box.vy + driver.ap.carCos->colBox.vy)
            continue;
        const int sn = RSIN(other.hd.direction), cs = RCOS(other.hd.direction);
        if (std::abs(FIXEDH(dx * sn + dz * cs)) < box.vz + clearance &&
            std::abs(FIXEDH(dx * cs - dz * sn)) < box.vx + clearance)
            return true;
    }
    return false;
}

int travelCost(const CAR_DATA& car, XZPAIR point) {
    if (!QuestRoadMapResidentAt(point.x, point.z)) return 0;
    VECTOR p{point.x, car.hd.where.t[1], point.z};
    auto* plane = QuestStaticGroundCell(&p);
    if (!plane || plane->surface == SURF_WATER || plane->surface == SURF_DEEPWATER) return 0;
    p.vy = sdHeightOnPlane(&p, plane) + car.ap.carCos->colBox.vy;
    const int width = car.ap.carCos->colBox.vx;
    if (QuickBuildingCollisionCheck(&p, 0, width, width, width * 2)) return 0;
    if (parkedCarAt(point, p.vy, width + cell / 3, car)) return 0;
    if (plane->surface >= 32) return 10;
    if (plane->surface == SURF_GRASS || plane->surface == SURF_SAND) return 30;
    return 18; // Parking lots, alleys and pavement can connect two recorded streets.
}

// Connect successive disc samples using the streamed level. Sampling a straight
// chord between them can cut through an entire building at a right-angle turn.
bool buildPath(const CAR_DATA& car, XZPAIR start, XZPAIR goal) {
    struct Cell {
        int cost = INT_MAX, parent = -1, terrain = -1;
    };
    std::array<Cell, side * side> grid;
    const XZPAIR anchor{int(std::round(double(start.x) / cell)) * cell,
                        int(std::round(double(start.z) / cell)) * cell};
    auto position = [&](int i) {
        return XZPAIR{anchor.x + (i % side - centre) * cell, anchor.z + (i / side - centre) * cell};
    };
    auto terrain = [&](int i) {
        int& cost = grid[i].terrain;
        if (cost < 0) cost = travelCost(car, position(i));
        return cost;
    };
    using Entry = std::pair<int, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
    const int origin = centre * side + centre;
    grid[origin].cost = 0;
    open.emplace(0, origin);
    path.clear();
    node = 0;
    int best = origin, nearest = distance(start, goal);
    // Keep a single replan bounded even if a recorded point is inside scenery.
    for (int work = 0; !open.empty() && work < 1100; ++work) {
        const auto [score, i] = open.top();
        open.pop();
        const int remaining = distance(position(i), goal);
        if (remaining < nearest) {
            best = i;
            nearest = remaining;
        }
        if (remaining < cell) break;
        if (score > grid[i].cost + remaining * 10 / cell) continue;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if ((!dx && !dz) || unsigned(i % side + dx) >= side || unsigned(i / side + dz) >= side) continue;
                const int j = i + dz * side + dx;
                const int surface = terrain(j);
                if (!surface || (dx && dz && (!terrain(i + dx) || !terrain(i + dz * side)))) continue;
                const int cost = grid[i].cost + (dx && dz ? surface * 14 / 10 : surface);
                if (cost >= grid[j].cost) continue;
                grid[j].cost = cost;
                grid[j].parent = i;
                open.emplace(cost + distance(position(j), goal) * 10 / cell, j);
            }
    }
    for (int i = best; i != origin; i = grid[i].parent)
        path.push_back(position(i));
    std::reverse(path.begin(), path.end());
    // A quantised sample can fall inside a building or across a divider. Use
    // its nearest attainable approach before aiming for the following sample.
    reachesSample = nearest <= 6 * cell;
    return !path.empty();
}
} // namespace

void Driver1ResetChaseRoute(const unsigned char* positions, int frames) {
    waypoints.clear();
    path.clear();
    waypoint = node = 0;
    reverseTicks = stalled = retryTicks = elapsed = 0;
    correcting = false;
    resumeTick = -1;
    recoveryWaypoint = size_t(-1);
    for (int t = firstSample; t < frames && t < firstSample + 150 * samplePeriod; t += samplePeriod) {
        XZPAIR p{decodePosition(positions), decodePosition(positions + 2)};
        positions += 4;
        if ((!waypoints.empty() && distance(waypoints.back(), p) > 45000) || std::abs(p.x) > 2000000 ||
            std::abs(p.z) > 2000000)
            break;
        waypoints.push_back(p);
    }
}

void Driver1FollowChaseRoute(CAR_DATA& car) {
    XZPAIR pos{car.hd.where.t[0], car.hd.where.t[2]};
    if (!elapsed) startPosition = pos;
    if (!correcting) {
        ++elapsed;
        // Preserve the actual recorded manoeuvres while the simulation stays
        // on schedule. A traffic impact or a different kerb can throw it off.
        if (waypoint >= waypoints.size()) return;
        const int sampleTick = firstSample + int(waypoint) * samplePeriod;
        if (elapsed >= sampleTick && distance(pos, waypoints[waypoint]) < 2400)
            ++waypoint;
        else if (elapsed > sampleTick + 4)
            correcting = true;
        if (!correcting) {
            // Imported traffic can obstruct a recorded manoeuvre. Yield for
            // this tick. Only a missed disc sample justifies changing route.
            int steer = car.wheel_angle;
            const int speed = car.hd.speed;
            if (!Driver1::haveGround() && speed >= 55) {
                const int safe = Driver1ChaseSpeed(car, steer, speed + 8);
                if (safe < speed - 15) {
                    car.wheel_angle = steer;
                    car.thrust = std::min<int>(car.thrust, std::max(-7000, (safe - speed) * 220));
                }
            }
            return;
        }
    }
    // Rejoin the recording at an actual sample, facing along its next leg.
    // A collision costs real driving time. Running the pad stream ahead while
    // navigating back would apply the inputs for a different street.
    if (waypoint < waypoints.size() && distance(pos, waypoints[waypoint]) < 1700) {
        const auto p = waypoints[waypoint];
        bool aligned = true;
        if (waypoint + 1 < waypoints.size()) {
            const auto q = waypoints[waypoint+1];
            const int yaw = ratan2(q.x-p.x,q.z-p.z);
            aligned = std::abs(DIFF_ANGLES(car.hd.direction,yaw)) < 200 &&
                      car.hd.speed >= std::min(90,distance(p,q)/samplePeriod/2);
        }
        if (aligned) {
            resumeTick = firstSample + int(waypoint)*samplePeriod;
            elapsed = resumeTick;
            ++waypoint;
            correcting = false;
            path.clear();
            reverseTicks = retryTicks = stalled = 0;
            return;
        }
    }
    while (waypoint < waypoints.size() && distance(pos, waypoints[waypoint]) < 1700) {
        ++waypoint;
        path.clear();
        retryTicks = 0;
    }
    if (waypoint >= waypoints.size()) {
        resumeTick = firstSample + (int(waypoints.size())-1)*samplePeriod;
        elapsed = resumeTick;
        correcting = false;
        return;
    }
    // A stationary obstruction can make one recorded sample unreachable.
    // Allow time to reverse and route round it, then aim at the next sample.
    const int remaining = distance(pos, waypoints[waypoint]);
    if (recoveryWaypoint != waypoint || remaining + cell / 2 < closestDistance) {
        recoveryWaypoint = waypoint;
        closestDistance = remaining;
        ticksWithoutProgress = 0;
    } else if (++ticksWithoutProgress >= 3 * samplePeriod) {
        ++waypoint;
        path.clear();
        reverseTicks = retryTicks = stalled = 0;
        return;
    }
    if (retryTicks) {
        --retryTicks;
        return;
    }
    if (path.empty() && !buildPath(car, pos, waypoints[waypoint])) {
        if (reachesSample) ++waypoint;
        retryTicks = 15;
        return;
    }
    while (node + 1 < path.size() && distance(pos, path[node + 1]) < distance(pos, path[node]))
        ++node;
    if (distance(pos, path[node]) > 5500) {
        path.clear();
        return;
    }
    const int speed = car.hd.speed;
    const int look = std::clamp(speed * 11, 1200, 3200);
    size_t aim = node;
    while (aim + 1 < path.size() && distance(pos, path[aim]) < look)
        ++aim;
    const int turn = DIFF_ANGLES(car.hd.direction, ratan2(path[aim].x - pos.x, path[aim].z - pos.z));
    const int yaw = car.st.n.angularVelocity[1] / 4096;
    int steer = std::clamp((turn - yaw * 3) * 160 / std::max(100, speed), -455, 455);
    // The distance between disc samples supplies the pace of this part of the chase.
    const XZPAIR previous = waypoint ? waypoints[waypoint - 1] : startPosition;
    const int interval = waypoint ? samplePeriod : firstSample;
    const int pace = distance(previous, waypoints[waypoint]) / interval;
    int limit = std::min(std::clamp(pace, 65, 340), std::max(78, 315 - std::abs(turn) / 2));
    // Brake before a bend visible beyond the steering lookahead.
    if (aim + 2 < path.size()) {
        const auto& ahead = path[aim + 2];
        const int exit = ratan2(ahead.x - path[aim].x, ahead.z - path[aim].z);
        const int bend = std::abs(DIFF_ANGLES(car.hd.direction, exit));
        limit = std::min(limit, std::max(85, 300 - bend / 3) + distance(pos, path[aim]) / 100);
    }
    car.wheelspin = car.handbrake = 0;
    limit = Driver1ChaseSpeed(car, steer, limit);
    car.wheel_angle = steer;
    car.thrust = std::clamp((limit - speed) * 220, -7000, 7000);
    if (car.thrust > 0 && car.hd.changingGear) car.thrust = 1;
    if (speed < 18 || (limit == 0 && speed < 45))
        ++stalled;
    else
        stalled = 0;
    if (stalled >= 20) {
        reverseTicks = 22;
        stalled = 0;
    }
    if (reverseTicks) {
        car.thrust = -7000;
        car.wheel_angle = -car.wheel_angle;
        if (!--reverseTicks) path.clear();
    } else if (aim + 1 == path.size() && distance(pos, path.back()) < 1200) {
        if (reachesSample) ++waypoint;
        path.clear();
    }
}

bool Driver1RecoveringChase() { return correcting; }

int Driver1TakeResumeTick() {
    const int tick = resumeTick;
    resumeTick = -1;
    return tick;
}

static int approachSpeed(const CAR_DATA& car, int steer, int desired, const CAR_DATA* ramTarget) {
    if (desired <= 0) return desired;
    const int speed = car.hd.speed;
    const auto& box = car.ap.carCos->colBox;
    const auto& pos = car.hd.where.t;
    // Include reaction distance and the distance needed to shed the current speed.
    const int horizon = std::clamp(speed * 4 + speed * speed / 12, 1000, 8500);
    const int heading = car.hd.direction + steer / 3;
    const int sn = RSIN(heading), cs = RCOS(heading);
    auto safeSpeed = [](int gap) { return SquareRoot0(std::max(0, gap) * 12); };
    for (int ahead = 0; ahead < horizon; ahead += cell) {
        const int length = std::min(cell, horizon - ahead);
        const int centre = box.vz + ahead + length / 2;
        VECTOR probe{pos[0] + FIXEDH(centre * sn), pos[1], pos[2] + FIXEDH(centre * cs)};
        if (!QuestRoadMapResidentAt(probe.vx, probe.vz)) break;
        if (QuickBuildingCollisionCheck(&probe, heading, length / 2, box.vx, length + box.vx)) {
            desired = std::min(desired, safeSpeed(ahead - speed * 3));
            break;
        }
    }
    for (int i = 0; i < MAX_CARS; ++i) {
        const auto& other = car_data[i];
        if (!other.controlType || &other == &car || &other == ramTarget ||
            std::abs(other.hd.where.t[1] - pos[1]) > box.vy + other.ap.carCos->colBox.vy)
            continue;
        const int dx = other.hd.where.t[0] - pos[0], dz = other.hd.where.t[2] - pos[2];
        if (std::abs(dx) > horizon + 2500 || std::abs(dz) > horizon + 2500) continue;
        const int ahead = FIXEDH(dx * sn + dz * cs);
        if (ahead < 0) continue;
        const auto& ob = other.ap.carCos->colBox;
        const int vX = FIXEDH(other.st.n.linearVelocity[0]), vZ = FIXEDH(other.st.n.linearVelocity[2]);
        const int v = FIXEDH(vX * sn + vZ * cs);
        const int gap = ahead - box.vz - ob.vz;
        const int time = std::clamp(gap / std::max(1, speed - v), 0, 24);
        const int side = FIXEDH((dx + time * vX) * cs - (dz + time * vZ) * sn);
        const int crossing = std::abs(RSIN(other.hd.direction - heading));
        const int width = ob.vx + FIXEDH((ob.vz - ob.vx) * crossing);
        if (std::abs(side) <= box.vx + width)
            desired = std::min(desired, std::max(0, v) + safeSpeed(gap - speed * 4));
    }
    return desired;
}

int Driver1ChaseSpeed(const CAR_DATA& car, int& steer, int desired, const CAR_DATA* ramTarget) {
    const int straight = approachSpeed(car, steer, desired, ramTarget);
    if (straight >= desired - 18) return straight;
    int best = straight, bestSteer = steer;
    const int firstSide = car.wheel_angle < 0 ? -1 : 1;
    for (int side : {firstSide, -firstSide}) {
        const int alternative = std::clamp(steer + side * 320, -455, 455);
        const int heading = car.hd.direction + alternative / 3;
        const int ahead = std::clamp(car.hd.speed * 14, 1800, 4200);
        const XZPAIR point{car.hd.where.t[0] + FIXEDH(ahead * RSIN(heading)),
                           car.hd.where.t[2] + FIXEDH(ahead * RCOS(heading))};
        if (travelCost(car, point) != 10) continue;
        const int cap = std::min(160, approachSpeed(car, alternative, desired, ramTarget));
        if (cap > best + 20) {
            best = cap;
            bestSteer = alternative;
        }
    }
    steer = bestSteer;
    return best;
}
