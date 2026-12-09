#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <vector>
#include <reactphysics3d/reactphysics3d.h>
#include "driver2.h"
#include "props.h"
#include "street_jobs.h"
#include "scenery.h"
#include "drive.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/cell.h"
#include "C/dr2roads.h"
#include "C/draw.h"
#include "C/handling.h"
#include "C/main.h"
#include "C/map.h"
#include "C/mission.h"
#include "C/models.h"
#include "C/players.h"
#include "C/spool.h"
#include "ASM/rndrasm.h"

unsigned char questMovedPropSlots[2048]{};

namespace {
namespace rp = reactphysics3d;
using rp::Vector3;
using rp::Quaternion;
using rp::Transform;
constexpr float physicsStep = 1.f / drivePhysicsHz;
constexpr float simulationRadius = 80.f;
constexpr int roadTile = 1024;
constexpr int eventCrateModel = -1;
constexpr float groundThickness = 0.35f;
enum CollisionGroup { propGroup = 1, carGroup = 2, roadGroup = 4 };

struct PropShape {
    rp::CollisionShape* shape{};
    Vector3 offset{};
};

struct Prop {
    int model;
    rp::RigidBody* body;
    Vector3 suspendedLinear{}, suspendedAngular{};
    unsigned eventId{};
    unsigned expires{};
};

struct Vehicle {
    rp::RigidBody* body{};
    rp::BoxShape* shape{};
    Transform previous = Transform::identity();
    Transform previousTick = Transform::identity();
    Transform currentTick = Transform::identity();
    bool tracked{};
};

struct Ground {
    rp::RigidBody* body{};
    unsigned lastUsed{};
};

struct Obstacle {
    rp::RigidBody* body{};
    unsigned lastUsed{};
};

struct Scene {
    // PhysicsCommon owns the world, bodies and shapes and releases them in that order.
    const float unitsPerMetre = float(CityUnitsPerMetre(GameLevel));
    rp::PhysicsCommon physics;
    rp::PhysicsWorld* world = physics.createPhysicsWorld();
    rp::BoxShape* tile = physics.createBoxShape({roadTile / (2 * unitsPerMetre), groundThickness, roadTile / (2 * unitsPerMetre)});
    std::map<int, PropShape> shapes;
    std::vector<Prop> props;
    std::set<std::tuple<int,int,int>> looseStreetProps;
    std::set<std::pair<int, unsigned>> moved;
    std::array<Vehicle, MAX_CARS> cars{};
    std::map<std::tuple<int, int, int>, Ground> ground;
    std::map<std::pair<int, unsigned>, Obstacle> obstacles;
    std::map<std::tuple<int, int, int>, rp::BoxShape*> masonryShapes;
    bool refreshScenery{};
    unsigned frame{}, nextEventProp{};
};
std::unique_ptr<Scene> scene;
// Model slots belong to the loaded level and survive a restart of the ride.
int roadConeModel = -1;
int roadConeBase{};
std::array<int, 2> crateModels{-1, -1};

Vector3 meters(int x, int y, int z) { return Vector3(x, y, z) / scene->unitsPerMetre; }

int sourceRegion(unsigned index)
{
    if (index < unsigned(num_straddlers)) return -1; // Shared between adjacent regions.
    int slot = 0;
    while (slot < 3 && index >= unsigned(num_straddlers + cell_objects_add[slot + 1])) ++slot;
    return RoadMapRegions[slot];
}

PropShape makeShape(MODEL* model)
{
    const auto* vertices = GET_MODEL_DATA(SVECTOR, model, vertices);
    std::vector<Vector3> points;
    points.reserve(model->num_vertices);
    for (int i = 0; i < model->num_vertices; ++i)
        points.push_back(meters(vertices[i].vx, -vertices[i].vy, vertices[i].vz));
    Vector3 lo = points.front(), hi = lo;
    for (const Vector3& p : points) {
        lo = Vector3::min(lo, p);
        hi = Vector3::max(hi, p);
    }
    const Vector3 half = (hi - lo) * 0.5f;
    if (std::min({half.x, half.y, half.z}) > 0.01f) {
        // GJK needs a local origin inside the hull. The game often places the
        // model origin at the feet, or outside the geometry of an umbrella.
        Vector3 center{};
        for (const auto& p : points) center += p;
        center /= float(points.size());
        for (auto& p : points) p -= center;
        rp::VertexArray vertices3d(points.data(), sizeof(Vector3), points.size(), rp::VertexArray::DataType::VERTEX_FLOAT_TYPE);
        std::vector<rp::Message> messages;
        if (auto* hull = scene->physics.createConvexMesh(vertices3d, messages))
            return {scene->physics.createConvexMeshShape(hull), center};
    }
    // Parking meters and fences can be single textured planes on the disc.
    return {scene->physics.createBoxShape(Vector3::max(half, {0.025f, 0.025f, 0.025f})), (lo + hi) * 0.5f};
}

bool roadResident(int x, int z)
{
    const int gx = x + units_across_halved, gz = z + units_down_halved;
    if (gx < 0 || gz < 0) return false;
    const int rx = gx / (MAP_CELL_SIZE * MAP_REGION_SIZE), rz = gz / (MAP_CELL_SIZE * MAP_REGION_SIZE);
    const int slot = (rx & 1) + 2 * (rz & 1);
    return rx < regions_across && rz < regions_down && loading_region[slot] == -1 &&
           RoadMapRegions[slot] == rx + rz * regions_across;
}

void supportTile(int x, int z, int heightHint)
{
    // The collision map's 4 m tiles start at world coordinate 512.
    const int cx = (x + 1) * roadTile, cz = (z + 1) * roadTile;
    if (!roadResident(cx, cz)) return;
    VECTOR sample{cx, heightHint, cz};
    sdPlane* plane = sdGetCell(&sample);
    if (!plane || plane->surface == SURF_WATER || plane->surface == SURF_DEEPWATER) return;
    auto& g = scene->ground[{x, z, sdLevel}];
    if (g.lastUsed == scene->frame) return;
    g.lastUsed = scene->frame;

    const int height = sdHeightOnPlane(&sample, plane);
    sample.vx += 128;
    const float sx = (sdHeightOnPlane(&sample, plane) - height) / 128.f;
    sample.vx = cx;
    sample.vz += 128;
    const float sz = (sdHeightOnPlane(&sample, plane) - height) / 128.f;
    const Vector3 normal = Vector3(-sx, 1, -sz).getUnit();
    const Quaternion tilt = Quaternion(normal.z, 0, -normal.x, 1 + normal.y).getUnit();
    const Transform pose(meters(cx, height, cz) - normal * groundThickness, tilt);
    if (!g.body) {
        g.body = scene->world->createRigidBody(pose);
        g.body->setType(rp::BodyType::STATIC);
        auto* c = g.body->addCollider(scene->tile, Transform::identity());
        c->setCollisionCategoryBits(roadGroup);
        c->setCollideWithMaskBits(propGroup);
        c->getMaterial().setFrictionCoefficient(0.75f);
        c->getMaterial().setBounciness(0.08f);
    } else if (g.body->getTransform() != pose) {
        g.body->setTransform(pose); // Includes moving bridge decks.
    }
}

void loadObstacles(int cx, int cz)
{
    if (cx < 0 || cz < 0 || cx >= cells_across || cz >= cells_down) return;
    CELL_ITERATOR ci{};
    for (auto* packed = GetFirstPackedCop(cx, cz, &ci, 0); packed; packed = GetNextPackedCop(&ci)) {
        CELL_OBJECT object{};
        QuickUnpackCellObject(packed, &ci.nearCell, &object);
        MODEL* model = modelpointers[object.type];
        if (model->collision_block <= 0 || (model->flags2 & MODEL_FLAG_SMASHABLE) ||
            (model->shape_flags & (SHAPE_FLAG_NOCOLLIDE | SHAPE_FLAG_ROAD | SHAPE_FLAG_TILE | SHAPE_FLAG_WATER))) continue;
        const unsigned index = packed - cell_objects;
        auto& obstacle = scene->obstacles[{sourceRegion(index), index}];
        obstacle.lastUsed = scene->frame;
        if (obstacle.body) continue;
        const int count = *GET_MODEL_DATA(int, model, collision_block);
        const auto* packet = GET_MODEL_DATA_OFS(COLLISION_PACKET, model, collision_block, sizeof(int));
        for (int i = 0; i < count; ++i) {
            const auto& box = packet[i];
            if (box.type != COLLISION_BOX || box.xsize <= 0 || box.ysize <= 0 || box.zsize <= 0) continue;
            if (!obstacle.body) {
                const Transform pose(meters(object.pos.vx, -object.pos.vy, object.pos.vz),
                                     Quaternion::fromEulerAngles(0, object.yang * (6.2831853f / 64), 0));
                obstacle.body = scene->world->createRigidBody(pose);
                obstacle.body->setType(rp::BodyType::STATIC);
            }
            auto& shape = scene->masonryShapes[{box.xsize, box.ysize, box.zsize}];
            if (!shape) shape = scene->physics.createBoxShape(meters(box.xsize, box.ysize, box.zsize) * 0.5f);
            const Transform local(meters(box.xpos, -box.ypos, box.zpos),
                                  Quaternion::fromEulerAngles(0, box.yang * (6.2831853f / 64), 0));
            auto* collider = obstacle.body->addCollider(shape, local);
            collider->setCollisionCategoryBits(roadGroup);
            collider->setCollideWithMaskBits(propGroup);
        }
    }
}

Quaternion carOrientation(const MATRIX& m)
{
    return Quaternion(rp::Matrix3x3(m.m[0][0], m.m[0][1], m.m[0][2],
                                    m.m[1][0], m.m[1][1], m.m[1][2],
                                    m.m[2][0], m.m[2][1], m.m[2][2]) * (1.f / ONE)).getUnit();
}

void syncVehicle(Vehicle& vehicle, const CAR_DATA& car, bool gameTick, float fraction)
{
    const auto& box = car.hd.oBox;
    const bool present = car.controlType != CONTROL_TYPE_NONE && car.ap.carCos &&
                         box.length[0] > 0 && box.length[1] > 0 && box.length[2] > 0 &&
                         !ghost_mode && !(playerghost && car.controlType == CONTROL_TYPE_PLAYER);
    const Vector3 p = meters(box.location.vx, box.location.vy, box.location.vz);
    const bool nearby = present && std::any_of(scene->props.begin(), scene->props.end(), [&](const Prop& prop) {
        return prop.body->isActive() && (prop.body->getTransform().getPosition() - p).lengthSquare() < 12.f * 12.f;
    });
    if (!nearby && vehicle.body) {
        scene->world->destroyRigidBody(vehicle.body);
        scene->physics.destroyBoxShape(vehicle.shape);
        vehicle.body = nullptr;
    }
    if (!present) { vehicle.tracked = false; return; }

    if (gameTick || !vehicle.tracked) {
        const Transform pose(p, carOrientation(car.hd.where));
        // Discard history when a traffic slot is reused on another street.
        vehicle.previousTick = vehicle.tracked && (vehicle.currentTick.getPosition() - p).lengthSquare() < 36.f
                               ? vehicle.currentTick : pose;
        vehicle.currentTick = pose;
    }
    const Transform end = Transform::interpolateTransforms(vehicle.previousTick, vehicle.currentTick, fraction);
    if (nearby) {
        const bool continuous = vehicle.tracked && (vehicle.previous.getPosition() - p).lengthSquare() < 36.f;
        const Transform& start = continuous ? vehicle.previous : end;
        const Vector3 extents = meters(box.length[0], box.length[1], box.length[2]);
        if (!vehicle.body) {
            vehicle.body = scene->world->createRigidBody(start);
            vehicle.body->setType(rp::BodyType::KINEMATIC);
            vehicle.shape = scene->physics.createBoxShape(extents);
            auto* c = vehicle.body->addCollider(vehicle.shape, Transform::identity());
            c->setCollisionCategoryBits(carGroup);
            c->setCollideWithMaskBits(propGroup);
            c->getMaterial().setBounciness(0.10f);
            c->getMaterial().setFrictionCoefficient(0.45f);
        } else if (vehicle.shape->getHalfExtents() != extents) vehicle.shape->setHalfExtents(extents);
        if (vehicle.body->getTransform() != start) vehicle.body->setTransform(start);
        vehicle.body->setLinearVelocity((end.getPosition() - start.getPosition()) / physicsStep);
        const Quaternion turn = end.getOrientation() * start.getOrientation().getInverse();
        vehicle.body->setAngularVelocity(turn.getVectorV() * ((turn.w < 0 ? -2.f : 2.f) / physicsStep));
    }
    vehicle.previous = end;
    vehicle.tracked = true;
}
} // namespace

