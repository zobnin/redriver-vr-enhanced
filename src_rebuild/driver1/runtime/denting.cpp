#include "driver1/cities.h"
#include "driver2.h"
#include "C/cars.h"
#include "C/denting.h"
#include "chassis.h"
#include "C/draw.h"
#include "C/mission.h"
#include "C/system.h"
#include "C/texture.h"
#include <algorithm>
#include <array>
#include <string>

namespace {
// DT?.BIN stores all nine bodies' vertex lists first, then all polygon lists.
struct DiscZones {
    u_char header[4];
    u_char vertices[9][6][50];
    u_char faces[9][6][70];
};
static_assert(sizeof(DiscZones) == 6484);
using Stages = std::array<u_char, 4>;
struct BodyZones {
    u_char vertices[MAX_DENTING_VERTS]{}, faces[MAX_DENTING_UVS]{};
    Stages offsets[MAX_DENTING_UVS]{};
};
BodyZones bodies[MAX_CAR_RESIDENT_MODELS];

template <size_t N> bool decodeZones(const u_char (&lists)[6][N], u_char* masks, int count) {
    for (int zone = 0; zone < 6; ++zone) {
        const auto& row = lists[zone];
        const auto* end = std::find(row, row + N, 255);
        if (end == row || end == row + N || std::any_of(row, end, [=](int index) { return index >= count; }))
            return false;
        for (auto* id = row; id != end; ++id)
            masks[*id] |= 1 << zone;
    }
    return true;
}

bool readBodyZones(BodyZones& body, int model, int vertices, int faces) {
    const char* files[] = {"DTM", "DTF", "DTL", "DTN", "DTC", "DTM", "DTI"};
    const char* file = files[GameLevel - CITY_MIAMI];
    int index = model >= 8 ? model - 8 : model + 6;
    if (GameLevel == CITY_GARAGE && model == Driver1::garageParkedModel) {
        file = "DTL"; // PLAYER1LA uses the LA player car's vertex and face order.
        index = 0;
    }
    if (index < 0 || index >= 9 || (GameLevel == CITY_TRAIN && model == 0)) return false;
    char path[32];
    snprintf(path, sizeof(path), "D1PACK1\\%s.BIN", file);
    DiscZones disc;
    return FileExists(path) && LoadfileSeg(path, (char*)&disc, 0, sizeof(disc)) == sizeof(disc) &&
           decodeZones(disc.vertices[index], body.vertices, vertices) &&
           decodeZones(disc.faces[index], body.faces, faces);
}

// Each damage image uses the clean panel's palette. Select only images that
// fit at the same V on the same page, including the single DAM variant on AI cars.
Stages panelOffsets(int page, int slot) {
    Stages offsets{};
    if (page >= tpage_amount || slot >= tpage_texamts[page]) return offsets;
    const auto& clean = tpage_ids[page][slot];
    const std::string name(texturename_buffer + clean.nameoffset);
    const bool staged = name.size() >= 3 && name.compare(name.size() - 3, 3, "DM0") == 0;
    for (int stage = 1; stage <= 3; ++stage) {
        const std::string target = staged ? name.substr(0, name.size() - 1) + char('0' + stage) : name + "DAM";
        offsets[stage] = offsets[stage - 1];
        for (int t = 0; t < tpage_texamts[page]; ++t) {
            const auto& dest = tpage_ids[page][t];
            if (dest.x >= clean.x && clean.y == dest.y && clean.width == dest.width &&
                clean.height == dest.height && target == texturename_buffer + dest.nameoffset) {
                offsets[stage] = dest.x - clean.x;
                break;
            }
        }
    }
    return offsets;
}

// Older imports have the two meshes and their textures but lack the disc zone lists.
// The physics coordinate system reverses X and Z relative to the rendered body.
void zonesFromMesh(BodyZones& body, const SVECTOR* v, int count) {
    auto ends = std::minmax_element(v, v + count, [](const auto& a, const auto& b) { return a.vz < b.vz; });
    const int length = ends.second->vz - ends.first->vz;
    for (int i = 0; i < count; ++i) {
        const int z = v[i].vz - ends.first->vz;
        const int positive = z * 3 < length ? 0 : z * 3 > 2 * length ? 4 : 5;
        const int negative = z * 3 < length ? 1 : z * 3 > 2 * length ? 3 : 2;
        body.vertices[i] = v[i].vx >= 0 ? 1 << positive : 1 << negative;
        if (abs(v[i].vx) < length / 18) body.vertices[i] = (1 << positive) | (1 << negative);
    }
}
} // namespace

