#include "driver2.h"
#include "street_jobs.h"
#include "world_quad.h"
#include "scenery.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/camera.h"
#include "ASM/rndrasm.h"
#include "C/draw.h"
#include <array>
#include "C/system.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float pi = 3.14159265f;
float ramp(float t, float a, float b) {
    const float s = std::clamp((t - a) / (b - a), 0.f, 1.f);
    return s * s * (3.f - 2.f * s);
}
float pulse(float t, float centre, float half) { return 1.f - ramp(std::abs(t - centre), 0.f, half); }

using P = JobPoint;
struct Brush {
    std::vector<JobFace>& faces;
    void quad(P a, P b, P c, P d, unsigned colour) { faces.push_back({{a, b, c, d}, colour}); }
    void box(P p, P half, unsigned front, unsigned top, unsigned side) {
        const P x{half.x, 0, 0}, y{0, half.y, 0}, z{0, 0, half.z};
        quad(p - x - y - z, p + x - y - z, p + x + y - z, p - x + y - z, front);
        quad(p + x - y + z, p - x - y + z, p - x + y + z, p + x + y + z, front);
        quad(p - x - y + z, p + x - y + z, p + x - y - z, p - x - y - z, top);
        quad(p - x + y - z, p + x + y - z, p + x + y + z, p - x + y + z, side);
        quad(p - x - y + z, p - x - y - z, p - x + y - z, p - x + y + z, side);
        quad(p + x - y - z, p + x - y + z, p + x + y + z, p + x + y - z, side);
    }
    void stick(P a, P b, float radius, unsigned colour) {
        P v = b - a;
        const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (len < .01f)
            return;
        v = v * (1.f / len);
        P u = std::abs(v.y) < .8f ? P{-v.z, 0, v.x} : P{0, v.z, -v.y};
        u = u * (radius / std::sqrt(u.x * u.x + u.y * u.y + u.z * u.z));
        P w{v.y * u.z - v.z * u.y, v.z * u.x - v.x * u.z, v.x * u.y - v.y * u.x};
        quad(a - u - w, b - u - w, b + u - w, a + u - w, colour);
        quad(a + u + w, b + u + w, b - u + w, a - u + w, colour);
        quad(a + u - w, b + u - w, b + u + w, a + u + w, colour);
        quad(a - u + w, b - u + w, b - u - w, a - u - w, colour);
    }
};

void newspaper(Brush& b, P fold, float flip) {
    for (float side : {-1.f, 1.f}) {
        P edge{side * 40.f, 2.f, -11.f};
        if (side > 0) {
            edge.x -= 29 * flip;
            edge.z += 26 * flip;
        }
        const P down{0, 46, -14}, across = edge * (1.f / 40.f);
        b.quad(fold, fold + edge, fold + edge + down, fold + down, side > 0 ? 0xcdcbb9 : 0xe2dece);
        // Print on the outward side of the folded paper.
        for (int row = 0; row < 5; row++) {
            P a = fold + down * ((5 + row * 7) / 46.f) + across * 4;
            a.z -= 1;
            const P w = across * (row == 0 ? 31.f : row % 2 ? 24.f : 28.f), h = down * (row == 0 ? .09f : .035f);
            b.quad(a, a + w, a + w + h, a + h, row == 0 ? 0x433d38 : 0x716c60);
        }
    }
}
} // namespace

bool QuestStreetJobActive(StreetJob job) {
    switch (job) {
    case StreetJob::sweeper:
    case StreetJob::reader:
    case StreetJob::photographer:
    case StreetJob::angler:
        return gTimeOfDay != TIME_NIGHT && gWeather != WEATHER_RAIN;
    default:
        return true;
    }
}

