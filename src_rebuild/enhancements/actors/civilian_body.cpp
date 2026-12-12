#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "driver2.h"
#include "C/cars.h"
#include "C/camera.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/dr2roads.h"
#include "C/players.h"
#include "C/debris.h"
#include "C/draw.h"
#include "C/motion_c.h"
#include "C/pedest.h"
#include "C/system.h"
#include "C/texture.h"
#include "civilian_body.h"
#include "actor_appearance.h"
#include "C/traffic_distances.h"
#include "scenery.h"
#include "streets.h"
#include "street_jobs.h"
#include "street_events.h"
#include "world_quad.h"

namespace {
using Point = JobPoint;
float dot(Point a, Point b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Point cross(Point a, Point b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Point unit(Point a, Point fallback) {
    const float length2 = dot(a, a);
    return length2 > .0001f ? a * (1.f / std::sqrt(length2)) : fallback;
}
Point point(const SVECTOR &p) { return {float(p.vx), float(p.vy), float(p.vz)}; }

enum Part {
    Chest,
    Neck,
    Head,
    LeftArm,
    LeftForearm,
    LeftHand,
    RightArm,
    RightForearm,
    RightHand,
    LeftThigh,
    LeftCalf,
    LeftShoe,
    RightThigh,
    RightCalf,
    RightShoe,
    Pelvis,
    PartCount
};
enum Material { Shirt, Sleeve, Skin, Trousers, Face, Shoe, MaterialCount };
// Part indices 0..14 also index the endpoint pairs in the original civilian motion clips.
constexpr int tannerSlot[] = {0, 14, -1, 8, 9, 10, 2, 3, 4, 11, 12, 7, 5, 6, 13, 15};
constexpr Material material[] = {Shirt, Skin,     Face,     Sleeve, Skin,     Skin,     Sleeve, Skin,
                                 Skin,  Trousers, Trousers, Shoe,   Trousers, Trousers, Shoe,   Trousers};

const TEXTURE_DETAILS *const textures[MaterialCount] = {&chest1_texture, &arm1_texture,   &forearm1_texture,
                                                        &jeans_texture,  &texturePedHead, nullptr};

struct Vertex {
    Point offset;
    UV_INFO cloth;
};
struct Polygon {
    std::array<unsigned char, 4> index;
    std::array<UV_INFO, 4> uv;
    int page, texture;
    Point normal;
};
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<Polygon> faces;
    size_t first, firstFace;
};
std::array<Mesh, PartCount> meshes;
size_t vertexCount, faceCount;
float renderFraction = 1.f;

struct PreviousStep {
    const char *motion{};
    int type{}, model{}, frame{}, headTurn{};
    VECTOR_NOPAD position{};
    SVECTOR direction{};
};

struct Stance {
    float standing{}, left{}, right{};
    bool operator==(const Stance& b) const { return standing == b.standing && left == b.left && right == b.right; }
};
struct Pose {
    int born = -1;
    unsigned umbrellaStyle{};
    const char *motion{};
    PreviousStep previous;
    int firstFrame{}, lastFrame{}, type{}, model{}, shape{}, headTurn{};
    float fraction{};
    int loopKeys{};
    StreetPerformance performance{};
    std::vector<JobFace> jobFaces;
    bool hasStance{};
    Stance previousStance, currentStance, renderedStance;
    std::vector<Point> vertices;
    std::vector<unsigned char> shade;
};
std::array<Pose, MAX_PEDESTRIANS> poses;

// Express bind vertices along the segment from parent to child. The Tanner parts have
// different pivots: legs are stored relative to the knee/ankle and arms lie in a T pose.
Point bindAxes(Part p, Point v) {
    if (p >= LeftArm && p <= RightHand)
        return {v.y, (p <= LeftHand ? v.x : -v.x), v.z};
    if (material[p] == Shoe)
        return {v.x, v.z, v.y};
    if (p == Head || p == Neck)
        return {v.x, -v.y, v.z};
    return v;
}

bool loadMesh(Part part, MODEL *model) {
    if (!model || !model->num_vertices || model->num_vertices > 255 || !model->num_polys)
        return false;
    Mesh &mesh = meshes[part];
    const auto *vertices = GET_MODEL_DATA(SVECTOR, model, vertices);
    Point lo = bindAxes(part, point(vertices[0])), hi = lo;
    for (int i = 0; i < model->num_vertices; ++i) {
        const Point p = bindAxes(part, point(vertices[i]));
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        mesh.vertices.push_back({p, {}});
    }
    const float length = hi.y - lo.y;
    if (length < 1.f)
        return false;
    // Centre each end independently. Some of the original meshes have asymmetric
    // local origins and would otherwise leave a gap at a bent elbow or knee.
    Point root{}, tip{};
    int roots = 0, tips = 0;
    for (const Vertex &v : mesh.vertices) {
        if (v.offset.y < lo.y + .18f * length) {
            root = root + v.offset;
            ++roots;
        }
        if (v.offset.y > hi.y - .18f * length) {
            tip = tip + v.offset;
            ++tips;
        }
    }
    root = root * (1.f / roots);
    tip = tip * (1.f / tips);
    for (auto &v : mesh.vertices) {
        const Point raw = v.offset;
        const float t = (raw.y - lo.y) / length;
        const Point centre = root + (tip - root) * t;
        v.offset = {raw.x - centre.x, t, raw.z - centre.z};
        if (part == Head)
            v.offset = {raw.x, raw.y / 38.f, raw.z}; // PEDHEAD1 pivots at the neck
        if (part == LeftHand || part == RightHand) {
            // The six-vertex Tanner palm is almost flat in bind pose. The civilian clips
            // contain fingertips but no wrist roll. Turn each palm slightly towards the thigh.
            const float thickness = v.offset.x * 2.4f;
            const float palm = v.offset.z;
            const float turn = part == LeftHand ? .7071f : -.7071f;
            v.offset.x = .7071f * thickness + turn * palm;
            v.offset.z = .7071f * palm - turn * thickness;
        }
        if (part == Pelvis) {
            // The trouser waist fits inside the shirt hem, including when the torso leans.
            const float waist = .76f + .24f * t;
            v.offset.x *= waist;
            v.offset.z *= waist;
        }
        if (material[part] != Face && material[part] != Shoe) {
            // Map only the opaque interior of the civilian sprite onto the solid mesh.
            const UV &uv = textures[material[part]]->coords;
            const float across = (raw.x - lo.x) / std::max(1.f, hi.x - lo.x);
            v.cloth = {static_cast<unsigned char>(uv.u0 + (uv.u1 - uv.u0) * (.18f + .64f * across)),
                       static_cast<unsigned char>(uv.v0 + (uv.v2 - uv.v0) * (.16f + .70f * t))};
        }
    }
    // Derive outward normals in segment space once. Pose scale along the segment is
    // close to its bind length, so the rigid part can rotate these normals as a group.
    auto local = [&](int index) {
        Point v = mesh.vertices[index].offset;
        v.y = (v.y - .5f) * length;
        return v;
    };
    auto *data = GET_MODEL_DATA(unsigned char, model, poly_block);
    for (int i = 0; i < model->num_polys; ++i) {
        const int type = *data & 31;
        if (type != 20 && type != 21)
            return false;
        const auto &f = *reinterpret_cast<const POLYFT4 *>(data);
        const bool tri = type == 20;
        Polygon face{{f.v0, f.v1, f.v2, tri ? f.v2 : f.v3},
                     {f.uv0, f.uv1, f.uv2, tri ? f.uv2 : f.uv3},
                     f.texture_set,
                     f.texture_id,
                     {}};
        for (auto index : face.index)
            if (index >= model->num_vertices)
                return false;
        if (material[part] != Face && material[part] != Shoe) {
            for (size_t j = 0; j < face.index.size(); ++j)
                face.uv[j] = mesh.vertices[face.index[j]].cloth;
        }
        Point a = local(f.v0), b = local(f.v1), c = local(f.v2);
        face.normal = unit(cross(b - a, c - a), {});
        if (dot(face.normal, a + b + c) < 0)
            face.normal = face.normal * -1.f;
        mesh.faces.push_back(face);
        data += PolySizes[type];
    }
    return true;
}

// Walking, running and dodging have 16 stored keys. The other civilian clips
// contain just one pose. The game advances animated clips over 31 logic ticks.
using Joints = std::array<Point, 30>;
constexpr int gaitTicks = 31, storedKeys = 16;

int motionFrame(const PEDESTRIAN &ped, int frame) {
    if (ped.pedType == OTHER_SPRITE)
        return frame;
    return ped.type >= PED_ACTION_CIVWALK && ped.type <= PED_ACTION_JUMP ? std::clamp(frame, 0, gaitTicks - 1)
                                                                         : 0;
}

int countLoopKeys(const PEDESTRIAN &ped) {
    const SVECTOR *first;
    const SVECTOR *end;
    SVECTOR startPose[30], endPose[30];
    if (ped.pedType == OTHER_SPRITE && (ped.type == PED_ACTION_WALK || ped.type == PED_ACTION_RUN)) {
        QuestCharacterJoints(ped, 0, startPose);
        QuestCharacterJoints(ped, storedKeys - 1, endPose);
        first = startPose;
        end = endPose;
    } else if (ped.pedType == CIVILIAN && (ped.type == PED_ACTION_CIVWALK || ped.type == PED_ACTION_CIVRUN)) {
        first = reinterpret_cast<const SVECTOR *>(ped.motion);
        end = first + (storedKeys - 1) * 30;
    } else
        return 0;
    const bool closed = std::equal(first, first + 30, end, [](const SVECTOR &a, const SVECTOR &b) {
        return a.vx == b.vx && a.vy == b.vy && a.vz == b.vz;
    });
    return closed ? storedKeys - 1 : storedKeys;
}

struct KeyPair {
    int first, last;
    float fraction;
};
KeyPair motionKeys(const PEDESTRIAN &ped, int first, int last, float fraction, int loopKeys) {
    const bool scripted = ped.pedType == OTHER_SPRITE;
    if (scripted && (!loopKeys || (ped.flags & 4)))
        return {first, last, fraction};
    const int ticks = scripted ? storedKeys : gaitTicks;
    int step = last - first;
    if (loopKeys && step == 1 - ticks)
        step = 1;
    if (loopKeys && step == ticks - 1)
        step = -1;
    const float tick = first + step * fraction;
    // Both clip formats can repeat the first key at the end. Traverse each distinct
    // key at a uniform rate, including the closing segment, in the original game time.
    const float key = loopKeys ? tick * (float(loopKeys) / ticks) : tick * .5f;
    const int base = int(std::floor(key));
    if (loopKeys) {
        const int index = (base + loopKeys) % loopKeys;
        return {index, (index + 1) % loopKeys, key - base};
    }
    return {base, ped.type == PED_ACTION_JUMP ? std::min(base + 1, storedKeys - 1) : base, key - base};
}

Joints sampleJoints(const PEDESTRIAN &ped, KeyPair keys) {
    Joints result;
    const SVECTOR *a;
    const SVECTOR *b;
    SVECTOR startPose[30], endPose[30];
    if (ped.pedType == OTHER_SPRITE) {
        QuestCharacterJoints(ped, keys.first, startPose);
        a = b = startPose;
        if (keys.first != keys.last && keys.fraction != 0.f) {
            QuestCharacterJoints(ped, keys.last, endPose);
            b = endPose;
        }
    } else {
        const auto *data = reinterpret_cast<const SVECTOR *>(ped.motion);
        a = data + keys.first * 30;
        b = data + keys.last * 30;
    }
    const float height = ped.pedType == CIVILIAN && (ped.flags & 0x8000) ? .5f : 1.f;
    for (size_t i = 0; i < result.size(); ++i) {
        const Point from = point(a[i]);
        result[i] = from + (point(b[i]) - from) * keys.fraction;
        result[i].y *= height;
    }
    return result;
}

// Local joint pairs run from the distal end to the parent, with -Z forwards.
void applyStance(Joints& joints, Stance stance, float height) {
    if (!stance.standing) return;
    auto segment = [&](Part part, Point root, Point tip) {
        tip.y *= height;
        root.y *= height;
        auto blend = [&](int i, Point target) { joints[i] = joints[i] + (target - joints[i]) * stance.standing; };
        blend(2 * part, tip);
        blend(2 * part + 1, root);
    };
    const Point belt{0,-11,0}, collar{0,-82,-3}, chin{0,-96,-6};
    segment(Chest, belt, collar);
    segment(Neck, collar, chin);
    segment(Head, chin, {0,-132,-12});
    for (int side : {-1, 1}) {
        const bool left = side > 0;
        const float hand = left ? stance.left : stance.right;
        const Point shoulder{side * 27.f,-75,-3};
        const Point upper = unit({side * (.18f + .30f * hand), 1.f - .65f * hand, -.08f - .70f * hand}, {0,1,0});
        const Point lower = unit({side * (-.06f + .18f * hand), 1.f - 1.75f * hand, -.20f - .9f * hand}, {0,1,0});
        const Point elbow = shoulder + upper * 49.f, wrist = elbow + lower * 38.f;
        segment(left ? LeftArm : RightArm, shoulder, elbow);
        segment(left ? LeftForearm : RightForearm, elbow, wrist);
        segment(left ? LeftHand : RightHand, wrist, wrist + lower * 26.f);
        const Point hip{side * 14.f,-6,0}, knee{side * 16.f,56,-6};
        const Point ankle{side * 19.f,117,4}, toe{side * 22.f,126,-36};
        segment(left ? LeftThigh : RightThigh, hip, knee);
        segment(left ? LeftCalf : RightCalf, knee, ankle);
        segment(left ? LeftShoe : RightShoe, ankle, toe);
    }
}

void poseJobArms(Joints& joints, const StreetPerformance& job, std::vector<JobFace>& faces) {
    if (job.job == StreetJob::none && !job.umbrella) {
        faces.clear();
        return;
    }
    if (job.job == StreetJob::porter || job.job == StreetJob::carryParcel) {
        // Keep the soles planted when the carrier crouches to set down the box.
        const float bend = job.job == StreetJob::porter ? QuestDelivery(job.tick).bend : job.bend;
        for (int i = 0; i < 18; ++i)
            joints[i] = joints[i] + Point{0, 72 * bend, -30 * bend};
        for (Part thigh : {LeftThigh, RightThigh}) {
            joints[2 * thigh + 1].y += 59 * bend;
            joints[2 * thigh] = joints[2 * thigh] + Point{0, 17 * bend, -22 * bend};
            joints[2 * (thigh + 1) + 1] = joints[2 * thigh];
        }
    }
    const Point shoulders = (joints[7] + joints[13]) * .5f;
    auto grip = QuestBuildJobArt(job, shoulders, faces);
    if (job.umbrella) {
        grip.left = QuestBuildUmbrella(faces, shoulders, job.umbrella);
        grip.leftWeight = 1.f;
    }
    for (Part arm : {LeftArm, RightArm}) {
        const bool left = arm == LeftArm;
        const float weight = left ? grip.leftWeight : grip.rightWeight;
        if (weight <= 0)
            continue;
        const Point target = left ? grip.left : grip.right, root = joints[2 * arm + 1];
        const Point reach = target - root, axis = unit(reach, {0, 0, -1});
        const float length = std::clamp(std::sqrt(dot(reach, reach)) - 9.f, 12.f, 90.f);
        // Two-link IK: preserve upper-arm and forearm lengths at the work grips.
        const float along = (49.f * 49.f - 42.f * 42.f + length * length) / (2 * length);
        const Point pole{left ? 1.f : -1.f, .85f, .22f};
        const Point elbow =
            root + axis * along +
            unit(pole - axis * dot(axis, pole), {0, 1, 0}) * std::sqrt(std::max(0.f, 49.f * 49.f - along * along));
        const Point wrist = root + axis * length;
        const Point targets[] = {elbow, root, wrist, elbow, wrist + unit(target - wrist, axis) * 19.f, wrist};
        for (int i = 0; i < 6; ++i) {
            auto& j = joints[2 * arm + i];
            j = j + (targets[i] - j) * weight;
        }
    }
}

void poseBody(Pose& pose, const PEDESTRIAN& ped, int first, int last, float fraction, int headTurn, Stance stance,
              const StreetPerformance& job) {
    const int shape = ped.flags & (ped.pedType == OTHER_SPRITE ? 0xc004 : 0xc000);
    if (first == last || fraction == 1.f) {
        first = last;
        fraction = 1.f;
    }
    const bool sameClip = pose.motion == ped.motion && pose.type == ped.type && pose.model == ped.pedType;
    if (sameClip && pose.firstFrame == first && pose.lastFrame == last && pose.fraction == fraction &&
        pose.shape == shape && pose.headTurn == headTurn && pose.renderedStance == stance &&
        pose.performance.job == job.job && pose.performance.tick == job.tick &&
        pose.performance.attention == job.attention && pose.performance.bend == job.bend &&
        pose.performance.umbrella == job.umbrella)
        return;
    if (!sameClip)
        pose.loopKeys = countLoopKeys(ped);
    pose.motion = ped.motion;
    pose.firstFrame = first;
    pose.lastFrame = last;
    pose.fraction = fraction;
    pose.type = ped.type;
    pose.model = ped.pedType;
    pose.shape = shape;
    pose.headTurn = headTurn;
    pose.renderedStance = stance;
    pose.performance = job;
    auto joints = sampleJoints(ped, motionKeys(ped, first, last, fraction, pose.loopKeys));
    applyStance(joints, stance, shape & 0x8000 ? .5f : 1.f);
    poseJobArms(joints, job, pose.jobFaces);
    const float width = shape & 0x8000 ? .72f : shape & 0x4000 ? 1.27f : 1.f;
    const Point across = unit(joints[7] - joints[13], {1, 0, 0});
    const Point down = unit(joints[1] - joints[0], {0, 1, 0});
    const Point back = unit(cross(across, down), {0, 0, 1});
    for (int i = 0; i < PartCount; ++i) {
        const auto part = static_cast<Part>(i);
        Point start, end;
        if (part == Pelvis) {
            start = joints[1] - down * 2.f;
            end = (joints[19] + joints[25]) * .5f + down * 17.f;
        } else {
            start = joints[i * 2 + 1];
            end = joints[i * 2];
            if (part == Chest)
                std::swap(start, end); // chest mesh runs from collar to belt
        }
        const bool hand = part == LeftHand || part == RightHand;
        const Point span = end - start;
        Point axis = unit(span, down);
        const bool hitch = part == RightHand && job.job == StreetJob::hitchhiker;
        if (hand) {
            // The mocap end marker tracks the curled fingertips, not a rigid palm.
            // Seat the hand at the forearm joint, including scripted and seated clips.
            const Part forearm = part == LeftHand ? LeftForearm : RightForearm;
            start = joints[forearm * 2];
            const Point lower = start - joints[forearm * 2 + 1];
            const Point along = unit(lower, axis);
            if (part != LeftHand || !job.umbrella)
                axis = unit(along + (axis - along * dot(axis, along)) * .14f, along);
            const float length = std::clamp(std::sqrt(dot(lower, lower)) * .50f, 9.f, 22.f);
            end = start + axis * (length * (1.f - (hitch ? .37f * job.attention : 0.f)));
            if (hitch && job.attention > .12f)
                QuestBuildHitchThumb(pose.jobFaces, start + (end - start) * .64f, job.attention);
        }
        Point side = unit(across - axis * dot(across, axis), unit(cross(axis, back), {1, 0, 0}));
        Point depth = unit(cross(side, axis), back);
        // A head pointing up and a foot pointing forwards reverse the third axis
        // relative to a downward leg. Foot bind depth represents sole thickness.
        if (part == Neck || part == Head)
            depth = depth * -1.f;
        if (part == Head && headTurn) {
            const float a = -headTurn * (6.2831853f / 4096.f);
            const Point turned = side * std::cos(a) - depth * std::sin(a);
            depth = side * std::sin(a) + depth * std::cos(a);
            side = turned;
        }
        if (part != Head) {
            // Extend past joint centres so the rigid pieces meet at the inside of a bend.
            start = start - axis * (material[i] == Shoe ? 8.f : 3.f);
            if (!hand)
                end = end + axis * 3.f;
        }
        const Mesh &mesh = meshes[i];
        // Soft overhead light preserves the painted face and clothing colours.
        const Point vertical{side.y, axis.y, depth.y};
        for (size_t k = 0; k < mesh.faces.size(); ++k) {
            const float facing = dot(vertical, mesh.faces[k].normal);
            pose.shade[mesh.firstFace + k] = static_cast<unsigned char>(232.f - 20.f * facing);
        }
        const Point segment = end - start;
        for (size_t k = 0; k < mesh.vertices.size(); ++k) {
            const auto p = mesh.vertices[k].offset;
            pose.vertices[mesh.first + k] = start + segment * p.y + (side * p.x + depth * p.z) * width;
        }
    }
}

struct Surface {
    unsigned short page, clut;
};
Surface surface(const TEXTURE_DETAILS &t, int palette) {
    return {t.tpageid, GetPedestrianClut(t, palette)};
}
} // namespace

void QuestInitCivilianBodies() {
    meshes = {};
    vertexCount = faceCount = 0;
    for (int i = 0; i < PartCount; ++i) {
        MODEL *m = i == Head ? gPed1HeadModelPtr : pmTannerModels[tannerSlot[i]];
        if (!loadMesh(static_cast<Part>(i), m)) {
            Mesh &mesh = meshes[i];
            mesh = {};
            // A partial city model pack can be missing a body part. Fit a closed
            // rectangular mesh between the same animated joints in that case.
            constexpr float widths[] = {27, 6, 13, 8, 7, 5, 8, 7, 5, 12, 9, 8, 12, 9, 8, 23};
            constexpr float depths[] = {17, 6, 13, 8, 6, 4, 8, 6, 4, 13, 9, 4, 13, 9, 4, 16};
            const auto *texture = material[i] == Shoe ? &jeans_texture : textures[material[i]];
            const UV &uv = texture->coords;
            const auto u = static_cast<unsigned char>((uv.u0 + uv.u1) / 2);
            const auto v = static_cast<unsigned char>((uv.v0 + uv.v2) / 2);
            for (int j = 0; j < 8; ++j)
                mesh.vertices.push_back(
                    {{(j & 1 ? 1 : -1) * widths[i], float((j >> 1) & 1), (j & 4 ? 1 : -1) * depths[i]},
                     {u, v}});
            constexpr unsigned char sides[][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4},
                                                  {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}};
            constexpr Point normals[] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}};
            for (int j = 0; j < 6; ++j) {
                Polygon face{};
                std::copy_n(sides[j], 4, face.index.begin());
                face.uv.fill({u, v});
                face.page = -1;
                face.normal = normals[j];
                mesh.faces.push_back(face);
            }
        }
        auto &mesh = meshes[i];
        mesh.first = vertexCount;
        vertexCount += mesh.vertices.size();
        mesh.firstFace = faceCount;
        faceCount += mesh.faces.size();
    }
    for (auto &p : poses) {
        p = {};
        p.vertices.resize(vertexCount);
        p.shade.resize(faceCount);
    }
}

