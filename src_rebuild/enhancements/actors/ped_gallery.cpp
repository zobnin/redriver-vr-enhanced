#include "driver2.h"
#include "game_host.h"
#include "drive.h"
#include "pass.h"
#include "ped_gallery.h"
#include "civilian_body.h"
#include "streets.h"
#include "street_audio.h"
#include "street_jobs.h"
#include "scenery.h"
#include "world_quad.h"
#include "C/camera.h"
#include "C/draw.h"
#include "C/main.h"
#include "C/motion_c.h"
#include "C/pres.h"
#include "C/system.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

extern char AsciiTable[256];
extern short fontclutid;
extern OUT_FONTINFO fontinfo[128];

namespace {
enum class Scene { clip, idle, talk, shop, work };
struct Exhibit {
    const char* title;
    PED_ACTION_TYPE clip;
    Scene scene = Scene::clip;
    StreetJob job{};
    unsigned umbrella{};
};
constexpr Exhibit exhibits[] = {
    {"Street sweeper", PED_ACTION_CIVWALK, Scene::work, StreetJob::sweeper},
    {"Hailing a ride", PED_ACTION_CIVWALK, Scene::work, StreetJob::hitchhiker},
    {"Parcel delivery", PED_ACTION_CIVWALK, Scene::work, StreetJob::porter},
    {"Taking a photo", PED_ACTION_CIVWALK, Scene::work, StreetJob::photographer},
    {"Reading the paper", PED_ACTION_CIVSIT, Scene::work, StreetJob::reader},
    {"Fishing", PED_ACTION_CIVWALK, Scene::work, StreetJob::angler},
    {"Conversation", PED_ACTION_CIVWALK, Scene::talk},
    {"Shop window", PED_ACTION_CIVWALK, Scene::shop},
    {"Standing idle", PED_ACTION_CIVWALK, Scene::idle},
    {"Walking", PED_ACTION_CIVWALK},
    {"Running", PED_ACTION_CIVRUN},
    {"Dodging a car", PED_ACTION_JUMP},
    {"Seated", PED_ACTION_CIVSIT},
    {"Police standing", PED_ACTION_COPSTAND},
    {"Police crouching", PED_ACTION_COPCROUCH},
    {"Character walk", PED_ACTION_WALK},
    {"Character run", PED_ACTION_RUN},
    {"Walk backwards", PED_ACTION_BACK},
    {"Enter a car", PED_ACTION_GETINCAR},
    {"Leave a car", PED_ACTION_GETOUTCAR},
    {"Check the time", PED_ACTION_TIME},
    {"Press a button", PED_ACTION_PRESSBUTTON},
    {"Take a seat", PED_ACTION_SIT},
    {"Walking with an umbrella", PED_ACTION_CIVWALK, Scene::clip, StreetJob::none, 2},
};
constexpr int count = std::size(exhibits), columns = 4, rows = (count + columns - 1) / columns;
constexpr int spacingX = 1550, spacingZ = 1536, eyeHeight = 210;
static_assert(count + 1 <= MAX_PEDESTRIANS); // One extra pose for the other speaker.
constexpr float tau = 6.2831853f;
struct View {
    float x, z;
    int yaw;
};
View previous{}, viewer{};
int selected;
bool canTurn;

int stationX(int i) { return (i % columns) * spacingX; }
int stationZ(int i) { return (i / columns) * spacingZ; }
float ramp(float t, float start, float end) { return std::clamp((t - start) / (end - start), 0.f, 1.f); }
void visit(int i) {
    selected = (i + count) % count;
    viewer = {float(stationX(selected)), float(stationZ(selected) - 580), 0};
    previous = viewer;
}

using Point = JobPoint;
QuestEyePoint toEye(Point v) {
    const Point d{v.x - camera_position.vx, v.y - camera_position.vy, v.z - camera_position.vz};
    auto axis = [&](int n) {
        const auto& m = inv_camera_matrix.m[n];
        return (m[0] * d.x + m[1] * d.y + m[2] * d.z) / ONE;
    };
    return {axis(0), axis(1), axis(2)};
}
QuestWorldQuad* panel(Point a, Point b, Point c, Point d, unsigned color) {
    const QuestEyePoint eye[]{toEye(a), toEye(b), toEye(c), toEye(d)};
    if (std::max({eye[0].z, eye[1].z, eye[2].z, eye[3].z}) < 16)
        return nullptr;
    auto& q = QuestAddWorldQuad(current->ot +
                                std::clamp(int((eye[0].z + eye[1].z + eye[2].z + eye[3].z) / 32), 1, OTSIZE - 3));
    std::copy_n(eye, 4, q.points);
    q.tpage = questFlatPage;
    q.tag.pad0 = color >> 16;
    q.tag.pad1 = color >> 8;
    q.tag.pad2 = color;
    return &q;
}
void floorPanel(float x, float z, float halfX, float halfZ, float y, unsigned color) {
    panel({x - halfX, y, z - halfZ}, {x + halfX, y, z - halfZ}, {x + halfX, y, z + halfZ},
          {x - halfX, y, z + halfZ}, color);
}
void plaque(float x, float z, const char* text, unsigned color) {
    constexpr float scale = 2.5f, y = -308;
    const float w = StringWidth(const_cast<char*>(text)) * scale;
    const float half = std::max(130.f, w * .5f + 24);
    panel({x - half, y - 9, z}, {x + half, y - 9, z}, {x + half, y + 36, z}, {x - half, y + 36, z}, color);
    float at = x - w * .5f;
    for (; *text; ++text) {
        if (*text == ' ') {
            at += 4 * scale;
            continue;
        }
        const auto& f = fontinfo[static_cast<unsigned char>(AsciiTable[static_cast<unsigned char>(*text)])];
        const float top = y + scale * f.offy, right = at + scale * f.width, bottom = top + scale * f.height;
        if (auto* q = panel({at, top, z - 2}, {right, top, z - 2}, {right, bottom, z - 2}, {at, bottom, z - 2},
                            0x808080)) {
            q->tpage = fonttpage;
            q->clut = fontclutid;
            const unsigned char u = f.x, v = f.y - 46, u1 = u + f.width, v1 = v + f.height;
            q->uv[0][0] = q->uv[3][0] = u;
            q->uv[1][0] = q->uv[2][0] = u1;
            q->uv[0][1] = q->uv[1][1] = v;
            q->uv[2][1] = q->uv[3][1] = v1;
        }
        at = right;
    }
}
void bench(float x, float z) {
    floorPanel(x, z, 106, 43, -61, 0x9c7a58);
    panel({x - 106, -124, z + 42}, {x + 106, -124, z + 42}, {x + 106, -73, z + 42}, {x - 106, -73, z + 42},
          0x806246);
    for (float dx : {-80.f, 80.f})
        panel({x + dx - 5, -60, z - 27}, {x + dx + 5, -60, z - 27}, {x + dx + 5, 0, z - 27},
              {x + dx - 5, 0, z - 27}, 0x4a4842);
}

void showActor(int i, float t, bool partner = false) {
    const Exhibit& e = exhibits[i];
    if (e.clip >= ThisMotion)
        return;
    const bool character = e.clip < PED_ACTION_CIVWALK;
    PEDESTRIAN ped{};
    ped.type = e.clip;
    ped.pedType = character ? OTHER_SPRITE : CIVILIAN;
    ped.padId = -1;
    ped.pallet = (i + int(partner) * 3) % 5 + 16 * ((i / 2 + int(partner)) % 5);
    if (e.clip == PED_ACTION_COPSTAND || e.clip == PED_ACTION_COPCROUCH)
        ped.pallet = 85;
    SetupPedMotionData(&ped);
    if (!ped.motion)
        return;

    const int x = stationX(i), z = stationZ(i);
    ped.position = {x, -130, z};
    int first = 0, last = 0;
    float standing = 0, left = 0, right = 0;
    const int tick = int(t);
    const float fraction = t - tick;
    StreetPerformance performance{e.job, t};
    performance.umbrella = e.umbrella;
    auto gait = [&](float phase) {
        const int f = int(phase);
        first = f % 31;
        last = (first + 1) % 31;
    };
    if (e.clip == PED_ACTION_CIVSIT)
        ped.position.vy = -75;
    if (e.scene == Scene::clip) {
        if (character) {
            // The first record in this bank's key count is the bind skeleton.
            const int keys = std::max(1, int(reinterpret_cast<const unsigned short*>(ped.motion)[2]) - 1);
            const bool loop = e.clip <= PED_ACTION_BACK;
            const int period = keys + (loop ? 0 : 32);
            first = std::min(tick % period, keys - 1);
            last = loop ? (first + 1) % keys : std::min(first + 1, keys - 1);
            if (e.clip == PED_ACTION_BACK) {
                first = keys - 1 - first;
                last = keys - 1 - last;
            }
        } else if (e.clip == PED_ACTION_CIVWALK || e.clip == PED_ACTION_CIVRUN)
            gait(t);
        else if (e.clip == PED_ACTION_JUMP) {
            first = std::min(tick % 66, 30);
            last = std::min(first + 1, 30);
        } else if (e.clip == PED_ACTION_COPSTAND)
            ped.position.vy = -98;
        else if (e.clip == PED_ACTION_COPCROUCH)
            ped.position.vy = -62;
    } else if (e.scene == Scene::talk) {
        ped.position.vx += partner ? 122 : -122;
        ped.dir.vy = partner ? 940 : -940;
        standing = 1;
        QuestTalkGesture(tick, 71, partner ? 7990 : 71, partner, left, right);
    } else if (e.scene == Scene::shop) {
        const float phase = std::fmod(t, 228.f);
        const float walk = ramp(phase, 0, 46) - ramp(phase, 146, 192);
        const bool moving = (phase < 46 || (phase >= 146 && phase < 192));
        ped.position.vx += int((walk - .5f) * 460);
        ped.dir.vy =
            int(-1024 - 1024 * ramp(phase, 38, 56) - 1024 * ramp(phase, 136, 154) - 1024 * ramp(phase, 197, 220));
        standing = moving ? 0 : 1;
        gait(t);
    } else {
        standing = e.clip == PED_ACTION_CIVWALK;
        switch (e.job) {
        case StreetJob::porter: {
            const auto d = QuestDelivery(t);
            ped.position.vx += int(-280 + 560 * d.position);
            const float phase = std::fmod(t, 280.f);
            ped.dir.vy = int(-1024 * (ramp(phase, 29, 45) - ramp(phase, 120, 134)) +
                             1024 * (ramp(phase, 161, 177) - ramp(phase, 252, 264)));
            standing = !d.moving;
            gait(t);
            QuestDrawDelivery({x - 280, -130, z}, {x + 280, -130, z}, 0, t);
            break;
        }
        case StreetJob::hitchhiker: {
            const float phase = std::fmod(t, 140.f);
            performance.attention = ramp(phase, 12, 30) - ramp(phase, 82, 110);
            ped.position.vz -= int(66 * performance.attention);
            ped.dir.vy = int(320 - 620 * performance.attention);
            break;
        }
        case StreetJob::reader: {
            const float phase = std::fmod(t, 205.f);
            performance.attention = ramp(phase, 150, 164) - ramp(phase, 181, 205);
            ped.head_rot = int(340 * performance.attention);
            break;
        }
        case StreetJob::photographer: {
            const float phase = std::fmod(t, 182.f);
            const float step = ramp(phase, 110, 134) - ramp(phase, 150, 174);
            ped.position.vz += int(165 * step);
            standing = !(step > 0 && step < 1);
            gait(t);
            ped.dir.vy = 320;
            break;
        }
        case StreetJob::angler:
            ped.dir.vy = -1024;
            ped.position.vx -= 175;
            performance.castDistance = 628;
            performance.waterY = 127;
            break;
        default:
            break;
        }
    }
    QuestPreviewCivilian(partner ? count : i, ped, first, last, fraction, standing, left, right, performance);
}

void drawStation(int i, float time) {
    const float x = stationX(i), z = stationZ(i);
    const Exhibit& e = exhibits[i];
    const unsigned accent = e.scene != Scene::clip ? 0x34545a : e.clip >= PED_ACTION_CIVWALK ? 0x49516a : 0x68503f;
    floorPanel(x, z, 695, 363, -1, 0x969186);
    floorPanel(x, z - 354, 695, 8, -2, accent);
    plaque(x, z + 292, e.title, accent);
    if (e.clip == PED_ACTION_CIVSIT || e.clip == PED_ACTION_SIT)
        bench(x, z);
    if (e.scene == Scene::shop)
        panel({x - 255, -186, z + 90}, {x + 255, -186, z + 90}, {x + 255, -50, z + 90}, {x - 255, -50, z + 90},
              0x547984);
    if (e.job == StreetJob::angler) {
        floorPanel(x + 303, z, 312, 245, -3, 0x4b797e);
    }
    if (e.job == StreetJob::sweeper) {
        for (int n = 0; n < 9; ++n) {
            const float phase = std::fmod(time + 3 * n, 128.f);
            const float sweep = ramp(phase, 6, 27) - ramp(phase, 90, 122);
            floorPanel(x - 63 + 8 * n + (103 - 7 * n) * sweep, z - 58 + (n % 3) * 9, 6, 4, -3,
                       n % 3 ? 0xa88048 : 0xdad4bd);
        }
    }
    showActor(i, time);
    if (e.scene == Scene::talk)
        showActor(i, time, true);
}
} // namespace