Delivery QuestDelivery(float tick) {
    const float cycle = std::fmod(tick, 560.f), t = std::fmod(cycle, 280.f);
    const bool collectOnReturn = cycle >= 280;
    const float progress = std::clamp((t - 45) / 75, 0.f, 1.f) - std::clamp((t - 177) / 75, 0.f, 1.f);
    float bend = pulse(t, 152, 18);
    bend = std::max(bend, collectOnReturn ? pulse(t, 269, 11) : pulse(t, 22, 17));
    return {progress,
            bend,
            t < 150,
            (t >= 45 && t < 120) || (t >= 177 && t < 252),
            collectOnReturn ? (t >= 152 && t < 269) : (t >= 22 && t < 152),
            collectOnReturn ? t >= 269 : t < 22};
}

float QuestBroomStroke(float tick) { return std::sin(tick * (2 * pi / 64)); }

void QuestBuildHitchThumb(std::vector<JobFace>& faces, JobPoint fist, float weight) {
    Brush brush{faces};
    const P base = fist + P{0, -3, -2};
    brush.stick(base, base + P{3, -14, -3} * weight, 3.f * weight, 0xb98161);
}

JobPoint QuestBuildUmbrella(std::vector<JobFace>& faces, JobPoint shoulders, unsigned colour) {
    // Hold the shaft to the left of the face and centre the open canopy over the head.
    const P grip = shoulders + P{38, 11, -39};
    const P crown = grip + P{-20, -133, 20};
    Brush b{faces};
    b.stick(grip + P{2, 14, -2}, crown, 2, 0x716e67);
    constexpr P rim[] = {{1,0,0}, {.7071f,0,.7071f}, {0,0,1}, {-.7071f,0,.7071f},
                         {-1,0,0}, {-.7071f,0,-.7071f}, {0,0,-1}, {.7071f,0,-.7071f}};
    constexpr unsigned cloth[][2] = {{0x495b71,0x394958}, {0x885355,0x704348},
                                     {0x47736b,0x395b55}, {0x998965,0x807153}};
    const auto& panel = cloth[colour - 1];
    for (int i = 0; i < 8; ++i) {
        const P a = rim[i], next = rim[(i + 1) % 8];
        const P inner = crown + P{0, 12, 0}, edge = crown + P{0, 39, 0};
        b.quad(crown, inner + a * 65, inner + next * 65, crown, panel[0]);
        b.quad(inner + a * 65, edge + a * 106, edge + next * 106, inner + next * 65, panel[i % 2]);
    }
    return grip;
}

void QuestCrate(std::vector<JobFace>& faces, JobPoint p) {
    Brush b{faces};
    b.box(p, {33, 27, 27}, 0xa77b4c, 0xc19967, 0x886340);
    b.box(p + P{0, -.5f, 0}, {5, 27.5f, 27.5f}, 0xcbaa7d, 0xe0c39b, 0xb3936c);
}