void QuestResetCivilianSlot(const PEDESTRIAN &ped) {
    const unsigned slot = unsigned(&ped - pedestrians);
    auto &pose = poses[slot];
    // Make one repeatable wardrobe choice per spawn without consuming simulation RNG.
    unsigned seed = unsigned(FrameCnt) * 0x9e3779b9u + slot;
    seed = (seed ^ (seed >> 16)) * 0x21f0aaadu;
    seed = (seed ^ (seed >> 15)) * 0x735a2d97u;
    seed ^= seed >> 15;
    pose.umbrellaStyle = (seed & 1u) ? 1u + ((seed >> 1) & 3u) : 0u;
    pose.born = FrameCnt;
    pose.previous = {};
    pose.hasStance = false;
    pose.previousStance = pose.currentStance = {};
    pose.motion = nullptr;
}

void QuestCaptureCivilianStep() {
    for (auto *p = pUsedPeds; p; p = p->pNext) {
        if (p->pedType == CIVILIAN || p->pedType == OTHER_SPRITE)
            poses[p - pedestrians].previous = {p->motion,   p->type,     p->pedType, p->frame1,
                                               p->head_rot, p->position, p->dir};
    }
}

void QuestStepCivilianStances() {
    for (auto* p = pUsedPeds; p; p = p->pNext) {
        auto& pose = poses[p - pedestrians];
        // Slot allocation precedes placement. Sample the finished spawn once on the game tick.
        if (pose.born == FrameCnt)
            pose.born = QuestAppearance::spawnFrame(p->position.vx, p->position.vz);
        const bool gait = p->pedType == CIVILIAN && (p->type == PED_ACTION_CIVWALK || p->type == PED_ACTION_CIVRUN);
        if (!gait || p->fpAgitatedState) {
            pose.hasStance = false;
            pose.previousStance = pose.currentStance = {};
            continue;
        }
        Stance target{p->speed == 0 ? 1.f : 0.f};
        if (target.standing) QuestConversationGesture(*p, target.left, target.right);
        if (!pose.hasStance) pose.currentStance = target;
        pose.hasStance = true;
        pose.previousStance = pose.currentStance;
        auto ease = [](float from, float to) { return from + std::clamp(to - from, -.16f, .16f); };
        pose.currentStance = {ease(pose.previousStance.standing, target.standing),
                              ease(pose.previousStance.left, target.left), ease(pose.previousStance.right, target.right)};
    }
}