void QuestResetProps()
{
    scene = std::make_unique<Scene>();
    std::fill_n(questMovedPropSlots, sizeof(questMovedPropSlots), 0);
}

bool QuestPropMovedAt(int region,unsigned index)
{
    return (questMovedPropSlots[index/8] & (1u<<(index&7))) &&
        scene && scene->moved.count({index<unsigned(num_straddlers) ? -1 : region,index});
}

bool QuestPropMovedInResidentRegion(unsigned index)
{
    return scene && scene->moved.count({sourceRegion(index), index});
}

static PropShape& propShape(const CELL_OBJECT& object, MODEL* model) {
    auto& shape = scene->shapes[object.type];
    if (!shape.shape)
        shape = makeShape(model);
    return shape;
}

static Transform propPose(const CELL_OBJECT& object) {
    return {meters(object.pos.vx, -object.pos.vy, object.pos.vz),
            Quaternion::fromEulerAngles(0, object.yang * (6.2831853f / 64), 0)};
}

static rp::RigidBody* addBody(const CELL_OBJECT& object, MODEL* model, unsigned eventId = 0) {
    const auto& shape = propShape(object, model);
    auto* body = scene->world->createRigidBody(propPose(object));
    auto* c = body->addCollider(shape.shape, Transform(shape.offset, Quaternion::identity()));
    c->setCollisionCategoryBits(propGroup);
    c->getMaterial().setMassDensity(180.f); // Effective bulk density of hollow street furniture, kg/m³.
    c->getMaterial().setBounciness(0.16f);
    c->getMaterial().setFrictionCoefficient(0.62f);
    body->updateMassPropertiesFromColliders();
    body->setAngularDamping(0.12f);
    scene->props.push_back({object.type, body, {}, {}, eventId});
    scene->refreshScenery = true;
    return body;
}

