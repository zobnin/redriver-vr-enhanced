#include <algorithm>
#include <cmath>
#include "driver2.h"
#include "scenery.h"
#include "street_lamps.h"
#include "props.h"
#include "lighting.h"
#include "settings.h"
#include "weather.h"
#include "actor_appearance.h"
#include "helicopter.h"
#include "street_events.h"
#include "ped_gallery.h"
#include "city_gpu.h"
#include "light_gpu.h"
#include "performance_shader.h"
#include <array>
#include <bitset>
#include <vector>
#include "C/cell.h"
#include "C/cutscene.h"
#include "C/map.h"
#include "C/sky.h"
#include "C/models.h"
#include "C/players.h"
#include "C/camera.h"
#include "C/draw.h"
#include "C/cars.h"
#include "C/gamesnd.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/system.h"

bool QuestBeaconActive(const CAR_DATA* c) {
    if (!c->ap.carCos || c->hd.where.m[1][1] < 100) return false;
    if (QuestIsStreetPatrol(c)) return true;
    if (c->controlType == CONTROL_TYPE_PLAYER) {
        for (int i = 0; i < NumPlayers; ++i)
            if (player[i].playerCarId == c->id && player[i].horn.on && CarHasSiren(c->ap.model)) return true;
    }
    if (c->controlType == CONTROL_TYPE_CUTSCENE && CarHasSiren(c->ap.model))
        return (gInGameCutsceneActive && unsigned(c->id) < sizeof(force_siren) && force_siren[c->id]) ||
               (gCurrentMissionNumber == 26 && c->ap.model == SPECIAL_CAR_SLOT);
    return (IS_ROADBLOCK_CAR(c) || c->controlType == CONTROL_TYPE_PURSUER_AI) && CarHasSiren(c->ap.model) &&
           (c->controlType != CONTROL_TYPE_PURSUER_AI || c->ai.p.dying < 75);
}

// The lamp sprite and its reflected light use the same phase for both eyes.
float QuestBeaconPulse(const CAR_DATA& c, SVECTOR& lamp) {
    int phase = (CameraCnt + c.id * 7) & 31;
    const bool singleBlue = GameLevel == 1 || GameLevel == 3;
    const bool blue = singleBlue || phase >= 16;
    lamp = QuestBeaconCentre(c, singleBlue ? 0 : (blue ? -1 : 1));
    const float sweep = 1.f - fabsf((phase & 15) - 7.5f) / 8.f;
    return (blue ? -1.f : 1.f) * (.18f + .82f * sweep * sweep);
}

float QuestLampDarkness() {
    if (gTimeOfDay == TIME_DAY) return 0.f;
    if (gTimeOfDay == TIME_NIGHT) return 1.f;
    // Dawn and dusk already animate the scene's ambient intensity each tick.
    return std::clamp((96.f - NightAmbient) / 51.f, 0.f, 1.f);
}

// ap.life advances at 30 Hz, including while the car is outside the driver's view.
int QuestIndicatorBrightness(const CAR_DATA& c) {
    const int phase = c.ap.life;
    if (phase == 1 || phase == 12) return 170;
    if (phase == 13) return 65;
    return phase >= 2 && phase <= 11 ? 255 : 0;
}

namespace {
struct Vec {
    float x, y, z;
    Vec operator+(Vec v) const { return {x+v.x, y+v.y, z+v.z}; }
    Vec operator-(Vec v) const { return {x-v.x, y-v.y, z-v.z}; }
    Vec operator*(float s) const { return {x*s, y*s, z*s}; }
    float length2() const { return x*x + y*y + z*z; }
};
float dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }

// Support of the emitting sector along a unit plane normal, in units of the light radius.
struct Cone {
    Vec axis{};
    float cosine = -1.f, sine{};