void QuestBeginCivilianFrame(float fraction) { renderFraction = fraction; }

static void drawPosedCivilian(const Pose& pose, const PEDESTRIAN& ped, const VECTOR& position, SVECTOR facing, int city) {
    MATRIX local, rotation;
    RotMatrixYXZ(&facing, &local);
    gte_MulMatrix0(&inv_camera_matrix, &local, &rotation);
    if (IsDriver1City(city))
        for (auto& row : rotation.m)
            for (auto& value : row) value = CityLength(city, value);
    const int pivot = (ped.flags & 0x8000) ? 60 : 130;
    // Scale the donor pose about its ground contact, including anything held in the hands.
    const int pelvisY = position.vy + pivot - CityLength(city, pivot);
    // Retain eye-space precision across the entire range where the game simulates people.
    const Point offset = {float(position.vx - camera_position.vx), float(pelvisY - camera_position.vy),
                          float(position.vz - camera_position.vz)};
    auto eyeAxis = [&](int n) {
        const auto &m = inv_camera_matrix.m[n];
        return (m[0] * offset.x + m[1] * offset.y + m[2] * offset.z) / 4096.f;
    };
    const Point origin = {eyeAxis(0), eyeAxis(1), eyeAxis(2)};
    const int shirt = ped.pallet & 15, jeans = ped.pallet >> 4;
    const Surface surfaces[MaterialCount] = {surface(chest1_texture, shirt),   surface(arm1_texture, shirt),
                                             surface(forearm1_texture, shirt), surface(jeans_texture, jeans),
                                             surface(texturePedHead, shirt),   surface(jeans_texture, 0)};
    const int colour = gNight ? 0x404040 : combointensity;
    for (int i = 0; i < PartCount; ++i) {
        const Mesh &mesh = meshes[i];
        QuestEyePoint eye[256];
        const auto &mat = surfaces[material[i]];
        for (size_t k = 0; k < mesh.vertices.size(); ++k) {
            const Point v = pose.vertices[mesh.first + k];
            auto axis = [&](int n) {
                const auto &m = rotation.m[n];
                return (m[0] * v.x + m[1] * v.y + m[2] * v.z) / 4096.f;
            };
            eye[k] = {origin.x + axis(0), origin.y + axis(1), origin.z + axis(2)};
        }
        for (size_t k = 0; k < mesh.faces.size(); ++k) {
            const auto &f = mesh.faces[k];
            const auto &a = eye[f.index[0]];
            const auto &b = eye[f.index[1]];
            const auto &c = eye[f.index[2]];
            const auto &d = eye[f.index[3]];
            if (std::max({a.z, b.z, c.z, d.z}) < 16)
                continue;
            auto &q =
                QuestAddWorldQuad(current->ot + std::clamp(int((a.z + b.z + c.z + d.z) / 32), 1, OTSIZE - 3));
            q.tpage = material[i] == Shoe && f.page >= 0 ? texture_pages[f.page] : mat.page;
            q.clut = material[i] == Shoe && f.page >= 0 ? texture_cluts[f.page][f.texture] : mat.clut;
            const int shade = pose.shade[mesh.firstFace + k];
            q.tag.pad0 = ((colour >> 16) & 255) * shade / 255;
            q.tag.pad1 = ((colour >> 8) & 255) * shade / 255;
            q.tag.pad2 = (colour & 255) * shade / 255;
            for (int j = 0; j < 4; ++j) {
                q.points[j] = eye[f.index[j]];
                const UV_INFO uv = f.uv[j];
                q.uv[j][0] = uv.u;
                q.uv[j][1] = uv.v;
            }
        }
    }
    if (!pose.jobFaces.empty())
        QuestDrawJobFaces(pose.jobFaces, rotation, {origin.x, origin.y, origin.z});
}