unsigned QuestPlaceRoadCone(const VECTOR& road, int yaw) {
    if (!scene || roadConeModel < 0)
        return 0;
    const auto type = static_cast<u_short>(roadConeModel);
    CELL_OBJECT cone{{road.vx, -road.vy - roadConeBase, road.vz}, 0,
                     static_cast<u_char>(((yaw + 32) >> 6) & 63), type};
    const unsigned handle = ++scene->nextEventProp;
    addBody(cone, modelpointers[type], handle);
    return handle;
}

unsigned QuestPlaceEventCrate(const VECTOR& position, int yaw, const VECTOR& velocity, float spin) {
    if (!scene)
        return 0;
    auto& shape = scene->shapes[eventCrateModel];
    if (!shape.shape)
        shape.shape = scene->physics.createBoxShape(meters(33, 27, 27));
    auto* body = scene->world->createRigidBody({meters(position.vx, position.vy, position.vz),
                                                Quaternion::fromEulerAngles(0, yaw * (6.2831853f / 4096), 0)});
    auto* collider = body->addCollider(shape.shape, Transform::identity());
    collider->setCollisionCategoryBits(propGroup);
    collider->getMaterial().setMassDensity(330.f);
    collider->getMaterial().setFrictionCoefficient(.53f);
    collider->getMaterial().setBounciness(.13f);
    body->updateMassPropertiesFromColliders();
    body->setAngularDamping(.23f);
    body->setLinearVelocity(meters(velocity.vx, velocity.vy, velocity.vz));
    body->setAngularVelocity({spin * .51f, spin, -spin * .64f});
    scene->props.push_back({eventCrateModel, body, {}, {}, ++scene->nextEventProp});
    scene->refreshScenery = true;
    return scene->nextEventProp;
}
bool QuestFindEventProp(unsigned handle, VECTOR& out) {
    if (handle && scene)
        for (const auto& p : scene->props)
            if (p.eventId == handle) {
                const auto v = p.body->getTransform().getPosition() * scene->unitsPerMetre;
                out = {int(v.x), int(v.y), int(v.z)};
                return true;
            }
    return false;
}
void QuestRemoveEventProp(unsigned handle) {
    if (!handle || !scene)
        return;
    auto& props = scene->props;
    auto it = std::find_if(props.begin(), props.end(), [=](const auto& p) { return p.eventId == handle; });
    if (it != props.end()) {
        scene->world->destroyRigidBody(it->body);
        props.erase(it);
    }
}