    Cone(Vec direction, float cutoff) {
        const float length = sqrtf(direction.length2());
        if (length > 0.f && cutoff > -1.f) {
            axis = direction * (1.f / length);
            cosine = std::clamp(cutoff / length - .002f, -1.f, 1.f); // GPU cone uses mediump.
            sine = sqrtf(std::max(0.f, 1.f - cosine*cosine));
        }
    }
    float reach(Vec normal) const {
        const float a = dot(normal,axis);
        if (a >= cosine) return 1.f;
        return std::max(0.f, a*cosine + sqrtf(std::max(0.f, 1.f - a*a))*sine);
    }
};

template<int N>
std::array<Vec, N+1> tilePlanes(float low, float high, Vec axis) {
    std::array<Vec, N+1> planes;
    for (int i=0; i<=N; ++i) {
        const float slope = low + (high-low)*i/N;
        planes[i] = Vec{axis.x,axis.y,-slope} * (1.f/sqrtf(1.f+slope*slope));
    }
    return planes;
}

Vec rotate(const MATRIX& m, Vec v) {
    auto row = [&](int i) { return (m.m[i][0]*v.x + m.m[i][1]*v.y + m.m[i][2]*v.z) / ONE; };
    return {row(0), row(1), row(2)};
}
struct Light {
    Vec pos, colour; // position in world units, Y down
    float radius;    // metres
    Vec direction{};
    float outer = -1.f, inner = 0.f;
    Vec cutoffNormal{}; // Dipped headlight up vector or searchlight obstruction plane.
    float score{}, wallDistance{};
};
std::vector<Light> candidates;
std::vector<Light> signals;
struct SceneryLight { Light light; float priority; };
std::vector<SceneryLight> sceneryLights;
struct Fire { Vec centre; float energy; };
std::vector<Fire> fires;
int lightCount;
std::array<Light, questMaxLights> selected;
Vec camera() { return {float(camera_position.vx), float(camera_position.vy), float(camera_position.vz)}; }

void add(Light light, float priority = 1.f) {
    const float distance = sqrtf((light.pos - camera()).length2()) / 256.f;
    const float limit = light.radius + 48.f;
    if (distance >= limit) return;
    const float fade = std::min(1.f, (limit-distance) / 10.f);
    light.colour = light.colour * fade;
    light.score = priority * fade * light.radius / (8.f + distance);
    candidates.push_back(light);
}