JobHands QuestBuildJobArt(const StreetPerformance& a, P s, std::vector<JobFace>& faces) {
    faces.clear();
    Brush b{faces};
    const float t = a.tick;
    switch (a.job) {
    case StreetJob::sweeper: {
        const float stroke = QuestBroomStroke(t);
        const P foot = s + P{stroke * 69, 199 - 8 * std::max(0.f, std::cos(t * (2 * pi / 64))), -65};
        const P end = s + P{-15 + stroke * 12, -28, -34};
        b.stick(foot, end, 3, 0x99764b);
        b.box(foot - P{0, 7, 0}, {20, 6, 7}, 0x775735, 0x99794e, 0x61492f);
        for (int i = -2; i <= 2; i++)
            b.box(foot + P{float(i * 8), 0, 0}, {3.8f, 6, 6}, 0xb8955f, 0xb99f75, 0x91734d);
        return {end + (foot - end) * .29f, end + (foot - end) * .49f, 1, 1};
    }
    case StreetJob::hitchhiker: {
        // Extend the arm towards traffic and hold it just below shoulder height.
        return {{}, s + P{-103, 12, -37}, 0, a.attention};
    }
    case StreetJob::shooting: {
        const P grip = s + P{-10, 4, -76};
        b.box(grip + P{0, -6, -11}, {4, 5, 16}, 0x414349, 0x595b60, 0x2f3034);
        b.box(grip + P{0, 3, 1}, {4, 8, 5}, 0x383839, 0x424345, 0x282829);
        return {grip + P{6, 5, 4}, grip, 1, 1};
    }
    case StreetJob::pushCar:
        return {s + P{42, 43, -87}, s + P{-42, 42, -89}, 1, 1};
    case StreetJob::repair: {
        const float stroke = .5f + .5f * std::sin(t * .14f);
        const P grip = s + P{12, 72 + stroke * 19, -49};
        b.stick(grip, grip + P{0, 74, -19}, 3, 0x6d7270);
        return {grip + P{0, 22, -5}, grip, 1, 1};
    }
    case StreetJob::carryParcel: {
        const P box{0, -12 + 88 * a.bend, -55};
        if (a.attention > 0)
            QuestCrate(faces, box);
        return {box + P{33, 9, 2}, box + P{-33, 9, 2}, 1, 1};
    }
    case StreetJob::porter: {
        const auto d = QuestDelivery(t);
        if (!d.carrying && d.bend < .01f)
            return {};
        const P centre{0, -12 + 115 * d.bend, -55};
        if (d.carrying)
            QuestCrate(faces, centre);
        const float grip = d.carrying ? 1.f : d.bend;
        return {centre + P{33, 9, 2}, centre + P{-33, 9, 2}, grip, grip};
    }
    case StreetJob::photographer: {
        const float p = std::fmod(t, 182.f), raised = ramp(p, 23, 48) * (1 - ramp(p, 92, 115));
        const P camera = s + P{1, 52 - 80 * raised, -48 + 22 * raised};
        b.box(camera, {16, 11, 8}, 0x393b3e, 0x9a9890, 0x505453);
        b.box(camera + P{0, 1, -10}, {7, 7, 5}, 0x45606d, 0x808b8e, 0x32383a);
        b.box(camera + P{10, -12, 0}, {4, 2, 3}, 0xbdb6a7, 0xd4d0c0, 0x8a847a);
        return {camera + P{15, 2, 1}, camera + P{-13, 5, -1}, 1, 1};
    }
    case StreetJob::reader: {
        const float flip = pulse(std::fmod(t, 186.f), 122, 15) * (1 - a.attention);
        P fold = s + P{0, -14 + 47 * a.attention, -44 - 8 * a.attention};
        newspaper(b, fold, flip);
        return {fold + P{36 - 23 * flip, 25, -14 + 20 * flip}, fold + P{-35, 27, -16}, 1, 1};
    }
    case StreetJob::angler: {
        const float p = std::fmod(t, 270.f);
        const float windup = pulse(p, 27, 22), swing = ramp(p, 27, 52) * (1 - ramp(p, 55, 90));
        const P grip = s + P{10, -4 - 27 * windup + 15 * swing, -51 + 37 * windup - 10 * swing};
        const P tip = grip + P{9, -93 - 45 * windup + 46 * swing, -163 + 224 * windup - 20 * swing};
        b.stick(grip - (tip - grip) * .16f, grip, 3.3f, 0x986c43);
        b.stick(grip, tip, 1.8f, 0x5a604c);
        const P water{0, a.waterY - 3, -a.castDistance};
        const float reel = ramp(p, 5, 27), cast = ramp(p, 30, 56);
        const P raised = tip + P{5, 33, 8};
        P end = water + (raised - water) * (reel * (1 - cast));
        end.y -= 70 * std::sin(pi * cast);
        b.stick(tip, end, .75f, 0x86948c);
        b.box(end, {2.8f, 4, 2.8f}, 0xba654a, 0xe1c799, 0xab6146);
        if (p > 56 && p < 87) {
            const float age = (p - 56) / 31, radius = 6 + 61 * age, thickness = 3 * (1 - age);
            for (int i = 0; i < 10; i++) {
                const float a0 = i * (2 * pi / 10), a1 = (i + 1) * (2 * pi / 10);
                const P v{std::cos(a0), 0, std::sin(a0)}, w{std::cos(a1), 0, std::sin(a1)};
                b.quad(water + v * radius, water + w * radius, water + w * (radius + thickness),
                       water + v * (radius + thickness), 0x849a95);
            }
        }
        return {grip + (tip - grip) * .09f, grip, 1, 1};
    }
    default:
        return {};
    }
}