bool QuestHitCourseCone(int modelType, const VECTOR& position, const VECTOR& velocity) {
    if (!scene || unsigned(modelType) >= MAX_MODEL_SLOTS) return false;
    auto* model = modelpointers[modelType];
    if (!model || !model->num_vertices || !model->num_polys) return false;
    CELL_OBJECT cone{{position.vx, position.vy, position.vz}, 0,
                     static_cast<u_char>(((position.pad + 32) >> 6) & 63), static_cast<u_short>(modelType)};
    auto* body = addBody(cone, model);
    if (GameType == GAME_TRAILBLAZER)
        scene->props.back().expires = scene->frame + drivePhysicsHz;
    // The car reports road units per game tick. The solver takes metres per second.
    const Vector3 speed = meters(velocity.vx, 0, velocity.vz) * float(driveGameHz);
    body->setLinearVelocity(speed * .65f + Vector3(0, std::min(4.f, speed.length() * .20f), 0));
    body->setAngularVelocity(Vector3(speed.z, 0, -speed.x) * .65f);
    return true;
}

bool QuestWakeStreetProp(const CELL_OBJECT& object) {
    if (!scene)
        return false;
    const auto key = std::make_tuple(object.pos.vx, object.pos.vz, int(object.type));
    if (scene->looseStreetProps.count(key))
        return true;
    auto* model = modelpointers[object.type];
    if (!model || !model->num_vertices || !model->num_polys)
        return false;
    for (int i = 0; i < MAX_CARS; ++i) {
        const auto& car = car_data[i];
        if (car.controlType == CONTROL_TYPE_NONE)
            continue;
        const auto& pos = car.hd.where.t;
        if (std::abs(pos[0] - object.pos.vx) > 640 || std::abs(pos[2] - object.pos.vz) > 640 ||
            std::abs(pos[1] + object.pos.vy) > 280)
            continue;
        addBody(object, model);
        scene->looseStreetProps.insert(key);
        return true;
    }
    return false;
}