Vec socket(const CELL_OBJECT& cop, int x, int y, int z, int yaw) {
    const auto p = QuestLampSocket(cop,x,y,z,yaw);
    return {p[0],p[1],p[2]};
}
void mapLights() {
    const int cx = (camera_position.vx + units_across_halved) / MAP_CELL_SIZE;
    const int cz = (camera_position.vz + units_down_halved) / MAP_CELL_SIZE;
    // Static lights are collected independently of either eye's visible object list.
    // A lamp just outside view can illuminate a car inside view.
    const int reach = (70*256 + MAP_CELL_SIZE-1) / MAP_CELL_SIZE;
    std::bitset<16384> seen; // 14-bit resident packed object index
    for (int z = std::max(0, cz-reach); z <= std::min(cells_down-1, cz+reach); ++z)
        for (int x = std::max(0, cx-reach); x <= std::min(cells_across-1, cx+reach); ++x) {
            CELL_ITERATOR it{};
            for (auto* p = GetFirstPackedCop(x,z,&it,0); p; p = GetNextPackedCop(&it)) {
                const int type = (p->value >> 6) | ((p->pos.vy & 1) << 10);
                if (type >= MAX_MODEL_SLOTS) continue;
                MODEL* model = modelpointers[type];
                if (!model || !(model->flags2 & MODEL_FLAG_ANIMOBJ)) continue;
                const int id = p-cell_objects;
                if (seen.test(id) || QuestMapPropMoved(id)) continue;
                seen.set(id);
                CELL_OBJECT object{};
                QuickUnpackCellObject(p, &it.nearCell, &object);
                QuestVisitObjectLights(&object, model);
            }
        }
}
// Keep the two closest active light bars during a crowded pursuit.
void beaconLights() {
    const CAR_DATA* closest[2]{};
    float distances[2]{24000.f*24000.f, 24000.f*24000.f};
    for (int i=0; i<MAX_CARS; ++i) {
        auto& c = car_data[i];
        if (!QuestAppearance::car(i) || !QuestBeaconActive(&c)) continue;
        const Vec origin{float(c.hd.where.t[0]), -float(c.hd.where.t[1]), float(c.hd.where.t[2])};
        float dist2 = (origin-camera()).length2();
        if (dist2 >= distances[1]) continue;
        int slot = dist2 < distances[0] ? 0 : 1;
        if (slot == 0) {
            closest[1] = closest[0];
            distances[1] = distances[0];
        }
        closest[slot] = &c;
        distances[slot] = dist2;
    }
    for (const auto* c : closest) {
        if (!c) break;
        SVECTOR lamp{};
        const float pulse = QuestBeaconPulse(*c, lamp);
        const Vec tint = pulse > 0 ? Vec{1,.07f,.025f} : Vec{.045f,.20f,1};
        const Vec origin{float(c->hd.where.t[0]), -float(c->hd.where.t[1]), float(c->hd.where.t[2])};
        const Vec pos = origin + rotate(c->hd.drawCarMat,{float(lamp.vx),float(lamp.vy),float(lamp.vz)});
        Light light{pos, tint*(fabsf(pulse)*QuestAppearance::car(c->id)/255.f), 14};
        light.score = 1000.f;
        candidates.push_back(light);
    }
}
// These short throws compete with other vehicle signals by proximity. Distance
// to the seated camera is shared by both eyes, including on a head turn.
void addSignal(Light light, bool player) {
    const float distance = sqrtf((light.pos-camera()).length2()) / 256.f;
    const float fade = std::clamp((30.f-distance)/6.f, 0.f, 1.f);
    if (fade == 0.f) return;
    light.colour = light.colour * fade;
    light.score = (player ? 1.f : 0.f) + fade / (1.f + distance);
    signals.push_back(light);
}