// The clean San Francisco pickup references its stage-two front wing for 22 faces.
// Restore both the texture slot (paint palette) and its atlas coordinates before
// building the render mesh and computing the per-face damage offsets.
void Driver1::restoreCleanPanels(MODEL* source) {
    auto* face = GET_RELOC_MODEL_DATA(u_char, source, poly_block);
    for (int i = 0; i < source->num_polys; ++i) {
        const int kind = face[0] & 31;
        const int size = PolySizes[kind];
        if (!size) break;
        auto* poly = face;
        face += size;
        if (kind < 20 || kind > 23) continue;
        const int page = poly[1], slot = poly[2];
        if (page >= tpage_amount || slot >= tpage_texamts[page]) continue;
        const auto& damaged = tpage_ids[page][slot];
        const char* name = texturename_buffer + damaged.nameoffset;
        const size_t len = strlen(name);
        if (len < 3 || name[len-3] != 'D' || name[len-2] != 'M' || name[len-1] < '1' || name[len-1] > '3')
            continue;
        for (int j = 0; j < tpage_texamts[page]; ++j) {
            const auto& clean = tpage_ids[page][j];
            const char* candidate = texturename_buffer + clean.nameoffset;
            if (strncmp(name, candidate, len-1) || strcmp(candidate + len-1, "0") ||
                damaged.width != clean.width || damaged.height != clean.height) continue;
            poly[2] = j;
            auto* uv = poly + (kind >= 22 ? 12 : 8);
            for (int v = 0; v < 3 + (kind & 1); ++v) {
                uv[2*v] += int(clean.x) - damaged.x;
                uv[2*v+1] += int(clean.y) - damaged.y;
            }
            break;
        }
    }
}

void Driver1::prepareDenting(int slot, int bodyNumber, const MODEL* source) {
    auto& body = bodies[slot];
    body = {};
    if (!source || source->num_vertices <= 0 || source->num_vertices > MAX_DENTING_VERTS ||
        source->num_polys < 0 || source->num_polys > MAX_DENTING_UVS)
        return;
    const bool fromDisc = readBodyZones(body, bodyNumber, source->num_vertices, source->num_polys);
    if (!fromDisc) {
        body = {};
        zonesFromMesh(body, GET_RELOC_MODEL_DATA(SVECTOR, source, vertices), source->num_vertices);
    }
    const auto* face = GET_RELOC_MODEL_DATA(u_char, source, poly_block);
    for (int i = 0; i < source->num_polys; ++i) {
        const int type = face[0] & 31;
        if (!PolySizes[type]) break;
        if (type >= 20 && type <= 23) {
            body.offsets[i] = panelOffsets(face[1], face[2]);
            if (!fromDisc) {
                for (int j = 0; j < 3 + (type & 1); ++j)
                    if (face[4 + j] < source->num_vertices) body.faces[i] |= body.vertices[face[4 + j]];
            }
        }
        face += PolySizes[type];
    }
}

void Driver1::dentCar(CAR_DATA* car) {
    const int slot = car->ap.model;
    MODEL* clean = gCarCleanModelPtr[slot];
    MODEL* crushed = gCarDamModelPtr[slot];
    if (!clean || !crushed || crushed->num_vertices != clean->num_vertices ||
        clean->num_vertices > MAX_DENTING_VERTS || clean->num_polys > MAX_DENTING_UVS)
        return;
    const auto& body = bodies[slot];
    const auto* a = GET_MODEL_DATA(SVECTOR, clean, vertices);
    const auto* b = GET_MODEL_DATA(SVECTOR, crushed, vertices);
    // A panel shared by two zones follows the stronger impact. Rebuild from
    // the clean mesh each time so repeated draws, repairs and replay agree.
    int damage[64]{};
    for (int zone = 0; zone < 6; ++zone) {
        const int bit = 1 << zone;
        const int amount = std::clamp<int>(car->ap.damage[zone], 0, 4095);
        for (int mask = 0; mask < bit; ++mask)
            damage[bit | mask] = std::max(damage[mask], amount);
    }
    for (int i = 0; i < clean->num_vertices; ++i) {
        auto& v = gTempCarVertDump[car->id][i];
        const int amount = damage[body.vertices[i]];
        v.vx = a[i].vx + (b[i].vx - a[i].vx) * amount / 4095;
        v.vy = a[i].vy + (b[i].vy - a[i].vy) * amount / 4095;
        v.vz = a[i].vz + (b[i].vz - a[i].vz) * amount / 4095;
    }
    for (int i = 0; i < clean->num_polys; ++i)
        gTempHDCarUVDump[car->id][i].u3 = body.offsets[i][damage[body.faces[i]] >> 10];
}