void QuestDrawStreetProp(const CELL_OBJECT& object) {
    auto* model = modelpointers[object.type];
    if (!model || !model->num_polys || !QuestEyeSphereInView(object.pos, model->bounding_sphere))
        return;
    VECTOR eye{};
    VecSubtract(&eye, &object.pos, &camera_position);
    Apply_Inv_CameraMatrix(&eye);
    MATRIX rotation = identity;
    RotMatrixY(object.yang * 64, &rotation);
    RenderModel(model, &rotation, &eye, 0, 0, 0, object.yang);
}

static bool markMoved(const PACKED_CELL_OBJECT* packed) {
    const unsigned index = packed - cell_objects;
    if (!scene->moved.emplace(sourceRegion(index), index).second) return false;
    questMovedPropSlots[index / 8] |= 1u << (index % 8);
    return true;
}

void QuestInitPropModels() {
    roadConeModel = -1;
    crateModels = {-1, -1};
    for (const char* name : {"CONE_TASTIC", "CONE1_TASTIC", "GREENCONE"}) {
        const int type = FindModelIdxWithName(name);
        if (type < 0) continue;
        MODEL* model = modelpointers[type];
        if (!model || !model->num_vertices || !model->num_polys) continue;
        const auto* vertices = GET_MODEL_DATA(SVECTOR, model, vertices);
        roadConeModel = type;
        roadConeBase = std::max_element(vertices, vertices + model->num_vertices,
            [](const SVECTOR& a, const SVECTOR& b) { return a.vy < b.vy; })->vy;
        break;
    }
    if (IsDriver1City(GameLevel))
        crateModels = {FindModelIdxWithName("BOX_TASTIC"), FindModelIdxWithName("CRATE_TASTIC")};
}