void carLights(const CAR_DATA& c) {
    const float opacity = QuestAppearance::car(c.id) / 255.f;
    if (!opacity) return;
    const int indicator = CarIndicatorType(&c);
    const Vec origin{float(c.hd.where.t[0]), -float(c.hd.where.t[1]), float(c.hd.where.t[2])};
    const float distance2 = (origin-camera()).length2();
    if (distance2 > (82*256.f)*(82*256.f)) return;
    const auto& cos = *c.ap.carCos;
    auto at = [&](const SVECTOR& socket, int side, bool front) {
        const SVECTOR local{short(cos.cog.vx+side*socket.vx), short(cos.cog.vy+socket.vy), short(cos.cog.vz+socket.vz)};
        const auto lens = QuestCarLampSocket(c, local, front);
        return origin + rotate(c.hd.drawCarMat,{float(lens.vx),float(lens.vy),float(lens.vz)});
    };
    const bool night = CarNightLightsOn(&c);
    const bool player = c.controlType == CONTROL_TYPE_PLAYER;
    const bool braking = CarBrakeLightsOn(&c);
    const bool reverse = CarReverseLightsOn(&c);
    const int blink = QuestIndicatorBrightness(c);
    if (!night && !braking && !reverse && !blink) return;
    const float dark = QuestLampDarkness();
    const Vec up = rotate(c.hd.drawCarMat,{0,-1,0});
    const Vec forward = rotate(c.hd.drawCarMat,{0,0,-1});
    if (night) {
        Vec sockets[2]{};
        float strength[2]{};
        for (int i=0; i<2; ++i) {
            if (c.ap.damage[i] >= 1000) continue;
            SVECTOR lamp = cos.headLight;
            lamp.vz += c.ap.damage[i] >> 6;
            sockets[i] = at(lamp,i ? -1 : 1,true);
            strength[i] = c.ap.damage[i] < 500 ? 1.f : .5f;
        }
        // Keep the player's two dipped beams. For another car the two pools
        // converge continuously on their intensity-weighted centre at 30 metres.
        const int main = strength[1] > strength[0] ? 1 : 0, other = 1-main;
        float merge = 0.f;
        if (!player && strength[other] > 0.f) {
            float t = std::clamp((sqrtf(distance2)/256.f-16.f)/14.f,0.f,1.f);
            merge = t*t*(3.f-2.f*t);
            Vec centre = sockets[main] + (sockets[other]-sockets[main]) *
                         (strength[other]/(strength[main]+strength[other]));
            for (auto& socket : sockets) socket = socket+(centre-socket)*merge;
            strength[main] += strength[other]*merge;
            strength[other] *= 1.f-merge;
        }
        const Vec beam = forward * .997f - up * .077f;
        for (int i=0; i<2; ++i) {
            if (strength[i] <= 0.f) continue;
            const float priority = player ? 10.f : .9f*(i == other ? 1.f-merge : 1.f);
            add({sockets[i], Vec{1,.90f,.72f}*(2.3f*strength[i]*opacity),31,beam,.85f,.975f,up},priority);
        }
    }
    for (int i = 0; i < 2; ++i) {
        const int side = i ? -1 : 1;
        if (blink && (indicator == i || indicator == 2)) {
            const Vec amber = Vec{1,.37f,.024f} * ((.14f + 1.36f*dark) * blink*opacity/255.f);
            const float reach = 1.8f + 2.f*dark;
            auto indicatorAt = [&](const SVECTOR& lamp, float z) {
                const float x = side * lamp.vx >= 0 ? .66f : -.66f;
                const Vec direction = rotate(c.hd.drawCarMat, {x,.16f,z});
                addSignal({at(lamp,side,z<0), amber, reach, direction, -.4f,.48f}, player);
            };
            if (c.ap.damage[i] < 500) indicatorAt(cos.frontInd, -.73f);
            if (c.ap.damage[4-i] < 500) indicatorAt(cos.backInd, .73f);
        }
        if (c.ap.damage[4-i] >= 500) continue;
        if ((night || braking) && (cos.extraInfo & 8)) {
            const float gain = braking ? .16f + 1.48f*dark : .76f*dark;
            const float reach = braking ? 1.9f + 3.1f*dark : 3.6f;
            addSignal({at(cos.brakeLight,side,false), Vec{1,.035f,.012f} * (gain*opacity), reach,
                       forward * -1.f, -.25f,.45f}, player);
        }
        if (reverse) {
            const Vec tint = Vec{1,.91f,.82f} * ((.16f + .94f*dark)*opacity);
            addSignal({at(cos.revLight,side,false), tint, 2.f+4.5f*dark, forward * -1.f, .15f,.75f}, player);
        }
    }
}
}

void QuestTrafficLamp(CELL_OBJECT* cop, int x, int y, int z, int flag, int yaw) {
    const Vec tint = flag == 0x200 ? Vec{1,.045f,.025f} :
                     flag == 0x400 ? Vec{1,.38f,.06f} : Vec{.05f,1,.095f};
    const Vec pos = socket(*cop,x,y,z,yaw);
    const Vec facing{-RSIN(yaw)*(.92f/ONE), .39f, -RCOS(yaw)*(.92f/ONE)};
    sceneryLights.push_back({{pos, tint * (gLightsOn ? .8f : .17f), 6.f, facing, -.25f, .60f}, .75f});
}
static void addStreetLamp(CELL_OBJECT& object, int x, int y, int z, StreetLampKind kind) {
    // Indexed street lamps are evaluated on every world surface. Keep the local
    // light budget for moving sources; the legacy city path still visits these sockets.
    if (QuestCityLampsOn()) return;
    const int brightness = QuestLampBrightness(object);
    if (!brightness) return;
    const auto& style = streetLampStyles[int(kind)];
    const bool cool = kind == StreetLampKind::Cool;
    const Vec tint{style[0],style[1],style[2]};
    Light lamp{socket(object,x,y,z,object.yang*64), tint*(brightness/140.f), style[3], {0,1,0}, -.12f, cool ? .6f : .63f};
    sceneryLights.push_back({lamp, cool ? 1.5f : 1.65f});
}
void QuestStreetLamp(CELL_OBJECT* cop, int x, int y, int z, int type, int) {
    addStreetLamp(*cop, x,y,z, QuestStreetLampKind(type));
}
void QuestSmallLamp(CELL_OBJECT* cop, int x, int y, int z, int) {
    addStreetLamp(*cop, x,y,z, StreetLampKind::Cool);
}
void QuestAddFlame(int x, int y, int z, float energy) {
    const Vec p{float(x),float(y),float(z)};
    for (auto& fire : fires) {
        if ((fire.centre-p).length2() > 384.f*384.f) continue;
        fire.energy += energy;
        fire.centre = fire.centre + (p-fire.centre)*(energy/fire.energy);
        return;
    }
    fires.push_back({p,energy});
}

