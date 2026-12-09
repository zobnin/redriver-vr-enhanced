#include "driver2.h"
#include "fixtures.h"
#include "C/civ_ai.h"
#include "C/draw.h"
#include "C/texture.h"
#include <initializer_list>

namespace Driver1 {
// Model IDs and bulb positions are resolved from the imported city on load.
ANIMATED_OBJECT lights[] = {
    {0, -1, "TLIGHT00", 0},  {1, -1, "TLIGHT01", 0},  {2, -1, "TLIGHT02", 0},  {3, -1, "TLIGHT03", 0},
    {4, -1, "TLIGHT04", 0},  {5, -1, "TLIGHT05", 0},  {6, -1, "TLIGHT06", 0},  {7, -1, "TLIGHT07", 0},
    {8, -1, "TLIGHT08", 0},  {9, -1, "TLIGHT09", 0},  {10, -1, "TLIGHT10", 0}, {11, -1, "TLIGHT11", 0},
    {12, -1, "TLIGHT12", 0}, {13, -1, "TLIGHT13", 0}, {14, -1, "TLIGHT14", 0}, {15, -1, "TLIGHT15", 0},
    {16, -1, "TLIGHT16", 0}, {17, -1, "TLIGHT17", 0}, {18, -1, "TLIGHT18", 0}, {19, -1, "SLIGHT00", 1},
    {20, -1, "SLIGHT01", 1}, {21, -1, "SLIGHT02", 1}, {22, -1, "SLIGHT03", 1}, {23, -1, "SLAMP1", 1},
    {24, -1, "SLAMP2", 1},   {25, -1, "SLAMP3", 1},
};
struct Socket {
    int x, y, z, dx, dy, facing;
};
struct Fixture {
    int count;
    Socket bulbs[4];
};
static Fixture fixtures[numberOf(lights)];

void registerFixture(int model, const MODEL* mesh, const MODEL* geometry) {
    if (!geometry || !geometry->num_vertices) return;
    int id = 0;
    while (id < numberOf(lights) && lights[id].model_num != model)
        ++id;
    if (id == numberOf(lights)) return;
    auto& fixture = fixtures[id];
    fixture.count = 0;
    const auto* vertices = GET_RELOC_MODEL_DATA(SVECTOR, geometry, vertices);
    if (lights[id].LitPoly) {
        // A street lamp's highest vertices enclose its head, also on billboard models.
        int top = vertices[0].vy;
        for (int i = 1; i < geometry->num_vertices; ++i)
            top = MIN(top, vertices[i].vy);
        int x = 0, z = 0, count = 0;
        for (int i = 0; i < geometry->num_vertices; ++i) {
            if (vertices[i].vy > top + 42) continue;
            x += vertices[i].vx;
            z += vertices[i].vz;
            ++count;
        }
        fixture.bulbs[fixture.count++] = {x / count, top + 32, z / count};
        return;
    }
    // Each signal face is a flat three-lamp panel. Miami mounts them horizontally.
    auto* raw = GET_RELOC_MODEL_DATA(unsigned char, mesh, poly_block);
    for (int i = 0; i < mesh->num_polys && fixture.count < 4; ++i) {
        int kind = raw[0] & 31, size = PolySizes[kind];
        const auto* f = reinterpret_cast<const PL_POLYFT4*>(raw);
        if (!size) break;
        raw += size;
        if ((kind != 11 && kind != 21 && kind != 23) || f->texture_set >= tpage_amount ||
            f->texture_id >= tpage_texamts[f->texture_set])
            continue;
        const char* name = texturename_buffer + tpage_ids[f->texture_set][f->texture_id].nameoffset;
        bool horizontal = !strcmp(name, "8BIT029");
        if (!horizontal && strcmp(name, "TLIGHTS") && strcmp(name, "LIGHTS2") && strcmp(name, "LIGHTS")) continue;
        int xmin = 32767, ymin = 32767, zmin = 32767, xmax = -32768, ymax = -32768, zmax = -32768;
        for (int index : {f->v0, f->v1, f->v2, f->v3}) {
            if (index >= geometry->num_vertices) return;
            const auto& v = vertices[index];
            xmin = MIN(xmin, v.vx);
            xmax = MAX(xmax, v.vx);
            ymin = MIN(ymin, v.vy);
            ymax = MAX(ymax, v.vy);
            zmin = MIN(zmin, v.vz);
            zmax = MAX(zmax, v.vz);
        }
        const int w = xmax - xmin, h = ymax - ymin;
        if (zmax - zmin > 4 ||
            (horizontal ? w < 190 || w > 270 || h < 75 || h > 115 : w < 120 || w > 175 || h < 290 || h > 400))
            continue;
        const bool reverse = !horizontal && zmin > 0;
        fixture.bulbs[fixture.count++] = {(xmin + xmax) / 2,         (ymin + ymax) / 2,
                                          zmin + (reverse ? 3 : -3), horizontal ? w / 3 : 0,
                                          horizontal ? 0 : h / 3,    reverse ? 2048 : 0};
    }
}

void clearFixtures() {
    memset(fixtures, 0, sizeof(fixtures));
}

void visitFixture(CELL_OBJECT* cop, int type, bool lampsOn, LightVisitor trafficSignal, LightVisitor streetLamp) {
    const int yang = cop->yang * 64;
    if (unsigned(type) >= numberOf(lights)) return;
    const auto& fixture = fixtures[type];
    for (int i = 0; i < fixture.count; ++i) {
        const auto& b = fixture.bulbs[i];
        if (lights[type].LitPoly) {
            if (lampsOn) streetLamp(cop, b.x, b.y, b.z, 0, 3);
        } else {
            const int facing = (yang + b.facing) & 4095;
            int phase = junctionLightsPhase[((facing + 128) >> 10) & 1];
            if (phase >= 1 && phase <= 3)
                trafficSignal(cop, b.x + (phase - 2) * b.dx, b.y + (phase - 2) * b.dy, b.z, 0x200 << (phase - 1),
                              facing);
        }
    }
}
} // namespace Driver1