static bool isMapCrate(int type) {
    return type == crateModels[0] || type == crateModels[1];
}

static bool adjacentTiers(const rp::AABB& a, const rp::AABB& b) {
    const auto& lo = a.getMin();
    const auto& hi = a.getMax();
    const auto& otherLo = b.getMin();
    const auto& otherHi = b.getMax();
    if (lo.x >= otherHi.x || hi.x <= otherLo.x || lo.z >= otherHi.z || hi.z <= otherLo.z) return false;
    // A pyramid can straddle a kerb. Its two supports can differ in height.
    const float gap = .25f * std::min(hi.y - lo.y, otherHi.y - otherLo.y);
    return std::abs(lo.y - otherHi.y) <= gap || std::abs(hi.y - otherLo.y) <= gap;
}

static void activateCrateStack(const rp::RigidBody& body) {
    // Include the remaining supports as well as the upper tiers so the solver
    // can keep a supported crate in place or tip it as the lower crate moves.
    std::vector<rp::AABB> pending{body.getCollider(0)->getWorldAABB()};
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto bounds = pending[i];
        const auto centre = bounds.getCenter() * scene->unitsPerMetre;
        const int cx = (int(centre.x) + units_across_halved) / MAP_CELL_SIZE;
        const int cz = (int(centre.z) + units_down_halved) / MAP_CELL_SIZE;
        for (int z = std::max(0, cz-1); z <= std::min(cells_down-1, cz+1); ++z) {
            for (int x = std::max(0, cx-1); x <= std::min(cells_across-1, cx+1); ++x) {
                CELL_ITERATOR it{};
                for (auto* packed = GetFirstPackedCop(x, z, &it, 0); packed; packed = GetNextPackedCop(&it)) {
                    CELL_OBJECT other{};
                    QuickUnpackCellObject(packed, &it.nearCell, &other);
                    if (!isMapCrate(other.type)) continue;
                    auto* model = modelpointers[other.type];
                    if (!model || !model->num_vertices || !model->num_polys) continue;
                    const auto& shape = propShape(other, model);
                    const Transform pose = propPose(other) * Transform(shape.offset, Quaternion::identity());
                    const auto next = shape.shape->computeTransformedAABB(pose);
                    if (!adjacentTiers(bounds, next) || !markMoved(packed)) continue;
                    addBody(other, model);
                    pending.push_back(next);
                }
            }
        }
    }
}