void QuestStepLights() {
    for (int i=0; i<MAX_CARS; ++i) {
        auto& c = car_data[i];
        if (c.controlType != CONTROL_TYPE_NONE && c.ap.carCos)
            c.ap.life = CarIndicatorType(&c) >= 0 ? (c.ap.life % 24) + 1 : 0;
    }
    sceneryLights.clear();
    QuestUpdateStreetLamps();
    if (!EnhancementEnabled(Enhancement::lights)) return;
    mapLights();
    fires.clear();
    QuestCollectFlames();
    for (const auto& fire : fires) {
        const float gain = std::min(1.6f, sqrtf(fire.energy)*.63f);
        sceneryLights.push_back({{fire.centre, Vec{1,.27f,.037f}*gain, 5.f+gain*2.f}, 3.f});
    }
}

// The lamp sockets, beam axes and distances used for selection must all use
// the same interpolated poses as the car bodies and the seated camera.
void QuestPrepareFrameLights() {
    lightCount = 0;
    if (FrameCnt == 0 || !EnhancementEnabled(Enhancement::lights)) return;
    candidates.clear();
    signals.clear();
    beaconLights();
    if (const auto *beam = QuestHelicopterSearchlight()) {
        const auto &p = beam->origin, &t = beam->target;
        const Vec pos{p[0],p[1],p[2]}, delta = Vec{t[0],t[1],t[2]} - pos;
        const float length = std::max(1.f, std::sqrt(delta.length2()));
        const float metres = length/256.f;
        // Keep the pool car-sized as the aircraft climbs above a taller block.
        const float outer = metres / std::hypot(metres, questSearchlightRadius);
        const float inner = metres / std::hypot(metres, 3.1f);
        Light spot{pos, Vec{2.7f,2.64f,2.46f}*beam->strength, metres*1.65f, delta*(1.f/length), outer, inner};
        spot.cutoffNormal = {beam->wallNormal[0],beam->wallNormal[1],beam->wallNormal[2]};
        spot.wallDistance = beam->wallDistance;
        add(spot, 45.f);
    }
    for (int i=0; i<MAX_CARS; ++i) {
        const auto& c = car_data[i];
        if (c.controlType != CONTROL_TYPE_NONE && c.ap.carCos) carLights(c);
    }
    for (const auto& source : sceneryLights)
        add(source.light, source.priority);
    lightCount = std::min<int>(candidates.size(), questWorldLights);
    const bool full = int(candidates.size()) > lightCount;
    std::partial_sort(candidates.begin(), candidates.begin()+lightCount+int(full), candidates.end(),
                      [](const Light& a,const Light& b){ return a.score > b.score; });
    for (int i=0; i<lightCount; ++i) {
        selected[i] = candidates[i];
        if (full) {
            const float gap = selected[i].score - candidates[lightCount].score;
            selected[i].colour = selected[i].colour * std::min(1.f, 8.f*gap/selected[i].score);
        }
    }
    const int signalCount = std::min<int>(signals.size(), questVehicleSignals);
    std::partial_sort(signals.begin(), signals.begin()+signalCount, signals.end(),
                      [](const Light& a, const Light& b){ return a.score > b.score; });
    std::copy_n(signals.begin(), signalCount, selected.begin()+lightCount);
    lightCount += signalCount;
}

