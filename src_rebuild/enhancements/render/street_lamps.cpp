#include <GLES3/gl3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "driver2.h"
#include "street_lamps.h"
#include "scenery.h"
#include "lighting.h"
#include "settings.h"
#include "light_gpu.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/objanim.h"

namespace {
constexpr int rowWidth = 1024, tileMetres = 16;
struct Bulb {
    float x, y, z, state; // metres, 2 * kind + brightness
};
struct Fixture {
    CELL_OBJECT object;
    int region, index;
    size_t first, end;
    int brightness;
};
std::vector<Bulb> bulbs;
std::vector<Fixture> fixtures;
GLuint textures[2]; // Cell directory and lamp sockets.
GLuint lampField, groundAtlas;
constexpr int groundUnit = 13, patchSize = tileMetres+1, patchesPerRow = 64;
constexpr int fieldUnit = 10; // Water and paint-sky textures use units 8 and 9.
struct CellEntry { uint32_t bulb, next, patch, changed; };
std::vector<CellEntry> table;
std::vector<std::vector<int>> bulbCells;
std::array<int, 4> lampGrid;

void collect(const CELL_OBJECT& obj, int x, int y, int z, StreetLampKind kind) {
    const auto p = QuestLampSocket(obj, x, y, z, obj.yang * 64);
    bulbs.push_back({p[0] / 256.f, p[1] / 256.f, p[2] / 256.f, 2.f * int(kind) + 1.f});
}
void street(CELL_OBJECT* obj, int x, int y, int z, int type, int) {
    collect(*obj, x, y, z, QuestStreetLampKind(type));
}
void small(CELL_OBJECT* obj, int x, int y, int z, int) {
    collect(*obj, x, y, z, StreetLampKind::Cool);
}
int cell(float v) {
    return int(std::floor(v / tileMetres));
}
float radius(const Bulb& b) {
    return streetLampStyles[int(b.state) / 2][3];
}

// All sockets use one of two axially symmetric emission profiles. Tabulate
// irradiance / distance in normalized cylindrical coordinates so the same
// field lights any road, facade or moving car at its actual height and normal.
void uploadLampField() {
    constexpr int steps = 64;
    std::array<std::array<float,2>, (steps+1)*(2*steps+1)> field;
    for (int y=-steps; y<=steps; ++y) {
        for (int x=0; x<=steps; ++x) {
            const float h = float(y)/steps, radial = float(x)/steps;
            const float squared = h*h + radial*radial;
            const float inverse = 1.f/sqrtf(std::max(squared,.0001f));
            const float falloff = std::max(0.f,1.f-squared);
            auto& texel = field[(y+steps)*(steps+1)+x];
            for (int kind=0; kind<2; ++kind) {
                const float end = kind == 0 ? .63f : .60f;
                const float t = std::clamp((h*inverse+.12f)/(end+.12f),0.f,1.f);
                texel[kind] = falloff*falloff * t*t*(3.f-2.f*t) * inverse;
            }
        }
    }
    glGenTextures(1,&lampField);
    glActiveTexture(GL_TEXTURE0 + fieldUnit);
    glBindTexture(GL_TEXTURE_2D,lampField);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RG16F,steps+1,2*steps+1,0,GL_RG,GL_FLOAT,field.data());
}