bool QuestDislodgeProp(const CELL_OBJECT& object, const PACKED_CELL_OBJECT* packed,
                       const CRET2D& contact, const LONGVECTOR4& pointVelocity)
{
    MODEL* model = modelpointers[object.type];
    if (!scene || !model->num_vertices || !model->num_polys) return false;
    if (packed && !markMoved(packed)) return false;
    auto* body = addBody(object, model);
    if (packed && isMapCrate(object.type)) activateCrateStack(*body);
    const auto& shape = scene->shapes[object.type];
    // Driver can register a corner hit between our substeps. Resolve that
    // first contact at the measured point; later contacts use the solver.
    const auto bounds = shape.shape->getLocalBounds();
    const Vector3 hit = body->getLocalPoint(meters(contact.hit.vx, -contact.hit.vy, contact.hit.vz)) - shape.offset;
    const Vector3 arm = Vector3::max(bounds.getMin(), Vector3::min(hit, bounds.getMax())) +
                        shape.offset - body->getLocalCenterOfMass();
    const Vector3 normal = body->getLocalVector(Vector3(-contact.surfNormal.vx, 0, -contact.surfNormal.vz) / ONE);
    const Vector3 velocity = body->getLocalVector(meters(pointVelocity[0], pointVelocity[1], pointVelocity[2]) * (float(driveGameHz) / ONE));
    const float closing = std::max(0.f, velocity.dot(normal));
    const Vector3 lever = arm.cross(normal), inertia = body->getLocalInertiaTensor();
    const Vector3 invI(1 / inertia.x, 1 / inertia.y, 1 / inertia.z);
    const float normalImpulse = closing / (1 / body->getMass() + lever.dot(lever * invI));
    const Vector3 tangent = velocity - normal * closing;
    Vector3 impulse = normal * normalImpulse;
    if (tangent.lengthSquare() > 0.0001f) {
        const Vector3 direction = tangent.getUnit(), t = arm.cross(direction);
        impulse += direction * std::min(0.45f * normalImpulse, tangent.length() / (1 / body->getMass() + t.dot(t * invI)));
    }
    body->setLinearVelocity(body->getWorldVector(impulse) / body->getMass());
    body->setAngularVelocity(body->getWorldVector(arm.cross(impulse) * invI));
    return true;
}

void QuestStepProps(bool gameTick, float fraction)
{
    if (!scene) return;
    ++scene->frame;
    auto& props = scene->props;
    props.erase(std::remove_if(props.begin(), props.end(), [](const Prop& prop) {
        if (!prop.expires || scene->frame < prop.expires) return false;
        scene->world->destroyRigidBody(prop.body);
        return true;
    }), props.end());
    const Vector3 playerPosition = meters(MainPlayer.pos[0], MainPlayer.pos[1], MainPlayer.pos[2]);
    bool simulate = false;
    const bool refresh = scene->refreshScenery || scene->frame % (drivePhysicsHz / 6) == 0;
    std::set<std::pair<int, int>> obstacleCells;
    for (auto& prop : scene->props) {
        auto* body = prop.body;
        const Vector3 p = body->getTransform().getPosition();
        const int x = std::lround(p.x * scene->unitsPerMetre), z = std::lround(p.z * scene->unitsPerMetre);
        const bool near = (p - playerPosition).lengthSquare() < simulationRadius * simulationRadius && roadResident(x, z);
        if (near != body->isActive()) {
            if (!near) {
                prop.suspendedLinear = body->getLinearVelocity();
                prop.suspendedAngular = body->getAngularVelocity();
            }
            body->setIsActive(near);
            if (near) {
                body->setLinearVelocity(prop.suspendedLinear);
                body->setAngularVelocity(prop.suspendedAngular);
            }
        }
        if (!near) continue;
        simulate = true;
        const int tx = int(std::floor((x - 512.f) / roadTile)), tz = int(std::floor((z - 512.f) / roadTile));
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                supportTile(tx + dx, tz + dz, std::lround(p.y * scene->unitsPerMetre));
        if (refresh) {
            const int cx = (x + units_across_halved) / MAP_CELL_SIZE, cz = (z + units_down_halved) / MAP_CELL_SIZE;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) obstacleCells.emplace(cx + dx, cz + dz);
        }
    }
    if (refresh) {
        for (auto [cx, cz] : obstacleCells) loadObstacles(cx, cz);
        for (auto it = scene->obstacles.begin(); it != scene->obstacles.end();) {
            if (it->second.lastUsed != scene->frame) {
                if (it->second.body) scene->world->destroyRigidBody(it->second.body);
                it = scene->obstacles.erase(it);
            } else ++it;
        }
        scene->refreshScenery = false;
    }
    for (int i = 0; i < MAX_CARS; ++i) syncVehicle(scene->cars[i], car_data[i], gameTick, fraction);
    for (auto it = scene->ground.begin(); it != scene->ground.end();) {
        if (it->second.lastUsed != scene->frame) {
            scene->world->destroyRigidBody(it->second.body);
            it = scene->ground.erase(it);
        } else ++it;
    }
    if (simulate)
        for (int i = 0; i < 2; ++i) scene->world->update(physicsStep / 2);
}