void QuestDrawJobFaces(const std::vector<JobFace>& faces, const MATRIX& rotation, JobPoint origin) {
    const int ambient = std::clamp(NightAmbient, 26, 128);
    for (const auto& face : faces) {
        QuestEyePoint corners[4];
        float sum = 0, furthest = 0;
        for (int i = 0; i < 4; i++) {
            const auto v = face.corners[i];
            auto rotate = [&](int row) {
                const auto& m = rotation.m[row];
                return (m[0] * v.x + m[1] * v.y + m[2] * v.z) / 4096.f;
            };
            corners[i] = {origin.x + rotate(0), origin.y + rotate(1), origin.z + rotate(2)};
            sum += corners[i].z;
            furthest = std::max(furthest, corners[i].z);
        }
        if (furthest < 16)
            continue;
        auto& q = QuestAddWorldQuad(current->ot + std::clamp(int(sum / 32), 1, OTSIZE - 3));
        q.tpage = questFlatPage;
        q.tag.pad0 = ((face.colour >> 16) & 255) * ambient / 128;
        q.tag.pad1 = ((face.colour >> 8) & 255) * ambient / 128;
        q.tag.pad2 = (face.colour & 255) * ambient / 128;
        std::copy_n(corners, 4, q.points);
    }
}

static const std::vector<JobFace>& streetObjectFaces(StreetObject kind) {
    static const auto meshes = [] {
        std::array<std::vector<JobFace>, 3> result;
        QuestCrate(result[0], {});
        Brush hole{result[1]};
        for (int i = 0; i < 12; ++i) {
            const float a = i * pi / 6, b = (i + 1) * pi / 6;
            P p{std::cos(a), 0, std::sin(a)}, q{std::cos(b), 0, std::sin(b)};
            hole.quad(p * 104, q * 104, q * 85, p * 85, 0x625f55);
            hole.quad(p * 85, q * 85, {}, {}, 0x211e1a);
            const P lid{151, -3, 12};
            hole.quad(lid + p * 84, lid + q * 84, lid, lid, i % 2 ? 0x514e46 : 0x56534b);
        }
        Brush sign{result[2]};
        sign.box({}, {49, 15, 16}, 0xe7bd4b, 0xffda77, 0xa38234);
        // Five-by-three lettering on both faces of the cab light.
        const char* rows[] = {"111010101010111", "010101101010010", "010111010010010", "010101101010010",
                              "010101101010111"};
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 15; ++x)
                if (rows[y][x] == '1')
                    for (int side : {-1, 1}) {
                        P a{float(side * (x - 7) * 5), float(y * 4 - 10), float(side * 17)};
                        P w{float(side * 4), 0, 0}, h{0, 3, 0};
                        sign.quad(a, a + w, a + w + h, a + h, 0x352e26);
                    }
        return result;
    }();
    return meshes[int(kind)];
}

void QuestDrawStreetObject(StreetObject kind, const MATRIX& orientation, const VECTOR& position) {
    VECTOR eye{position.vx - camera_position.vx, position.vy - camera_position.vy,
               position.vz - camera_position.vz};
    if (std::abs(eye.vx) > 18000 || std::abs(eye.vz) > 18000)
        return;
    Apply_Inv_CameraMatrix(&eye);
    if (eye.vz < -250 || std::abs(eye.vx) > 2 * eye.vz + 500)
        return;
    MATRIX basis;
    gte_MulMatrix0(&inv_camera_matrix, &orientation, &basis);
    QuestDrawJobFaces(streetObjectFaces(kind), basis, {float(eye.vx), float(eye.vy), float(eye.vz)});
}