// Cache diffuse irradiance at one-metre intervals on the local street plane.
// Walls, raised decks, slopes and glossy materials still use the bulb list.
void bakeGround(int w, int h) {
    GLint maxSize;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxSize);
    const int capacity = patchesPerRow*(maxSize/patchSize);
    std::vector<std::array<float,4>> atlas;
    const int stride = patchSize*patchesPerRow;
    int patches = 0;
    for (int i=0; i<w*h && patches<capacity; ++i) {
        if (!table[i].bulb) continue;
        const int x = (lampGrid[0]+i%w)*tileMetres, z = (lampGrid[1]+i/w)*tileMetres;
        int y;
        if (!QuestStreetHeight((x+tileMetres/2)*256,(z+tileMetres/2)*256,y)) continue;
        const float height = y/256.f;
        const int column = patches%patchesPerRow, row = patches/patchesPerRow;
        if (!column) atlas.resize((row+1)*patchSize*stride);
        table[i].patch = ++patches;
        for (int v=0; v<patchSize; ++v) {
            auto* line = atlas.data()+(row*patchSize+v)*stride+column*patchSize;
            for (int u=0; u<patchSize; ++u) line[u][3] = height;
        }
        for (auto entry=table[i]; entry.bulb; entry=table[entry.next]) {
            const auto& b = bulbs[entry.bulb-1];
            const int kind = int(b.state)/2;
            const auto& style = streetLampStyles[kind];
            const float r = style[3], dy = (height-b.y)/r;
            for (int v=0; dy>0.f && v<patchSize; ++v) {
                auto* line = atlas.data()+(row*patchSize+v)*stride+column*patchSize;
                const float dz = (z+v-b.z)/r;
                for (int u=0; u<patchSize; ++u) {
                    const float dx = (x+u-b.x)/r;
                    const float squared = dx*dx+dy*dy+dz*dz;
                    if (squared >= 1.f) continue;
                    const float facing = dy/std::sqrt(std::max(squared,.0001f/(r*r)));
                    const float t = std::clamp((facing+.12f)/(kind==2 ? .72f : .75f),0.f,1.f);
                    const float gain = facing*(1.f-squared)*(1.f-squared)*t*t*(3.f-2.f*t);
                    for (int k=0; k<3; ++k) line[u][k] += style[k]*gain;
                }
            }
            if (!entry.next) break;
        }
    }
    if (atlas.empty()) return;
    glActiveTexture(GL_TEXTURE0+groundUnit);
    glGenTextures(1,&groundAtlas);
    glBindTexture(GL_TEXTURE_2D,groundAtlas);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,stride,int(atlas.size()/stride),0,GL_RGBA,GL_FLOAT,atlas.data());
}

void upload(int i, int internal, int format, int type, int w, int h, const void* data, int filter) {
    glActiveTexture(GL_TEXTURE4 + i);
    glBindTexture(GL_TEXTURE_2D, textures[i]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, type, data);
}
} // namespace

std::array<float, 3> QuestLampSocket(const CELL_OBJECT& object, int x, int y, int z, int yaw) {
    const float cs = RCOS(yaw) / float(ONE), sn = RSIN(yaw) / float(ONE);
    return {object.pos.vx + cs * x + sn * z, float(object.pos.vy + y), object.pos.vz + cs * z - sn * x};
}

void QuestResetStreetLamps() {
    glDeleteTextures(1,&groundAtlas);
    groundAtlas = 0;
    table.clear();
    bulbCells.clear();
    glDeleteTextures(1,&lampField);
    lampField = 0;
    glDeleteTextures(2, textures);
    std::fill_n(textures, 2, 0u);
    lampGrid = {};
    bulbs.clear();
    fixtures.clear();
}

void QuestIndexStreetLamps(CELL_OBJECT& object, int region, int packedIndex) {
    const size_t first = bulbs.size();
    QuestVisitStreetSockets(&object, street, small);
    if (bulbs.size() != first)
        fixtures.push_back({object, region, packedIndex, first, bulbs.size(), 140});
}

QuestLampUniforms QuestLocateLampUniforms(unsigned program) {
    glUniform1i(glGetUniformLocation(program, "lampCells"), 4);
    glUniform1i(glGetUniformLocation(program, "lampBulbs"), 5);
    glUniform1i(glGetUniformLocation(program, "lampField"), fieldUnit);
    glUniform1i(glGetUniformLocation(program, "lampGround"), groundUnit);
    glUniform4fv(glGetUniformLocation(program, "lampStyles"), 3, streetLampStyles[0]);
    return {glGetUniformLocation(program, "lampGrid"), glGetUniformLocation(program, "lampWorldY"),
            glGetUniformLocation(program, "u_wetSurfaces"), glGetUniformLocation(program, "u_sunCover")};
}

void QuestSetLampUniforms(const QuestLampUniforms& uniforms, const QuestEyeLights& eye) {
    glUniform1i(uniforms.wet,gWeather == WEATHER_RAIN || gWeather == WEATHER_WET);
    glUniform4fv(uniforms.worldY, 1, eye.worldY);
    glUniform4fv(uniforms.sunCover, 1, eye.sunCover);
    if (!QuestCityLampsOn()) {
        glUniform4i(uniforms.grid, 0, 0, 0, 0);
        return;
    }
    glUniform4iv(uniforms.grid, 1, lampGrid.data());
}