void QuestStepPedGallery(const DriveInput& input) {
    if (!FrameCnt) {
        visit(0);
        canTurn = false;
        QuestSilencePassEffects();
        NightAmbient = 128;
        combointensity = 0x808080;
    }
    const int talkStation = 6;
    if (selected == talkStation) {
        for (bool second : {false, true})
            QuestVoiceTurn(FrameCnt, 71, second ? 7990 : 71, second, stationX(talkStation) + (second ? 122 : -122),
                           -198, stationZ(talkStation));
    }
    previous = viewer;
    if (input.changeView || input.enterExit) {
        visit(selected + (input.changeView ? 1 : -1));
        return;
    }
    if (std::abs(input.turn) < .35f)
        canTurn = true;
    if (canTurn && std::abs(input.turn) > .7f) {
        viewer.yaw = (viewer.yaw + (input.turn > 0 ? 341 : -341)) & 4095;
        previous.yaw = viewer.yaw;
        canTurn = false;
    }
    const float length = std::hypot(input.steer, input.forward);
    if (length <= .16f)
        return;
    const float speed = 26 * (std::min(length, 1.f) - .16f) / (.84f * length);
    const int dir = (viewer.yaw + input.headYaw) & 4095;
    const float c = RCOS(dir) / float(ONE), s = RSIN(dir) / float(ONE);
    viewer.x = std::clamp(viewer.x + speed * (c * input.steer + s * input.forward), -775.f,
                          float((columns - 1) * spacingX + 775));
    viewer.z = std::clamp(viewer.z + speed * (c * input.forward - s * input.steer), -1080.f,
                          float((rows - 1) * spacingZ + 620));
    const int col = std::clamp(int(std::lround(viewer.x / spacingX)), 0, columns - 1);
    const int row = std::clamp(int(std::lround((viewer.z + 420) / spacingZ)), 0, rows - 1);
    selected = std::min(row * columns + col, count - 1);
}