// The gallery supplies its own actors and animation clock. Displaying a clip
// must never create a gameplay pedestrian or consult a city seat or path.
void QuestPreviewCivilian(int slot, const PEDESTRIAN& ped, int first, int last, float fraction,
                          float standing, float left, float right, const StreetPerformance& job) {
    auto& pose = poses.at(slot);
    poseBody(pose, ped, first, last, fraction, ped.head_rot, {standing, left, right}, job);
    const VECTOR position{ped.position.vx, ped.position.vy, ped.position.vz};
    drawPosedCivilian(pose, ped, position, ped.dir, -1);
}

void QuestDrawCivilian(const PEDESTRIAN &ped) {
    auto &pose = poses[&ped - pedestrians];
    float amount = 1.f;
    if (ped.pedType == CIVILIAN) {
        const float d = std::hypot(float(ped.position.vx-MainPlayer.pos[0]), float(ped.position.vz-MainPlayer.pos[2]));
        const auto distances = CurrentTrafficDistances();
        amount = std::min(QuestAppearance::spawnEntrance(pose.born, FrameCnt-1+renderFraction),
                          QuestAppearance::inside(d, distances.pedestrianRange(), 12 * distances.metre()));
    }
    const auto opacity = QuestAppearance::opacity(amount);
    if (!opacity) return;
    QuestAppearance::Draw appearance(opacity);
    if (QuestEventDoorPose(ped,renderFraction)) return;
    if (!ped.motion || (ped.pedType == OTHER_SPRITE && ped.padId >= 0 && ped.padId == CurrentPlayerView &&
                        player[ped.padId].cameraView == 2))
        return;
    const auto &prev = pose.previous;
    const bool continuous = prev.motion && prev.model == ped.pedType &&
                            std::abs(ped.position.vx - prev.position.vx) < 1024 &&
                            std::abs(ped.position.vy - prev.position.vy) < 1024 &&
                            std::abs(ped.position.vz - prev.position.vz) < 1024;
    const float alpha = continuous ? renderFraction : 1.f;
    const int last = motionFrame(ped, ped.frame1);
    const int first = continuous && prev.motion == ped.motion && prev.type == ped.type
                          ? motionFrame(ped, prev.frame)
                          : last;
    auto angle = [alpha](int a, int b) { return short((a + std::lround(DIFF_ANGLES(a, b) * alpha)) & 4095); };
    auto mix = [alpha](float from, float to) { return from + (to - from) * alpha; };
    const auto& a = pose.previousStance;
    const auto& b = pose.currentStance;
    auto job = QuestStreetPerformance(ped, alpha);
    if (gWeather == WEATHER_RAIN && ped.pedType == CIVILIAN && !ped.fpAgitatedState &&
        (ped.type == PED_ACTION_CIVWALK || ped.type == PED_ACTION_CIVRUN || ped.type == PED_ACTION_CIVSIT) &&
        (job.job == StreetJob::none || job.job == StreetJob::hitchhiker))
        job.umbrella = pose.umbrellaStyle;
    poseBody(pose, ped, first, last, alpha, int(std::lround(mix(DIFF_ANGLES(0, prev.headTurn), DIFF_ANGLES(0, ped.head_rot)))),
             {mix(a.standing, b.standing), mix(a.left, b.left), mix(a.right, b.right)}, job);
    auto blend = [alpha](int a, int b) { return a + int(std::lround((b - a) * alpha)); };
    VECTOR position = {blend(prev.position.vx, ped.position.vx), blend(prev.position.vy, ped.position.vy),
                       blend(prev.position.vz, ped.position.vz)};
    SVECTOR facing = {angle(prev.direction.vx, ped.dir.vx), angle(prev.direction.vy, ped.dir.vy),
                      angle(prev.direction.vz, ped.dir.vz)};
    drawPosedCivilian(pose, ped, position, facing, GameLevel);
    if (pose.performance.job == StreetJob::porter)
        QuestDrawParcelStacks(ped, pose.performance);
    if (ped.pedType == CIVILIAN) {
        position.vy = -MapHeight(&position) - camera_position.vy;
        position.vx -= camera_position.vx;
        position.vz -= camera_position.vz;
        const auto shade = static_cast<unsigned char>(40 * opacity / 255);
        CVECTOR shadow = {shade, shade, shade};
        const int phase = (ped.frame1 & 15) * 2;
        RoundShadow(&position, &shadow, CityLength(GameLevel, phase < 8 ? phase + 80 : 112 - phase));
    }
}