void QuestDrawProps()
{
    if (!scene) return;
    for (const auto& prop : scene->props) {
        const auto& pose = prop.body->getTransform();
        const Vector3 p = pose.getPosition();
        const VECTOR_NOPAD origin{int(std::lround(p.x * scene->unitsPerMetre)), int(std::lround(-p.y * scene->unitsPerMetre)), int(std::lround(p.z * scene->unitsPerMetre))};
        VECTOR eye{};
        VecSubtract(&eye, &origin, &camera_position);
        if (ABS(eye.vx) > 16000 || ABS(eye.vz) > 16000 || ABS(eye.vy) > 16000) continue;
        if (prop.model == eventCrateModel) {
            MATRIX rotation{};
            const auto basis = pose.getOrientation().getMatrix();
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    rotation.m[r][c] = std::lround(basis[r][c] * ((r == 1) != (c == 1) ? -ONE : ONE));
            QuestDrawStreetObject(StreetObject::crate, rotation, {origin.vx, origin.vy, origin.vz});
            continue;
        }
        MODEL* model = modelpointers[prop.model];
        if (!model->num_polys)
            continue;
        const Vector3 toCamera = meters(-eye.vx, eye.vy, -eye.vz);
        Apply_Inv_CameraMatrix(&eye);
        const int radius = model->bounding_sphere;
        const int extent = 2 * eye.vz + 3 * radius;
        if (eye.vz < -radius || ABS(eye.vx) > extent || ABS(eye.vy) > extent) continue;
        rp::Matrix3x3 basis = pose.getOrientation().getMatrix();
        const bool sprite = model->shape_flags & SHAPE_FLAG_SPRITE;
        if (sprite) {
            // Billboard about the physical pole axis, including when it lies on its side.
            const Vector3 up = basis.getColumn(1);
            const Vector3 right = toCamera.cross(up);
            if (right.lengthSquare() > 0.0001f) {
                const Vector3 x = right.getUnit(), z = x.cross(up);
                basis.setAllValues(x.x, up.x, z.x, x.y, up.y, z.y, x.z, up.z, z.z);
            }
        }
        MATRIX rotation{};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                rotation.m[r][c] = std::lround(basis[r][c] * ((r == 1) != (c == 1) ? -ONE : ONE));
        if (QuestDrawBreakableGlass(prop.model, rotation.m, eye)) continue;
        const int yaw = ratan2(rotation.m[0][2], rotation.m[2][2]) & 4095;
        RenderModel(model, &rotation, &eye, 0, sprite ? PLOT_NO_CULL : 0, 0, yaw >> 6);
    }
}