void QuestGalleryCamera(float alpha) {
    camera_position = {int(previous.x + (viewer.x - previous.x) * alpha), -eyeHeight,
                       int(previous.z + (viewer.z - previous.z) * alpha)};
    camera_matrix = identity;
    RotMatrixY(viewer.yaw, &camera_matrix);
    camera_angle = {0, short(-viewer.yaw), 0};
}
void QuestDrawPedGallery(float fraction) {
    const float t = std::max(0, FrameCnt - 1) + fraction;
    for (int row = -1; row <= rows; row++)
        for (int col = -1; col <= columns; col++)
            floorPanel(col * spacingX, row * spacingZ, spacingX * .5f, spacingZ * .5f, 0,
                       (row + col) % 2 ? 0x727575 : 0x777a79);
    for (int i = 0; i < count; i++) {
        if (QuestEyeSphereInView({stationX(i), -160, stationZ(i)}, 850))
            drawStation(i, t);
    }
}
void QuestDrawGalleryControls() {
    char progress[72];
    snprintf(progress, sizeof(progress), "%d / %d   %s", selected + 1, count, exhibits[selected].title);
    SetTextColour(128, 128, 128);
    PrintStringCentred(progress, 183);
    PrintStringCentred(const_cast<char*>(GetGameControlHints().gallery), 201);
}