void QuestUploadStreetLamps() {
    if (bulbs.empty())
        return;
    int x0 = cell(bulbs[0].x), x1 = x0, z0 = cell(bulbs[0].z), z1 = z0;
    for (const auto& b : bulbs) {
        const float r = radius(b);
        x0 = std::min(x0, cell(b.x - r));
        x1 = std::max(x1, cell(b.x + r));
        z0 = std::min(z0, cell(b.z - r));
        z1 = std::max(z1, cell(b.z + r));
    }
    const int w = x1 - x0 + 1, h = z1 - z0 + 1;
    lampGrid = {x0, z0, w, h};
    auto visitCells = [&](const Bulb& b, auto visit) {
        const float r = radius(b);
        for (int z = cell(b.z - r); z <= cell(b.z + r); ++z)
            for (int x = cell(b.x - r); x <= cell(b.x + r); ++x) {
                const float dx = b.x-std::clamp(b.x,float(x*tileMetres),float((x+1)*tileMetres));
                const float dz = b.z-std::clamp(b.z,float(z*tileMetres),float((z+1)*tileMetres));
                if (dx*dx + dz*dz < r*r) visit((z - z0) * w + x - x0);
            }
    };
    // Empty and single-bulb cells need only the directory fetch. An overflow
    // entry has the same layout; coincident lamps have no fixed count limit.
    table.assign(w*h,{});
    bulbCells.resize(bulbs.size());
    for (size_t i=0; i<bulbs.size(); ++i) {
        visitCells(bulbs[i], [&](int cellIndex) {
            bulbCells[i].push_back(cellIndex);
            CellEntry entry{uint32_t(i+1),0,0,0};
            if (table[cellIndex].bulb) {
                entry.next = uint32_t(table.size());
                const auto previous = table[cellIndex];
                table.push_back(previous);
            }
            table[cellIndex] = entry;
        });
    }
    const int rows = (table.size()+rowWidth-1)/rowWidth;
    table.resize(rows*rowWidth);

    GLint active;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGenTextures(2, textures);
    uploadLampField();
    bakeGround(w,h);
    upload(0, GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, rowWidth, rows, table.data(), GL_NEAREST);
    const int bulbRows = (bulbs.size() + rowWidth - 1) / rowWidth;
    auto packed = bulbs;
    packed.resize(bulbRows * rowWidth);
    upload(1, GL_RGBA32F, GL_RGBA, GL_FLOAT, rowWidth, bulbRows, packed.data(), GL_NEAREST);
    glActiveTexture(active);
}

bool QuestCityLampsOn() {
    return gLightsOn && textures[0] && QuestHasCity() && EnhancementEnabled(Enhancement::lights);
}

QuestMaterialLight QuestMaterialLightMode(const QuestEyeLights& eye) {
    if (!QuestCityLampsOn()) return eye.count ? QuestMaterialLight::noStreetLamps : QuestMaterialLight::noLocalLights;
    return eye.bounds[3] == 0.f ? QuestMaterialLight::noSunShadows : QuestMaterialLight::mixed;
}

void QuestUpdateStreetLamps() {
    if (!QuestCityLampsOn())
        return;
    GLint active{};
    bool dirty = false;
    for (auto& f : fixtures) {
        const int brightness = QuestCityObjectExists(f.region, f.index) ? QuestLampBrightness(f.object) : 0;
        if (brightness == f.brightness)
            continue;
        if (!dirty) {
            glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
            glActiveTexture(GL_TEXTURE5);
            glBindTexture(GL_TEXTURE_2D, textures[1]);
            dirty = true;
        }
        for (size_t i = f.first; i < f.end; ++i) {
            auto& b = bulbs[i];
            b.state = 2 * (int(b.state) / 2) + brightness / 140.f;
            // A flickering or knocked-down lamp invalidates only the overlapping
            // street patches. Use the actual brightness until every bulb is restored.
            if ((brightness == 140) != (f.brightness == 140)) {
                glActiveTexture(GL_TEXTURE4);
                for (int cellIndex : bulbCells[i]) {
                    auto& entry = table[cellIndex];
                    if (!entry.patch) continue;
                    if (brightness == 140) --entry.changed; else ++entry.changed;
                    glTexSubImage2D(GL_TEXTURE_2D,0,cellIndex%rowWidth,cellIndex/rowWidth,1,1,
                                   GL_RGBA_INTEGER,GL_UNSIGNED_INT,&entry);
                }
                glActiveTexture(GL_TEXTURE5);
            }
            glTexSubImage2D(GL_TEXTURE_2D, 0, i % rowWidth, i / rowWidth, 1, 1, GL_RGBA, GL_FLOAT, &b);
        }
        f.brightness = brightness;
    }
    if (dirty)
        glActiveTexture(active);
}