namespace {
using RGB = std::array<float,3>;
struct CityAir { RGB sun, shade, duskSun, duskShade, night; float start, mid; };
constexpr CityAir desertAir = {{1.14f,1.03f,.86f},{.95f,.91f,1.04f},{1.43f,.91f,.56f},{.97f,.80f,1.04f},{.79f,.85f,1.12f},102,.35f};
constexpr CityAir palettes[] = {
    {{1.04f,1.01f,.95f},{.88f,.96f,1.08f},{1.32f,.87f,.61f},{.76f,.87f,1.08f},{.85f,.94f,1.04f},96,.32f},
    {{1.12f,1.05f,.90f},{.87f,.99f,1.08f},{1.27f,.95f,.78f},{.85f,.96f,1.06f},{.87f,.98f,1.02f},88,.37f},
    desertAir, // Las Vegas
    {{1.06f,1.05f,.98f},{.85f,.98f,1.07f},{1.32f,1.01f,.72f},{.80f,.95f,1.08f},{.80f,.92f,1.07f},106,.39f},
    // PS1 cities, in catalog order. The horizon colours still come from their original panoramas.
    {{1.09f,1.05f,.94f},{.85f,.99f,1.09f},{1.30f,.95f,.74f},{.81f,.95f,1.08f},{.85f,.96f,1.06f},90,.39f},
    {{1.03f,1.02f,.98f},{.86f,.95f,1.10f},{1.22f,.94f,.79f},{.78f,.90f,1.12f},{.84f,.94f,1.10f},72,.45f},
    {{1.12f,1.04f,.92f},{.94f,.94f,1.02f},{1.36f,.91f,.66f},{.93f,.87f,1.04f},{.89f,.92f,1.06f},85,.41f},
    {{1.04f,1.01f,.95f},{.86f,.95f,1.08f},{1.29f,.90f,.68f},{.79f,.89f,1.09f},{.81f,.91f,1.09f},94,.34f},
    {{1.03f,1.02f,.99f},{.90f,.96f,1.06f},{1.20f,.95f,.83f},{.84f,.91f,1.06f},{.86f,.94f,1.05f},86,.39f},
    desertAir  // Dirt Track keeps the horizon from TRAIN's own panorama.
};
static_assert(std::size(palettes) == CITY_GARAGE, "Every outdoor level needs an atmosphere");
void paletteTints(float* sunlit, float* shade, float* sky) {
    if (!EnhancementEnabled(Enhancement::grade) || QuestBenchmarkOmitsGrade(QuestBenchmarkSelectedEffect())) {
        std::fill_n(sunlit,3,1.f);
        std::fill_n(shade,3,1.f);
        std::fill_n(sky,3,1.f);
        return;
    }
    const int city = GameLevel;
    if (unsigned(city) >= std::size(palettes)) {
        std::fill_n(sky,3,1.f);
        return;
    }
    const auto& p = palettes[city];
    const bool night = gTimeOfDay == TIME_NIGHT;
    const bool twilight = gTimeOfDay == TIME_DUSK || gTimeOfDay == TIME_DAWN;
    const bool clouds = gWeather == WEATHER_RAIN || gWeather == WEATHER_WET || gWeather == WEATHER_SNOW;
    const float warmth = clouds ? .08f : twilight ? (gTimeOfDay == TIME_DUSK ? 1.f : .73f) : 0.f;
    for (int i=0; i<3; ++i) {
        float direct = p.sun[i] + warmth*(p.duskSun[i]-p.sun[i]);
        float ambient = p.shade[i] + warmth*(p.duskShade[i]-p.shade[i]);
        sunlit[i] = clouds ? .6f + .4f*direct : direct;
        shade[i] = night ? p.night[i] : clouds ? .55f + .45f*ambient : ambient;
        sky[i] = night ? .65f+.35f*p.night[i] : .69f+.31f*direct;
    }
}
void atmosphere(QuestEyeLights& eye, const VECTOR& centre) {
    const int city = GameLevel;
    if (unsigned(city) >= std::size(palettes)) {
        // Indoor city meshes use their baked lighting and a neutral ambient multiplier.
        std::fill_n(eye.air[9],3,1.f);
        return;
    }
    const auto& p = palettes[city];
    const bool night = gTimeOfDay == TIME_NIGHT;
    const bool clouds = gWeather == WEATHER_RAIN || gWeather == WEATHER_WET || gWeather == WEATHER_SNOW;
    paletteTints(eye.air[8],eye.air[9],eye.air[12]);
    const auto& sun = QuestSunDirection();
    const float length = std::sqrt(float(sun.vx)*sun.vx + float(sun.vy)*sun.vy + float(sun.vz)*sun.vz);
    QuestHorizonAir(eye.air);
    const float flash = CityWeather::skyFlash();
    eye.air[4][3] = flash;
    eye.air[0][3] = QuestLampDarkness();
    eye.air[1][3] = (GameLevel == 1 || GameLevel == 3 || IsDriver1City(GameLevel)) ? .38f : .24f;
    eye.air[2][3] = centre.vy/256.f;
    eye.air[3][3] = (centre.vy-camera_position.vy)/256.f;
    for (int i=0; i<3; ++i) {
        for (int sector=0; sector<8; ++sector)
            eye.air[sector][i] = eye.air[sector][i]*eye.air[12][i] + flash;
        eye.air[8][i] += .65f*flash;
        eye.air[9][i] += .65f*flash;
        const auto& r = inv_camera_matrix.m[i];
        eye.air[11][i] = (r[0]*float(sun.vx)+r[1]*float(sun.vy)+r[2]*float(sun.vz))/(ONE*length);
    }
    eye.setPaintTints(IsDriver1City(city) && gTimeOfDay == TIME_DAY);
    eye.air[11][3] = night ? 0.f : clouds ? .32f : 1.f;
    eye.air[8][3] = p.start - (clouds ? 20.f : 0.f);
    eye.air[9][3] = (QuestHasCity() ? CityViewRadius(GameLevel) : questSceneryRadius * MAP_CELL_SIZE) / 256.f;
    eye.air[10][0] = (camera_position.vx-centre.vx)/256.f;
    eye.air[10][1] = (camera_position.vz-centre.vz)/256.f;
    eye.air[10][2] = centre.vx/256.f;
    eye.air[10][3] = centre.vz/256.f;
    eye.air[12][3] = EnhancementEnabled(Enhancement::haze) ? (night ? .22f : p.mid + (clouds ? .17f : 0.f)) : -1.f;
}
} // namespace

