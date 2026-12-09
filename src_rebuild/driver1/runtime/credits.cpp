#include "driver2.h"
#include "credits.h"
#include "driver1/credits.h"
#include "driver1/credits_drive.h"
#include "driver1/cities.h"
#include "distant_cars.h"
#include "C/cars.h"
#include "C/handling.h"
#include "C/director.h"
#include "C/camera.h"
#include "C/glaunch.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/pad.h"
#include "C/players.h"
#include "C/pres.h"
#include "C/state.h"
#include "C/system.h"
#include "C/texture.h"
#include <PsyX/PsyX_render.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <vector>

extern char AnalogueUnpack[16];

namespace Driver1::Credits {
namespace {
struct Sequence {
    // CREDITS.R starts with the player's controller runs. Its director track occupies the final 2160 bytes.
    std::array<unsigned char, 11220> controls;
    std::array<PLAYBACKCAMERA, 60> cameras;
};
static_assert(sizeof(Sequence) == 13380);
Sequence replay;
std::vector<CreditFrame> frames;
std::array<CreditLine, creditLineCount> lines;
std::array<int, creditLineCount> positions;
std::array<TextureID, 31> portraits{};
std::array<TEXTURE_DETAILS, 3> logos{};
int tick, lastTick, padByte, repeat, shot;
bool playing, graphicsReady;
std::vector<unsigned char> faces;

unsigned word(const unsigned char* p) {
    return p[0] | (p[1] << 8);
}
unsigned offset(const unsigned char* p) {
    return word(p) | (unsigned(word(p + 2)) << 16);
}
bool load(char* name, void* out, int size) {
    return FileExists(name) && LoadfileSeg(name, static_cast<char*>(out), 0, size) == size;
}
void loadGraphics() {
    GetTextureDetails("DLOGO", &logos[0], 0);
    GetTextureDetails("REFLEC", &logos[1], 0);
    GetTextureDetails("GT", &logos[2], 0);
    for (unsigned i = 0; i < portraits.size(); ++i) {
        // Each face has a compressed colour image followed by an 80 x 64 indexed PS1 TIM.
        const auto start = offset(faces.data() + 4 * (2 * i + 1));
        if (start > faces.size() - 2624) continue;
        const auto* tim = faces.data() + start;
        if (offset(tim) != 16 || offset(tim + 4) != 8 || word(tim + 60) != 20 || word(tim + 62) != 64) continue;
        std::array<u_char, 80 * 64 * 4> pixels;
        for (unsigned j = 0; j < 80 * 64; ++j) {
            const unsigned index = (tim[64 + j / 2] >> ((j & 1) * 4)) & 15;
            const unsigned colour = word(tim + 20 + index * 2);
            for (int c = 0; c < 3; ++c) pixels[4*j + c] = ((colour >> (5*c)) & 31) * 255 / 31;
            pixels[4*j + 3] = 255;
        }
        portraits[i] = GR_CreateRGBATexture(80, 64, pixels.data());
    }
    graphicsReady = true;
}

constexpr int panelLeft = 160, panelCentre = (panelLeft + 320) / 2;

void rectangle(int x, int y, int w, int h, int shade) {
    auto* tile = reinterpret_cast<TILE*>(current->primptr);
    setTile(tile);
    setXY0(tile, x, y);
    setWH(tile, w, h);
    setRGB0(tile, shade, shade, shade);
    addPrim(current->ot, tile);
    current->primptr += sizeof(*tile);
}
void bind(TextureID texture) {
    auto* command = reinterpret_cast<DR_PSYX_TEX*>(current->primptr);
    SetPsyXTexture(command, texture, texture ? 80 : 0, texture ? 64 : 0);
    addPrim(current->ot, command);
    current->primptr += sizeof(*command);
}
void picture(int y, int w, int h, const TEXTURE_DETAILS& t) {
    auto* quad = reinterpret_cast<POLY_FT4*>(current->primptr);
    setPolyFT4(quad);
    setXYWH(quad, panelCentre - w/2, y, w, h);
    setUV4(quad, t.coords.u0, t.coords.v0, t.coords.u1, t.coords.v1,
                 t.coords.u2, t.coords.v2, t.coords.u3, t.coords.v3);
    quad->clut = t.clutid;
    quad->tpage = t.tpageid;
    setRGB0(quad, 128, 128, 128);
    addPrim(current->ot, quad);
    current->primptr += sizeof(*quad);
}
void logo(int index, int y) {
    const auto& t = logos[index];
    if (!t.tpageid && !t.clutid) return;
    int w = t.coords.u1 - t.coords.u0 + 1, h = t.coords.v2 - t.coords.v0 + 1;
    if (w > 0 && h > 0) picture(y, std::min(w, 92), std::max(1, h * std::min(w, 92) / w), t);
}
} // namespace

bool launch() {
    clear();
    faces.resize(216612);
    if (!load("D1PACK1\\CREDITS.BIN", lines.data(), sizeof(lines)) ||
        !load("D1PACK1\\CREDITS.R", &replay, sizeof(replay)) ||
        !load("D1PACK1\\FACES.TEX", faces.data(), faces.size())) return false;
    // The PS1 overlay starts the first line at 128 and the scroll counter at -256.
    int pos = 384;
    for (size_t i = 0; i < lines.size(); ++i) {
        const auto& line = lines[i];
        if (line.type > CreditLine::logo || line.advance == 0 ||
            (line.type == CreditLine::portrait && line.style >= portraits.size()) ||
            (line.type == CreditLine::logo && line.style > 1) || !std::memchr(line.name, 0, sizeof(line.name)))
            return false;
        positions[i] = pos;
        pos += line.advance;
    }
    lastTick = pos / 2;
    int ticks = 0;
    for (int i = 0; ticks < lastTick; i += 3) {
        if (i + 3 > 6000) return false;
        ticks += replay.controls[i + 2] + 1;
    }
    const auto& cameras = replay.cameras;
    if (cameras[0].FrameCnt != 0) return false;
    for (unsigned i = 0;;) {
        unsigned next = cameras[i].next;
        if (next == 127) break;
        if (next >= cameras.size() || cameras[next].FrameCnt <= cameras[i].FrameCnt) return false;
        i = next;
    }
    char track[] = "D1PACK1\\CREDITS.DRV";
    if (FileExists(track)) {
        frames.resize(lastTick + 1);
        if (!load(track, frames.data(), int(frames.size() * sizeof(CreditFrame)))) frames.clear();
    }
    playing = true;
    tick = padByte = repeat = shot = 0;
    NumPlayers = 1;
    GameLevel = CITY_NEWCASTLE;
    GameType = GAME_TAKEADRIVE;
    gCurrentMissionNumber = Driver1RideMission(GameLevel);
    gLoadedReplay = NoPlayerControl = gHaveStoredData = gWantNight = gSubGameNumber = 0;
    wantedTimeOfDay = TIME_DAY;
    wantedWeather = WEATHER_NONE;
    wantedCar[0] = wantedCar[1] = -1;
    CurrentGameMode = WantedGameMode = GAMEMODE_NORMAL;
    ResetCityType();
    NewLevel = 1;
    SetState(STATE_GAMELAUNCH);
    return true;
}
bool active() { return playing; }
void applySpawn(int& x, int& z, int& heading) {
    // The opening camera stores the player start of Newcastle disc script 95.
    const auto& first = replay.cameras[0];
    x = first.position.vx;
    z = first.position.vz;
    heading = 0;
}
void step(PAD& pad) {
    if (tick >= lastTick) { finish(); return; }
    // Older imports still play the disc's controls with the normal city population.
    if (!tick && !frames.empty()) maxCivCars = maxParkedCars = maxCopCars = 0;
    auto& camera = replay.cameras[shot];
    if (camera.FrameCnt == tick) {
        SetPlaybackCamera(&camera);
        MainPlayer.cameraView = cameraview;
    }
    if (camera.next < replay.cameras.size() && replay.cameras[camera.next].FrameCnt == tick + 1)
        shot = camera.next;
    const auto* run = replay.controls.data() + padByte;
    if (!repeat) repeat = run[2] + 1;
    const unsigned stick = run[0] & 15;
    pad.pedalPressure = 0;
    pad.mapnew = 0;
    pad.mapped = ((run[0] << 8) | run[1]) & 0xa0fc;
    pad.mapanalog[2] = AnalogueUnpack[stick];
    pad.type = stick ? 4 : 0;
    if (!--repeat) padByte += 3;
    ++tick;
}
bool applyRecordedFrame() {
    if (frames.empty()) return false;
    auto& car = car_data[MainPlayer.playerCarId];
    const auto& pose = frames[tick][0];
    const auto& previous = frames[tick ? tick - 1 : 0][0];
    for (int i = 0; i < 3; ++i) {
        car.st.n.fposition[i] = pose.position[i] * 16;
        car.st.n.linearVelocity[i] = (pose.position[i] - previous.position[i]) * ONE;
    }
    for (int i = 0; i < 4; ++i) {
        car.st.n.orientation[i] = pose.rotation[i];
        car.hd.wheel[i].susCompression = pose.compression[i];
    }
    RebuildCarMatrix(&car.st, &car);
    UpdateCarDrawMatrix(&car);
    car.hd.direction = pose.heading;
    car.wheel_angle = pose.steer;
    car.hd.speed = pose.speed;
    car.hd.wheel_speed = pose.wheelSpeed * 256;
    car.totalDamage = pose.damage;
    return true;
}

void drawTraffic(float fraction) {
    if (frames.empty()) return;
    const auto& current = frames[tick];
    const auto& previous = frames[tick ? tick - 1 : 0];
    for (size_t i = 1; i < current.size(); ++i) {
        const auto& b = current[i];
        if (b.model == absentCreditCar) continue;
        const auto& a = previous[i];
        // A recycled PS1 slot can reappear on the other side of the streaming ring.
        bool sameCar = a.model == b.model && a.palette == b.palette;
        for (int axis = 0; axis < 3; ++axis)
            sameCar &= std::abs(b.position[axis] - a.position[axis]) < 2048;
        const float t = sameCar ? fraction : 1.f;
        auto blend = [t](int from, int to) { return from + int(std::lround((to - from) * t)); };
        VECTOR_NOPAD centre{blend(a.position[0], b.position[0]), -blend(a.position[1], b.position[1]),
                            blend(a.position[2], b.position[2])};
        LONGQUATERNION rotation;
        int dot = 0;
        for (int k = 0; k < 4; ++k) dot += a.rotation[k] * b.rotation[k];
        for (int k = 0; k < 4; ++k) rotation[k] = blend(dot < 0 ? -a.rotation[k] : a.rotation[k], b.rotation[k]);
        MATRIX matrix{};
        LongQuaternion2Matrix(&rotation, &matrix);
        for (int axis = 0; axis < 3; ++axis) {
            matrix.m[0][axis] = -matrix.m[0][axis];
            matrix.m[2][axis] = -matrix.m[2][axis];
        }
        QuestDrawRecordedCar(civilianSlot(b.model), b.palette, centre, matrix);
    }
}

void draw() {
    if (!graphicsReady) loadGraphics();
    // The ordering table is drawn back to front. The fixed header clips the scrolling rows.
    logo(0, 5);
    rectangle(panelLeft, 0, 320 - panelLeft, 36, 0);
    for (size_t i = 0; i < lines.size(); ++i) {
        const auto& line = lines[i];
        const int y = (positions[i] - tick * 2) * 240 / 256;
        if (y > 240) break;
        if (y < -64) continue;
        if (line.type == CreditLine::portrait) {
            if (auto photo = portraits[line.style]) {
                TEXTURE_DETAILS t{};
                setUVWH(&t.coords, 0, 0, 79, 63);
                bind(0);
                picture(y, 50, 60, t);
                bind(photo);
            }
        } else if (line.type == CreditLine::logo) {
            logo(1 + line.style, y);
        } else {
            const bool title = line.style == 1;
            SetTextColour(title ? 156 : 128, title ? 104 : 128, title ? 0 : 128);
            constexpr int textWidth = 320 - panelLeft - 6;
            char label[sizeof(line.name)];
            std::memcpy(label, line.name, sizeof(label));
            const char* tail = nullptr;
            while (StringWidth(label) > textWidth) {
                char* space = std::strrchr(label, ' ');
                if (!space) break;
                *space = 0;
                tail = line.name + (space - label) + 1;
            }
            PrintString(label, panelCentre - StringWidth(label) / 2, y);
            if (tail) PrintString(tail, panelCentre - StringWidth(tail) / 2, y + 14);
        }
    }
    rectangle(panelLeft, 0, 320 - panelLeft, 240, 0);
}
void finish() { EndGame(GAMEMODE_QUIT); }
void clear() {
    playing = graphicsReady = false;
    for (auto& photo : portraits) {
        if (photo) GR_DestroyTexture(photo);
        photo = 0;
    }
    std::vector<unsigned char>().swap(faces);
    std::vector<CreditFrame>().swap(frames);
}
}