void QuestTintSkyClear(float rgb[3]) {
    float sun[3], shade[3], sky[3];
    paletteTints(sun,shade,sky);
    const float flash = CityWeather::skyFlash();
    for (int i=0; i<3; ++i) rgb[i] = rgb[i]*sky[i] + flash;
}

const QuestEyeLights& QuestPrepareEyeLights(const VECTOR& centre) {
    static QuestEyeLights eye;
    eye={};
    if (QuestInPedGallery()) {
        // Gallery packets have no city materials, lights or shadow map.
        eye.water[4][2] = -1.f;
        QuestUploadLights(eye);
        return eye;
    }
    QuestWaterUniforms(eye.water);
    eye.water[5][2] = EnhancementEnabled(Enhancement::water);
    eye.water[5][3] = EnhancementEnabled(Enhancement::reflections);
    atmosphere(eye, centre);
    for (int axis = 0; axis < 3; ++axis)
        eye.worldY[axis] = inv_camera_matrix.m[axis][1] / float(ONE);
    eye.worldY[3] = camera_position.vy / 256.f;
    QuestSunShadowUniforms(eye);
    const QuestLightView view = GetPresentationLightView();
    eye.bounds[0] = current->disp.disp.w * .5f;
    eye.bounds[1] = current->disp.disp.h * .5f;
    eye.tileScale[0] = float(questLightColumns)/view.width;
    eye.tileScale[1] = float(questLightRows)/view.height;
    if (FrameCnt == 0) {
        QuestUploadLights(eye);
        return eye;
    }
    const auto columns = tilePlanes<questLightColumns>(view.left,view.right,{1,0,0});
    const auto rows = tilePlanes<questLightRows>(view.down,view.up,{0,-1,0});
    for (int i=0; i<lightCount; ++i) {
        const auto& l = selected[i];
        const Vec p = rotate(inv_camera_matrix, (l.pos-camera())*(1.f/256));
        const Vec d = rotate(inv_camera_matrix, l.direction);
        const Vec up = rotate(inv_camera_matrix, l.cutoffNormal);
        const bool headlamp = !l.wallDistance && l.cutoffNormal.length2() > .5f;
        const Cone beam(d,l.outer), dipped(up*(-1.f),headlamp ? -.08f : -1.f);
        auto extent = [&](Vec n) {
            return dot(n,p) + l.radius*std::min(beam.reach(n),dipped.reach(n)) + .01f;
        };
        const float farZ = extent({0,0,1});
        if (farZ <= 0.f) continue;
        const float nearZ = -extent({0,0,-1});
        const int index = eye.count;
        bool visible = false;
        unsigned visibleColumns = 0;
        for (int x=0; x<questLightColumns; ++x)
            if (extent(columns[x]) >= 0.f && extent(columns[x+1]*(-1.f)) >= 0.f)
                visibleColumns |= 1u << x;
        if (!visibleColumns) continue;
        for (int y=0; y<questLightRows; ++y) {
            if (extent(rows[y]) < 0.f || extent(rows[y+1]*(-1.f)) < 0.f) continue;
            const float bottom = view.down + (view.up-view.down)*y/questLightRows;
            const float top = bottom + (view.up-view.down)/questLightRows;
            for (int x=0; x<questLightColumns; ++x) {
                if (!(visibleColumns & (1u << x))) continue;
                const float left = view.left + (view.right-view.left)*x/questLightColumns;
                const float right = left + (view.right-view.left)/questLightColumns;
                for (int slice=0; slice<questDepthSlices; ++slice) {
                    const float front = std::max(nearZ,slice ? questSliceDepths[slice-1] : 0.f);
                    const float back = slice+1==questDepthSlices ? farZ : std::min(farZ,questSliceDepths[slice]);
                    if (back < front) continue;
                    // A plane tangent to the cone on the cluster's side can exclude
                    // a diagonal beam even when its X, Y and Z projections all overlap.
                    if (beam.cosine > 0.f) {
                        const float z = .5f*(front+back);
                        const Vec toCell = Vec{.5f*(left+right)*z,-.5f*(bottom+top)*z,z} - p;
                        const Vec side = toCell - beam.axis*dot(toCell,beam.axis);
                        const float length = sqrtf(side.length2());
                        if (length > .001f) {
                            const Vec n = beam.axis*beam.sine - side*(beam.cosine/length);
                            const float slope = std::max(left*n.x,right*n.x) + std::max(-top*n.y,-bottom*n.y) + n.z;
                            if (std::max(front*slope,back*slope) < dot(n,p)-.01f) continue;
                        }
                    }
                    visible = true;
                    const int tile = slice*questTileCount + y*questLightColumns + x;
                    eye.tiles[tile / 4][tile % 4] |= 1 << index;
                }
            }
        }
        if (!visible) continue;
        eye.lights[eye.count++] = {{p.x,p.y,p.z,1.f/(l.radius*l.radius)},
            {l.colour.x,l.colour.y,l.colour.z,l.outer},
            {d.x,d.y,d.z,l.outer > -1.f ? 1.f/(l.inner-l.outer) : 0.f},
            {up.x,up.y,up.z,headlamp ? 1.f : -l.wallDistance}};
        eye.bounds[2] = std::max(eye.bounds[2],farZ);
    }
    QuestUploadLights(eye);
    return eye;
}
