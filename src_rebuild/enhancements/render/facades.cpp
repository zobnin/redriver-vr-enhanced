#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include "settings.h"
#include "driver2.h"
#include "C/draw.h"
#include "C/mission.h"
#include "C/texture.h"
#include "facades.h"
#include "driver1/runtime/materials.h"

namespace {
struct Material {
    int page, slot, u0, v0, u1, v1;
};
Material texture(const char* name) {
    int page, slot;
    const auto* t = GetTEXINFName(const_cast<char*>(name), &page, &slot);
    if (!t || unsigned(page) >= 128 || unsigned(slot) >= TEXTURE_PALETTES_PER_PAGE)
        return {-1};
    return {page,
            slot,
            t->x,
            t->y,
            t->x + (t->width ? t->width : 256) - 1,
            t->y + (t->height ? t->height : 256) - 1};
}

struct Point {
    int x, y, z;
};
struct WallFrame {
    Point center{};
    float tx = 1, tz = 0; // Local +X follows the facade; local +Z points into the building.
    Point world(Point p) const {
        return {center.x + int(std::lround(p.x * tx - p.z * tz)), center.y + p.y,
                center.z + int(std::lround(p.x * tz + p.z * tx))};
    }
};
using Quad = std::array<CityVertex, 4>;
struct Builder {
    std::vector<CityVertex>& output;
    Material stone, awning, grating, railing;
    WallFrame frame{};
    std::vector<CityVertex> attachments;
    bool attachment{};
    void emit(const Quad& q) {
        auto& vertices = attachment ? attachments : output;
        vertices.insert(vertices.end(), {q[0], q[1], q[3], q[1], q[2], q[3]});
    }
    void face(Point a, Point b, Point c, Point d, const Material& m, bool doubleSided = false) {
        SVECTOR p[4]{};
        int i = 0;
        for (auto v : {a, b, c, d}) {
            v = frame.world(v);
            p[i++] = {short(v.x), short(v.y), short(v.z)};
        }
        const bool canvas = &m == &awning;
        const int surface = canvas ? (doubleSided ? cityCanvasTop : cityCanvasHem) : normalIndex(p, 0x03020100) & 31;
        const auto shade = uint8_t(surface | (attachment ? cityNoSunShadow : 0));
        Quad q;
        for (int k = 0; k < 4; ++k)
            q[k] = {p[k].vx,
                    p[k].vy,
                    p[k].vz,
                    uint8_t(k == 1 || k == 2 ? m.u1 : m.u0),
                    uint8_t(k >= 2 ? m.v1 : m.v0),
                    uint8_t(m.page),
                    uint8_t(m.slot),
                    shade};
        emit(q);
        if (doubleSided) {
            std::swap(q[1], q[3]);
            if (canvas)
                for (auto& v : q) v.shade = cityCanvasUnderside | cityNoSunShadow;
            emit(q);
        }
    }
    // Facing the block, X runs along the curb, Y increases downwards, Z goes into the building.
    void box(int l, int r, int t, int b, int front, int back, const Material& m) {
        face({l, t, front}, {r, t, front}, {r, b, front}, {l, b, front}, m);
        face({r, t, back}, {l, t, back}, {l, b, back}, {r, b, back}, m);
        face({l, t, back}, {l, t, front}, {l, b, front}, {l, b, back}, m);
        face({r, t, front}, {r, t, back}, {r, b, back}, {r, b, front}, m);
        face({l, t, back}, {r, t, back}, {r, t, front}, {l, t, front}, m);
        face({l, b, front}, {r, b, front}, {r, b, back}, {l, b, back}, m);
    }
    void canopy(int l, int r, int wall) {
        const int z = wall - 255;
        face({l, 0, wall}, {r, 0, wall}, {r, 65, z}, {l, 65, z}, awning, true);
        box(l, r, 65, 98, z, z + 15, awning);
        for (int x : {l + 28, r - 40})
            face({x, 65, z + 15}, {x, 65, wall}, {x, 140, wall}, {x, 80, z + 15}, stone, true);
    }
    void balcony(int x, int floor, int wall) {
        const int l = x - 179, r = x + 179, z = wall - 208;
        box(l, r, floor, floor + 28, z, wall + 8, stone);
        face({l, floor - 164, z}, {r, floor - 164, z}, {r, floor, z}, {l, floor, z}, railing, true);
        for (int edge : {l, r})
            face({edge, floor - 164, wall}, {edge, floor - 164, z}, {edge, floor, z}, {edge, floor, wall},
                 railing, true);
    }
    void stairs(int wall) {
        const int l = -525, r = 430, left = l + 190, right = r - 190, outer = wall - 255;
        // Alternating flights join the landings at their open ends.
        for (int level = 0; level < 4; ++level) {
            const int floor = -820 - level * 512;
            const bool atLeft = (level % 2) == 0;
            const int a = atLeft ? l : right, b = atLeft ? left : r;
            box(a, b, floor, floor + 22, outer, wall + 5, grating);
            face({a, floor - 156, outer}, {b, floor - 156, outer}, {b, floor, outer}, {a, floor, outer},
                 railing, true);
            const int edge = atLeft ? l : r;
            face({edge, floor - 156, outer}, {edge, floor - 156, wall}, {edge, floor, wall},
                 {edge, floor, outer}, railing, true);
            if (level == 3)
                break;
            const int from = atLeft ? left : right, to = atLeft ? right : left;
            for (int step = 0; step < 11; ++step) {
                int x0 = from + (to - from) * step / 11, x1 = from + (to - from) * (step + 1) / 11;
                int y = floor - (step + 1) * 512 / 12;
                face({x0, y, wall - 15}, {x1, y, wall - 15}, {x1, y, outer}, {x0, y, outer}, grating, true);
            }
            face({from, floor - 156, outer}, {to, floor - 668, outer}, {to, floor - 512, outer},
                 {from, floor, outer}, railing, true);
        }
    }
};

// Rectangles follow the inner jamb, lintel and sill in the day/night artwork.
// Coordinates are texel centres on a 128 x 64 storefront, independent of model scale.
struct Opening {
    int left, top, right, bottom, depthCm;
    int archRise{}; // Crown to spring line in the 128 x 64 artwork.
};
struct Shop {
    const char* name;
    bool canopy;
    Opening openings[5];
};
constexpr Shop chicagoShops[] = {
    {"DTGENL14", true, {{7, 20, 25, 60, 12}, {32, 18, 84, 45, 7}, {99, 20, 116, 60, 12}}},
    {"CBOT1", false, {{52, 19, 78, 62, 14}}},
    {"DTL10", false, {{6, 4, 44, 55, 6}, {53, 17, 79, 61, 13}, {87, 4, 124, 55, 6}}},
    {"L22", false, {{9, 10, 118, 63, 6}}},
    {"L11", false, {{17, 16, 44, 60, 13}, {70, 17, 109, 45, 7}}},
    {"DTGENL03", false, {{8, 14, 57, 62, 7}, {73, 14, 118, 62, 7}}},
    {"DTGENL04", false, {{7, 23, 59, 58, 7}, {69, 23, 119, 58, 7}}},
    {"DTGENL12", false, {{8, 13, 60, 58, 7}, {70, 13, 118, 58, 7}}},
    {"L02", false, {{16, 15, 78, 62, 6}, {84, 16, 107, 62, 12}}},
    {"L09", true, {{9, 22, 38, 61, 7}, {54, 22, 117, 60, 7}}},
    {"DTL06", false, {{9, 6, 51, 60, 11}, {54, 6, 119, 43, 6}}},
    {"L08", false, {{25, 20, 44, 48, 6}, {77, 20, 89, 43, 6}}},
    {"L12", false, {{7, 21, 51, 45, 6}, {58, 28, 70, 60, 12}, {77, 21, 118, 45, 6}}},
    {"L15", false, {{9, 16, 30, 44, 6}, {40, 16, 68, 44, 6}, {74, 19, 104, 61, 12}}},
    {"DTGENL08", false, {{11, 22, 49, 60, 10}, {80, 22, 115, 59, 7}}},
    {"L04", false, {{8, 27, 49, 49, 6}, {72, 27, 111, 49, 6}}},
    {"WRGLY01", false, {{10, 6, 29, 60, 11}, {70, 6, 114, 48, 7}}},
    {"WRGSHP07", true, {{8, 22, 45, 54, 7}, {50, 23, 77, 62, 12}, {83, 22, 117, 54, 7}}},
    {"CHINAL18", false, {{6, 13, 59, 49, 7}, {89, 20, 118, 61, 12}}},
    {"CHINAL01", true, {{16, 26, 54, 59, 11}, {70, 25, 113, 44, 6}}},
    {"GREEKL16", false, {{10, 14, 31, 59, 11}, {47, 29, 115, 55, 7}}},
    {"GREEKL14", false, {{7, 17, 26, 60, 11}, {33, 17, 118, 47, 7}}},
    {"CABGRN10", false, {{13, 32, 29, 61, 11}, {64, 24, 100, 53, 6}}},
    {"ALLEY", false, {{18, 23, 34, 62, 9}, {91, 17, 111, 49, 6}}},
    {"DTGENL09", false, {{11, 18, 24, 61, 10}, {31, 18, 62, 61, 7}, {76, 18, 111, 61, 7}}},
    {"DTGENL10", false, {{8, 9, 38, 46, 6}, {60, 24, 89, 62, 12}, {99, 10, 121, 47, 6}}},
    {"SDTL02", false, {{13, 15, 79, 49, 7}, {101, 19, 112, 58, 11}}},
    {"SDTL01", false, {{10, 20, 30, 55, 6}, {54, 19, 78, 60, 12}, {103, 21, 117, 54, 6}}},
    {"LINCL05", false, {{17, 15, 72, 50, 7}, {84, 14, 95, 61, 11}, {104, 15, 119, 60, 10}}},
    {"DTGENL07", false, {{9, 22, 54, 60, 8}, {71, 22, 115, 60, 8}}},
    {"DTL05", false, {{9, 20, 23, 61, 12}, {36, 20, 110, 48, 7}}},
};
// Measured on the Miami retail storefronts. A district can repeat a name on another page.
constexpr Shop miamiShops[] = {
    {"BLDBOT08", false, {{3, 9, 69, 62, 12}}},
    {"BLDBOT09", false, {{12, 13, 78, 41, 6}}},
    {"BLDBOT10", false, {{56, 12, 119, 60, 7}}},
    {"BLDBOT11", false, {{21, 4, 66, 47, 6}, {107, 12, 123, 45, 7}}},
    {"BLDBOT12", false, {{20, 17, 77, 47, 6}, {105, 25, 126, 61, 9}}},
    {"BLDBOT13", false, {{15, 31, 47, 52, 6}, {77, 31, 119, 49, 6}}},
    {"BLDBOT14", false, {{31, 30, 95, 52, 6}}},
    {"BLDBOT15", false, {{16, 7, 77, 39, 6}}},
    {"BLDBOT17", false, {{8, 17, 42, 47, 6}, {56, 23, 70, 54, 11}, {84, 8, 120, 48, 6}}},
    {"BLDBOT25", false, {{22, 17, 58, 46, 6}, {68, 17, 104, 46, 6}}},
    {"BLDBOT30", false, {{52, 5, 84, 59, 12}}},
    {"BLDBOT31", false, {{77, 22, 125, 59, 8}}},
    {"BLDBOT33", false, {{11, 30, 45, 62, 10}, {54, 31, 88, 51, 6}}},
    {"BLDBOT34", false, {{2, 5, 39, 47, 6}, {44, 5, 84, 47, 6}, {93, 25, 119, 60, 10}}},
    {"BLDBOT36", false, {{21, 14, 46, 41, 6}, {55, 17, 71, 48, 8}, {81, 13, 105, 52, 6}}},
    {"BLDBOT37", false, {{6, 10, 103, 51, 6}, {110, 31, 124, 58, 10}}},
    {"BLDBOT38", false, {{6, 7, 50, 47, 6}, {58, 23, 91, 58, 10}, {106, 21, 122, 46, 6}}},
    {"BLDBOT39", false, {{21, 24, 67, 57, 6}, {72, 35, 94, 56, 10}}},
    {"BLDBOT40", false, {{29, 24, 59, 59, 11}, {91, 19, 121, 58, 6}}},
    {"BLDBOT41", false, {{32, 19, 70, 48, 6}}},
    {"BLDBOT42", false, {{6, 20, 40, 44, 6}, {85, 21, 110, 59, 9}}},
    {"BLDBOT43", false, {{42, 15, 60, 59, 9}, {65, 15, 119, 56, 6}}},
    {"PISSHOP1", false, {{15, 8, 61, 62, 8}, {71, 8, 115, 62, 7}}},
    {"PISSHOP2", false, {{10, 10, 28, 30, 6}, {36, 12, 48, 55, 9}, {107, 12, 117, 54, 9}}},
    {"PISSHOP3", false, {{3, 18, 40, 60, 6}, {43, 25, 60, 59, 9}}},
    {"PISSHOP4", false, {{18, 24, 31, 61, 9}, {37, 19, 111, 49, 6}}},
    {"PISSHOP5", false, {{16, 17, 36, 48, 6}, {39, 20, 47, 59, 9}, {58, 25, 72, 49, 6}}},
};
constexpr Shop havanaShops[] = {
    {"UNKNOWN2", false, {{19, 42, 32, 65, 9, 6}, {39, 42, 54, 65, 9, 6}, {80, 42, 94, 65, 9, 6}, {100, 42, 114, 65, 9, 6}}},
    {"PDSF4B", false, {{32, 11, 96, 26, 8, 13}}},
    {"CFUERZA5", false, {{43, 12, 90, 25, 10, 8}}},
    {"TEATRO1C", false, {{38, 13, 87, 46, 9, 6}}},
    {"TEATRO2C", false, {{37, 26, 90, 59, 10, 7}}},
    {"TEATRO3", false, {{37, 24, 88, 46, 10, 8}}},
    {"PALCOR3", false, {{23, 19, 65, 56, 10, 5}, {104, 19, 146, 56, 10, 5}}},
    {"CEMBTS65", false, {{55, 32, 72, 54, 8, 4}}},
    {"LCHAPEL1", false, {{44, 9, 60, 27, 8, 6}, {67, 9, 82, 27, 8, 6}}},
    {"BROWN1F2", false, {{74, 11, 106, 29, 9, 8}, {113, 12, 139, 30, 9, 8}}},
    {"CEM10F", false, {{11, 18, 35, 63, 12, 11}, {63, 17, 106, 59, 12, 11}}},
    {"CEMBALC1", false, {{8, 10, 59, 45, 12, 9}, {72, 10, 122, 45, 12, 9}}},
    {"CEMGRYB1", false, {{87, 17, 117, 59, 11, 10}}},
    {"CEMNYDR1", false, {{21, 16, 44, 47, 10, 9}, {56, 15, 72, 39, 9, 6}, {95, 15, 109, 38, 9, 6}}},
    {"CEMR11", false, {{10, 15, 51, 62, 13, 14}, {74, 15, 114, 62, 13, 14}}},
    {"CEMR7", false, {{21, 8, 55, 50, 10, 8}, {73, 8, 105, 50, 10, 8}}},
    {"CEMR8", false, {{36, 15, 71, 48, 8, 7}, {101, 15, 138, 48, 8, 7}}},
    {"OHB1T", false, {{12, 16, 73, 47, 11, 6}, {92, 16, 116, 28, 8, 9}}},
    {"OHHOTEL2", false, {{17, 12, 61, 48, 11, 13}}},
    {"OHLTLBLU", false, {{48, 35, 80, 62, 12, 6}}},
    {"OHNCHAPE", false, {{16, 37, 26, 63, 10, 5}}},
    {"OHYWT1", false, {{21, 23, 43, 52, 9, 7}, {85, 24, 106, 52, 9, 7}}},
    {"OPALET5", false, {{6, 17, 30, 59, 10, 4}, {44, 15, 84, 54, 11, 10}, {93, 17, 118, 58, 10, 5}}},
    {"ORANGE~1", false, {{24, 18, 65, 49, 10, 7}}},
    {"ORANGE~2", false, {{5, 18, 28, 61, 11, 4}, {52, 17, 89, 49, 10, 7}, {96, 18, 118, 49, 10, 3}}},
    {"PRCONC2B", false, {{11, 10, 32, 62, 11, 6}, {46, 7, 83, 47, 11, 6}, {92, 9, 112, 47, 11, 5}}},
    {"PRGDOR3", false, {{18, 13, 51, 51, 10, 8}, {75, 13, 108, 51, 10, 8}}},
    {"PRLG", false, {{18, 12, 42, 43, 10, 10}}},
    {"PRYELW2", false, {{7, 9, 24, 62, 11, 7}, {40, 8, 56, 62, 11, 7}, {68, 11, 115, 58, 12, 9}}},
    {"PRYELW4", false, {{20, 15, 40, 29, 8, 6}, {62, 13, 113, 46, 12, 9}}},
    {"VARCB1F", false, {{11, 16, 70, 62, 13, 13}}},
    {"VBLOTB2F", false, {{29, 19, 51, 50, 10, 7}, {77, 19, 99, 50, 10, 7}}},
    {"VEDOT1B", false, {{12, 19, 45, 40, 9, 9}, {69, 19, 100, 39, 9, 8}}},
    {"VHALFCR1", false, {{17, 12, 48, 40, 10, 7}, {74, 14, 104, 40, 10, 7}}},
    {"VPGREN1", false, {{17, 16, 43, 42, 9, 6}, {83, 16, 119, 42, 9, 9}}},
    {"CEMMFRTN", false, {{49, 45, 77, 64, 12, 7}}},
    {"NEWWWWB5", false, {{11, 22, 32, 46, 10, 9}, {51, 21, 76, 63, 11, 11}, {97, 21, 117, 45, 10, 10}}},
    {"NNNPR1FZ", false, {{19, 28, 43, 50, 9, 6}, {83, 28, 108, 50, 9, 6}}},
    {"OHDKBT1", false, {{13, 11, 55, 63, 13, 13}, {73, 11, 115, 63, 13, 13}}},
    {"OHRUBBLE", false, {{12, 18, 32, 62, 11, 10}, {58, 17, 80, 57, 11, 11}, {93, 18, 113, 63, 11, 10}}},
    {"PRGRNBF", false, {{57, 13, 111, 49, 11, 8}}},
    {"CEMMAI2", false, {{43, 24, 61, 47, 8, 5}, {68, 24, 86, 47, 8, 5}}},
    {"LCHAPEL2", false, {{51, 23, 75, 49, 10, 8}}},
    {"OHTRAN4F", false, {{47, 17, 78, 37, 8, 6}}},
    {"PDSF1B", false, {{24, 15, 46, 44, 9, 6}, {53, 15, 73, 44, 9, 6}, {82, 15, 102, 44, 9, 6}}},
    {"PSFCH5", false, {{48, 23, 81, 58, 10, 8}}},
    {"VTOPS1", false, {{-9, 28, 16, 60, 8, 6}, {20, 28, 44, 60, 8, 7}, {47, 28, 72, 60, 8, 7}, {76, 28, 99, 60, 8, 7}, {103, 28, 128, 60, 8, 6}}},
    {"VVCIRCL", false, {{7, 8, 57, 63, 14, 15}, {71, 9, 119, 63, 14, 15}}},
    {"CATHDRL5", false, {{36, 24, 89, 60, 11, 9}}},
    {"SMALBD1G", false, {{30, 26, 98, 63, 12, 16}}},
    {"CEMBTS55", false, {{60, 22, 69, 48, 8, 5}}},
    {"OHGRNTP", false, {{14, 8, 44, 60, 6}, {80, 8, 111, 60, 6}}},
    {"PRHOS7", false, {{48, 3, 78, 62, 10}}},
    {"GGYLLW2", false, {{16, 18, 36, 48, 6}, {58, 20, 109, 48, 6}}},
    {"GENNEWY", false, {{19, 24, 49, 60, 7}, {77, 24, 106, 60, 7}}},
    {"PRPINKEE", false, {{12, 10, 54, 62, 14, 14}, {75, 10, 115, 62, 14, 14}}},
    {"GGYLLW1", false, {{9, 17, 58, 63, 14, 20}, {66, 17, 116, 63, 14, 20}}},
    {"GGUNK1", false, {{9, 19, 33, 60, 14, 14}, {54, 18, 82, 60, 14, 15}, {89, 19, 116, 60, 14, 15}}},
    {"OHB1B", false, {{12, 13, 36, 62, 14, 10}, {51, 13, 77, 62, 14, 10}, {93, 13, 116, 62, 14, 10}}},
    {"OHHOTEL1", false, {{10, 10, 39, 61, 14, 14}, {49, 10, 79, 61, 14, 14}, {87, 10, 117, 61, 14, 14}}},
    {"PRBLOC4", false, {{10, 17, 39, 62, 14, 13}, {50, 17, 78, 62, 14, 13}, {90, 17, 118, 62, 14, 13}}},
    {"OHORNATE", false, {{8, 11, 56, 62, 14, 16}, {72, 11, 119, 62, 14, 16}}},
    {"CEMMAIN1", false, {{9, 17, 38, 62, 14, 12}, {49, 17, 78, 62, 14, 12}, {89, 17, 116, 62, 14, 12}}},
    {"CEMR2", false, {{9, 17, 54, 61, 14, 14}, {71, 11, 90, 61, 14, 10}, {102, 11, 120, 61, 14, 10}}},
    {"CEMR4", false, {{9, 15, 54, 60, 14, 10}, {73, 15, 117, 60, 14, 10}}},
    {"CEMR6", false, {{11, 9, 52, 57, 14, 12}, {75, 9, 115, 57, 14, 12}}},
    {"VHALFCRC", false, {{13, 10, 53, 61, 14, 16}, {73, 10, 113, 61, 14, 16}}},
    {"OHARTDEC", false, {{13, 13, 50, 60, 14, 13}, {75, 13, 113, 60, 14, 13}}},
    {"GGNPNK2F", false, {{22, 21, 57, 62, 8}, {80, 21, 104, 62, 7}}},
    {"GG1NN", false, {{37, 8, 62, 60, 6}, {68, 8, 91, 60, 6}}},
};
constexpr Shop vegasShops[] = {
    {"SHOPY1", true, {{3, 12, 56, 50, 6}, {62, 14, 89, 60, 9}, {98, 13, 124, 50, 6}}},
    {"SHOP01A", false, {{12, 20, 69, 60, 6}, {78, 20, 111, 60, 8}}},
    {"POOLBAR3", false, {{13, 20, 83, 51, 6}, {92, 20, 111, 62, 9}}},
    {"NUGSHOP2", false, {{15, 24, 43, 61, 9}, {80, 23, 123, 55, 6}}},
    {"PHIL12", false, {{11, 23, 61, 51, 6}, {66, 23, 117, 51, 6}}},
    {"GASSHOPB", false, {{13, 12, 77, 46, 6}, {88, 15, 113, 54, 8}}},
    {"HOTGEN4C", false, {{7, 19, 36, 50, 6}, {47, 19, 77, 50, 6}, {89, 19, 117, 50, 6}}},
};
constexpr Shop rioShops[] = {
    {"PWIN04", false, {{3, 17, 38, 53, 6}, {43, 16, 65, 62, 9}, {70, 16, 124, 52, 6}}},
    {"PWIN06", false, {{4, 8, 41, 54, 7}, {48, 9, 122, 29, 6}}},
    {"NSHOP02", false, {{22, 13, 81, 62, 7}, {91, 11, 115, 60, 6}}},
    {"FLGGEN22", false, {{17, 12, 80, 61, 6}, {93, 12, 117, 62, 9}}},
    {"NSHOP01", false, {{8, 19, 53, 60, 6}, {60, 18, 88, 62, 9}, {93, 18, 115, 60, 6}}},
    {"BFSHOP02", false, {{12, 15, 37, 53, 6}, {46, 14, 79, 60, 8}, {87, 15, 112, 54, 6}}},
    {"CVGEN22", false, {{14, 19, 54, 62, 8}, {73, 19, 118, 62, 8}}},
};
constexpr const char* chicagoUppers[] = {
    "U06",      "U13",      "U05",      "U14",      "U15",      "U17",      "U18",      "U19",      "U20",
    "XU1",      "XU02",     "XU03",     "XU04",     "XU05",     "DTGENU01", "DTGENU04", "DTGENU06", "DTGENU07",
    "DTGENU11", "DTGENU12", "DTGENU14", "DTGENU15", "DTGENU16", "DTGENU17", "DTGENU18", "DTGENU20", "DTGENU21",
    "DTGENU22", "DTGENU23", "DTGENU24", "DTGENU25", "DTGENU26", "DTGENU28", "WRGLY02",  "CABGRN02", "CABGRN05",
    "CABGRN06", "CABGRN07", "WRGWDW01", "WRGWDW02", "WRGWDW05", "WRGWDW11", "WRGWDW12", "WRGWDW16", "WRGWDW17",
    "WRGWDW18", "WRGWDW19", "WRGWDW20", "WRGU10",   "WRGU11",   "PRINT2",   "PRINT4",   "PRINT5",   "GREEKU2",
    "GREEKU3",  "GREEKU4",  "GREEKU5",  "GREEKU6",  "GREEKU9",  "GREEKU11", "GREEKU12", "SDTU01",   "SDTU02",
    "SDTU03",   "SDTU04",   "SDTU05",   "CHINAU02", "CHINAU03", "CHINAU04", "CHINAU08", "CHINAU12", "CHINAU14",
    "CHINAU16", "LINCU01",  "LINCU02",  "LINCU03",  "LINCU04",  "LINCU05",  "LINCU06",  "LINCU07",  "LINCU08",
    "LINCU09",  "WICKU03",  "WICKU07",  "WICKU08",  "WICKU09",  "WICKU10",  "WICKU11",  "WICKU12",  "WICKU13",
    "35EWKR01", "FMNH02",   "TRIB01",   "UKRANU1",  "1STNAT01", "SEARS01",  "UNION1",   "333NW01",  "CBOT3",
    "CABGRN12", "HLDWSH01", "WALL9"};
constexpr const char* havanaUppers[] = {"OHPEACH",  "GGLIMETF", "GGPINKTF", "GENNNS2", "PRGEN12",
                                        "OHGOLD4F", "PRCRMBT1", "GGYLLW1",  "VEDOT1B", "OHBRKN2",
                                        "CEM1F",    "VLAPAMP1", "CEMNEW4F", "VPGREN1", "GENOLDS",
                                        "VBLOTT2F", "OHGRENB",  "CEMR4",    "VARCT1F", "PRTALLNW"};
constexpr const char* vegasUppers[] = {"BLDTOP01", "WINDR5",   "HOTGEN4B", "BUILDTOP", "L-HSE04",
                                       "L-HSE05",  "WINDR3",   "NHOTTOP",  "MANTOP2B", "PARISEXT",
                                       "WINDO2B",  "PURP-APT", "MCMBTP2",  "H5B",      "BEGIOM",
                                       "HOTGEN01", "CHOTBOT2", "WINDO1",   "WINDO3"};
constexpr const char* rioUppers[] = {
    "PWIN03",  "PWIN01",   "CENTWI04", "IPGWIN17", "PWIN02",   "CCGWIN05", "PWIN14",   "CENTWI11", "CENTWI03",
    "PWIN07",  "CENTWI14", "IPGWIN21", "CENTWI12", "LAWIN03",  "PWIN11",   "LAWIN07",  "LAWIN01",  "CENTWI16",
    "LAWIN11", "FLGGEN12", "FLGGEN19", "IPGWIN13", "FLGGEN10", "FLGGEN14", "IPGWIN19", "FLGGEN13"};
// Window centre U, sill V and base of its storey, measured on the 128 x 64
// reference artwork. A second row is available on panels cropped to the lower storey.
struct Sill {
    const char* name;
    int u, v, base, lowerV{};
};
constexpr Sill windowSills[] = {
    {"OHPEACH", 30, 49, 63}, {"GGPINKTF", 29, 52, 63}, {"OHGOLD4F", 32, 54, 63},
    {"PRCRMBT1", 37, 56, 63}, {"VPGREN1", 30, 46, 63}, {"GENOLDS", 38, 20, 32, 56},
    {"VARCT1F", 33, 48, 63}, {"OHGRENB", 32, 49, 63},
    {"BLDTOP01", 16, 24, 33, 57}, {"L-HSE05", 62, 54, 63}, {"PURP-APT", 37, 35, 39, 60},
    {"WINDR5", 36, 25, 32, 56},
    {"CENTWI03", 29, 47, 63}, {"CENTWI04", 33, 58, 63}, {"CENTWI11", 56, 46, 63},
    {"CENTWI12", 63, 50, 63}, {"CENTWI16", 33, 27, 32, 57}, {"FLGGEN13", 64, 46, 63},
    {"FLGGEN14", 62, 52, 63}, {"IPGWIN17", 44, 54, 63}, {"IPGWIN19", 48, 21, 32, 53},
    {"IPGWIN21", 31, 33, 36, 61}, {"LAWIN07", 41, 30, 36, 57}, {"LAWIN11", 33, 27, 32, 54},
    {"PWIN02", 34, 29, 32, 62}, {"PWIN07", 22, 22, 32, 61}, {"PWIN14", 40, 29, 32, 60},
    {"U05", 62, 29, 32, 61}, {"U06", 32, 27, 32, 60}, {"U13", 65, 27, 32, 61},
    {"U15", 64, 25, 32, 59}, {"U18", 35, 29, 32, 60}, {"U19", 41, 24, 32, 54},
    {"U20", 63, 27, 32, 61}, {"DTGENU01", 32, 56, 63}, {"DTGENU07", 34, 25, 32, 55},
    {"DTGENU11", 35, 56, 63}, {"DTGENU12", 34, 20, 32, 60}, {"DTGENU17", 32, 19, 32, 59},
    {"DTGENU18", 45, 26, 32, 60}, {"DTGENU25", 37, 24, 32, 56},
    {"WRGLY02", 38, 24, 32, 56}, {"WRGU11", 64, 31, 36, 58}, {"WRGWDW01", 35, 24, 32, 56},
    {"WRGWDW19", 30, 27, 32, 58}, {"CHINAU03", 45, 31, 35, 60}, {"CHINAU14", 41, 23, 32},
    {"CHINAU16", 22, 24, 32, 54}, {"CABGRN02", 28, 29, 32, 57}, {"GREEKU5", 25, 27, 32, 57},
    {"GREEKU6", 56, 30, 35, 57}, {"GREEKU9", 40, 33, 37, 60}, {"GREEKU11", 34, 57, 63},
    {"LINCU01", 32, 26, 32, 56}, {"LINCU06", 51, 52, 63}, {"LINCU07", 38, 11, 16, 59},
    {"PRINT2", 23, 30, 34, 59}, {"SDTU04", 30, 26, 32, 59}, {"SDTU05", 64, 23, 32, 56},
    {"TRIB01", 55, 25, 32, 55}, {"WALL9", 51, 24, 63}, {"WICKU03", 64, 23, 32, 56},
    {"WICKU10", 62, 24, 32, 55}, {"WICKU11", 30, 30, 32, 60}, {"WICKU12", 53, 19, 32}
};
struct Surface {
    Material tex{};
    const Shop* shop{};
    bool upper{};
    const Sill* sill{};
};
std::array<Surface, 128 * TEXTURE_PALETTES_PER_PAGE> surfaces;
Material stone, awning, grating, railing;

bool same(const CityVertex& a, const CityVertex& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.u == b.u && a.v == b.v && a.page == b.page &&
           a.palette == b.palette && a.shade == b.shade;
}
bool readQuad(const std::vector<CityVertex>& v, int i, int end, Quad& q) {
    if (i + 6 > end || !same(v[i + 1], v[i + 3]) || !same(v[i + 2], v[i + 5]))
        return false;
    q = {v[i], v[i + 1], v[i + 4], v[i + 2]};
    return true;
}
struct Panel {
    Quad uv; // TL, TR, BL, BR in texture space (including mirrored / rotated mapping).
    WallFrame frame;
    int width, top, bottom;
    bool reversed;
    bool read(const Quad& q) {
        int upper = 0;
        for (int i = 1; i < 4; ++i)
            if (q[i].y < q[upper].y)
                upper = i;
        // Pick the top edge in native face winding; its right-hand normal points into the shell.
        if (q[(upper + 1) % 4].y != q[upper].y)
            upper = (upper + 3) % 4;
        const auto &a = q[upper], &b = q[(upper + 1) % 4], &c = q[(upper + 2) % 4], &d = q[(upper + 3) % 4];
        if (a.y != b.y || c.y != d.y || a.x != d.x || a.z != d.z || b.x != c.x || b.z != c.z || c.y - a.y < 180)
            return false;
        const float dx = b.x - a.x, dz = b.z - a.z, len = std::hypot(dx, dz);
        if (len < 280 || len > 8192)
            return false;
        width = int(std::lround(len));
        top = a.y;
        bottom = c.y;
        frame = {{(a.x + b.x) / 2, 0, (a.z + b.z) / 2}, dx / len, dz / len};
        uv = q;
        std::sort(uv.begin(), uv.end(),
                  [](const auto& p, const auto& r) { return p.v != r.v ? p.v < r.v : p.u < r.u; });
        if (uv[0].v != uv[1].v || uv[2].v != uv[3].v || uv[0].u != uv[2].u || uv[1].u != uv[3].u ||
            uv[0].u >= uv[1].u || uv[0].v >= uv[2].v)
            return false;
        reversed = (q[1].u - q[0].u) * (q[3].v - q[0].v) < (q[1].v - q[0].v) * (q[3].u - q[0].u);
        return true;
    }
    CityVertex at(int u, int v, int depth) const {
        auto p = uv[0];
        const float x = float(u - p.u) / (uv[1].u - p.u), y = float(v - p.v) / (uv[2].v - p.v);
        p.x += std::lround(x * (uv[1].x - p.x) + y * (uv[2].x - p.x) - depth * frame.tz);
        p.y += std::lround(x * (uv[1].y - p.y) + y * (uv[2].y - p.y));
        p.z += std::lround(x * (uv[1].z - p.z) + y * (uv[2].z - p.z) + depth * frame.tx);
        p.u = u;
        p.v = v;
        return p;
    }
    bool balconySite(const Surface& s, FacadeAttachments& attachments) const {
        if (!s.sill || width < 550 || bottom - top < 450 || uv[2].y <= uv[0].y)
            return false;
        const auto& m = s.tex;
        const auto& sill = *s.sill;
        const int u = m.u0 + std::lround((m.u1 - m.u0) * (sill.u / 127.f));
        if (u < uv[0].u || u > uv[1].u) return false;
        auto texV = [&](int y) { return m.v0 + int(std::lround((m.v1 - m.v0) * (y / 63.f))); };
        for (int row : {sill.v, sill.lowerV}) {
            if (!row) continue;
            const int v = texV(row);
            if (v < uv[0].v || v > uv[2].v) continue;
            const auto sillPoint = at(u, v, 0);
            const float x = (sillPoint.x - frame.center.x) * frame.tx + (sillPoint.z - frame.center.z) * frame.tz;
            if (std::abs(x) + 179 > width * .5f) continue;
            // A cropped quad can end before the base of this storey. Extrapolate
            // the vertical UV scale so the street-level test still uses its full height.
            const int baseV = texV(row == sill.v ? sill.base : 63);
            const int baseY = sillPoint.y + std::lround(float(baseV - v) * (uv[2].y - uv[0].y) / (uv[2].v - uv[0].v));
            attachments.balconies.push_back({sillPoint.x, sillPoint.y, sillPoint.z, baseY});
            attachments.tangentX = frame.tx;
            attachments.tangentZ = frame.tz;
            return true;
        }
        return false;
    }
    void patch(Builder& b, int l, int t, int r, int bot, int depth = 0) const {
        if (l >= r || t >= bot)
            return;
        Quad q{at(l, t, depth), at(r, t, depth), at(r, bot, depth), at(l, bot, depth)};
        if (reversed)
            std::swap(q[1], q[3]);
        b.emit(q);
    }
    void jamb(Builder& b, int u, int v, int s, int t, int depth) const {
        Quad q{at(u, v, 0), at(s, t, 0), at(s, t, depth), at(u, v, depth)};
        // Wrap two texels of the actual frame onto the reveal. A pale generic
        // stone strip can look like a second, displaced door in an oblique view.
        const int du = 2 * ((t > v) - (t < v)), dv = 2 * ((u > s) - (u < s));
        for (int k : {2, 3}) {
            q[k].u = std::clamp(int(q[k].u) + du, int(uv[0].u), int(uv[1].u));
            q[k].v = std::clamp(int(q[k].v) + dv, int(uv[0].v), int(uv[2].v));
        }
        if (reversed)
            std::swap(q[1], q[3]);
        SVECTOR points[4]{};
        for (int k = 0; k < 4; ++k)
            points[k] = {q[k].x, q[k].y, q[k].z};
        const auto shade = uint8_t(normalIndex(points, 0x03020100) & 31);
        for (auto& vertex : q)
            vertex.shade = shade;
        b.emit(q);
    }
    bool carve(Builder& b, const Surface& s) const {
        const auto& m = s.tex;
        const int u0 = uv[0].u, u1 = uv[1].u, v0 = uv[0].v, v1 = uv[2].v;
        auto u = [&](int px) { return m.u0 + int(std::lround((m.u1 - m.u0) * (px / 127.f))); };
        auto v = [&](int py) { return m.v0 + int(std::lround((m.v1 - m.v0) * (py / 63.f))); };
        int last = u0;
        for (const auto& o : s.shop->openings) {
            if (!o.depthCm)
                break;
            const int depth = (o.depthCm * CityUnitsPerMetre(GameLevel) + 50) / 100;
            const int left = u(o.left), right = u(o.right), topEdge = v(o.top), sill = v(o.bottom);
            const int l = std::max(u0, left), r = std::min(u1, right), t = std::max(v0, topEdge),
                      bot = std::min(v1, sill);
            if (l >= r || t >= bot)
                continue;
            patch(b, last, v0, l, v1);
            if (o.archRise) {
                // Cut the intrados in UV space so mirrored and cropped panels share the same arch.
                const int rise = v(o.top + o.archRise) - topEdge;
                auto crown = [&](int x) {
                    const float f = 2.f * (x-left) / (right-left) - 1.f;
                    return topEdge + int(std::lround(rise * (1.f - std::sqrt(std::max(0.f, 1.f-f*f)))));
                };
                auto strip = [&](int a, int bU, int topA, int topB, int bottomA, int bottomB, int depth) {
                    if (topA == bottomA && topB == bottomB) return;
                    Quad q{at(a,topA,depth), at(bU,topB,depth), at(bU,bottomB,depth), at(a,bottomA,depth)};
                    if (reversed) std::swap(q[1],q[3]);
                    b.emit(q);
                };
                // Keep a vertex at the crown. Narrow windows need fewer strips than a full arcade.
                const int strips = 2 * std::clamp((right - left + 11) / 12, 2, 5);
                int a = l;
                for (int part = 1; part <= strips; ++part) {
                    const int uNext = std::clamp(left + (right - left) * part / strips, l, r);
                    if (uNext <= a) continue;
                    const int archA = crown(a), archB = crown(uNext);
                    const int yA = std::clamp(archA, t, bot), yB = std::clamp(archB, t, bot);
                    strip(a, uNext, v0, v0, yA, yB, 0);
                    strip(a, uNext, yA, yB, bot, bot, depth);
                    if (std::max(archA, archB) >= t && std::min(archA, archB) <= bot) {
                        auto clipU = [&](int x, int y, int clipped) {
                            return y == clipped ? x : x + int(std::lround(float(clipped-y) * (uNext-a) / (archB-archA)));
                        };
                        const int start = clipU(a, archA, yA), end = clipU(uNext, archB, yB);
                        if (start < end) jamb(b, start, yA, end, yB, depth);
                    }
                    a = uNext;
                }
            } else {
                patch(b, l, v0, r, t);
                patch(b, l, t, r, bot, depth);
            }
            patch(b, l, bot, r, v1);
            if (l == left)
                jamb(b, l, bot, l, std::clamp(v(o.top + o.archRise),t,bot), depth);
            if (r == right)
                jamb(b, r, std::clamp(v(o.top + o.archRise),t,bot), r, bot, depth);
            if (!o.archRise && t == topEdge)
                jamb(b, l, t, r, t, depth);
            if (bot == sill)
                jamb(b, r, bot, l, bot, depth);
            last = r;
        }
        if (last == u0)
            return false;
        patch(b, last, v0, u1, v1);
        return true;
    }
};

struct Column {
    WallFrame frame;
    int width, top, bottom;
    bool aligned(const WallFrame& f, int w) const {
        return frame.center.x == f.center.x && frame.center.z == f.center.z && width == w &&
               frame.tx * f.tx + frame.tz * f.tz > .999f;
    }
    bool matches(const Panel& p) const {
        return aligned(p.frame, p.width) && p.top >= top - 2 && p.bottom <= bottom + 2;
    }
};
enum class Form { stepped, stairs, bay, balcony, setback, cornice };
} // namespace

bool QuestFacadeDetailsEnabled() { return EnhancementEnabled(Enhancement::facades); }
bool QuestSetFacadeDetails(bool enabled) { return SetEnhancementEnabled(Enhancement::facades, enabled); }

template <size_t N, size_t M> static void registerFacades(const Shop (&shops)[N], const char* const (&uppers)[M]) {
    for (const auto& s : shops) {
        const auto m = texture(s.name);
        if (m.page >= 0)
            surfaces[m.page * TEXTURE_PALETTES_PER_PAGE + m.slot] = {m, &s, false};
    }
    for (const auto name : uppers) {
        const auto m = texture(name);
        if (m.page >= 0) {
            auto& surface = surfaces[m.page * TEXTURE_PALETTES_PER_PAGE + m.slot];
            surface.tex = m;
            surface.upper = true;
        }
    }
}
void QuestInitFacadeMaterials(const std::array<const char*, 128>& areaPages) {
    surfaces = {};
    switch (GameLevel) {
    case 0:
        registerFacades(chicagoShops, chicagoUppers);
        break;
    case 1:
        registerFacades(havanaShops, havanaUppers);
        break;
    case 2:
        registerFacades(vegasShops, vegasUppers);
        break;
    case 3:
        registerFacades(rioShops, rioUppers);
        break;
    default: {
        if (!IsDriver1City(GameLevel)) return;
        const auto& local = importedMaterials(GameLevel);
        // Some PS1 directories retain texture names for pages that shipped empty.
        // Resolve trim from a permanent or spooled page with actual texels.
        auto cityTexture = [&](const char* wanted) -> Material {
            for (int page = 0; page < tpage_amount; ++page) {
                if (!areaPages[page] && !tpageloaded[page] && !(nperms && tpageslots[0] == page)) continue;
                for (int slot = 0; slot < std::min(tpage_texamts[page], TEXTURE_PALETTES_PER_PAGE); ++slot) {
                    const auto& t = tpage_ids[page][slot];
                    if (!std::strcmp(texturename_buffer + t.nameoffset, wanted))
                        return {page, slot, t.x, t.y, t.x + (t.width ? t.width : 256) - 1,
                                t.y + (t.height ? t.height : 256) - 1};
                }
            }
            return {-1};
        };
        stone = cityTexture(local.stone);
        awning = cityTexture(local.awning);
        grating = railing = cityTexture(local.rail);
        // D1 districts reuse texture names on several pages. Register each occurrence.
        static constexpr Shop shop{"", true, {{15, 18, 50, 57, 6}, {73, 17, 110, 61, 7}}};
        for (int page = 0; page < tpage_amount; ++page)
            for (int slot = 0; slot < std::min(tpage_texamts[page], TEXTURE_PALETTES_PER_PAGE); ++slot) {
                const auto& t = tpage_ids[page][slot];
                const char* name = texturename_buffer + t.nameoffset;
                const Shop* storefront = nullptr;
                if (GameLevel == CITY_MIAMI) {
                    for (const auto& front : miamiShops)
                        if (!std::strcmp(front.name, name)) { storefront = &front; break; }
                } else if (matchesDriver1Material(name, local.shop)) {
                    storefront = &shop;
                }
                if (!storefront && !matchesDriver1Material(name, local.upper)) continue;
                Material m{page, slot, t.x, t.y, t.x + (t.width ? t.width : 256) - 1,
                           t.y + (t.height ? t.height : 256) - 1};
                surfaces[page * TEXTURE_PALETTES_PER_PAGE + slot] = {m, storefront, !storefront};
            }
        return;
    }
    }
    for (const auto& sill : windowSills) {
        const auto m = texture(sill.name);
        if (m.page >= 0) surfaces[m.page * TEXTURE_PALETTES_PER_PAGE + m.slot].sill = &sill;
    }
    if (GameLevel > 0 && GameLevel < CITY_MIAMI) {
        struct Trim {
            const char *stone, *awning, *grating, *railing;
        };
        static constexpr Trim local[] = {{"VVBWALL2", "GENBWN2F", "UNDGRATZ", "CASTRAIL"},
                                         {"TILEWALL", "L-ROOF01", "CHICK01", "FENCE2"},
                                         {"NWALL4", "STGEN37", "CRANE", "CRANE"}};
        const auto& trim = local[GameLevel - 1];
        stone = texture(trim.stone);
        awning = texture(trim.awning);
        grating = texture(trim.grating);
        railing = texture(trim.railing);
        if (awning.page < 0)
            awning = stone;
        if (grating.page < 0)
            grating = stone;
        if (railing.page < 0)
            railing = grating;
        return;
    }
    stone = texture("CBOT1");
    awning = texture("AWN1");
    grating = texture("FESCAP1");
    railing = texture("FESCAP2");
    if (stone.u1 - stone.u0 < 22 || stone.v1 - stone.v0 < 29) {
        stone.page = -1;
        return;
    }
    stone.u1 = stone.u0 + 22;
    stone.v1 = stone.v0 + 29;
    stone.u0 += 5;
    stone.v0 += 9;
}

void QuestBuildFacade(int model, const CityMesh& source, bool alternate, CityMesh& detail,
                      std::vector<CityVertex>& out, FacadeAttachments& attachments) {
    if (!source.count || stone.page < 0 || awning.page < 0 || grating.page < 0 || railing.page < 0)
        return;
    const int end = source.first + source.count;
    const int meshTop =
        std::min_element(out.begin() + source.first, out.begin() + end, [](const auto& a, const auto& b) {
            return a.y < b.y;
        })->y;
    Builder b{out, stone, awning, grating, railing};
    std::vector<Column> rows, columns;
    bool hasShop = false;
    for (int i = source.first; i < end;) {
        Quad q;
        Panel p;
        if (!readQuad(out, i, end, q)) {
            i += 3;
            continue;
        }
        i += 6;
        const auto& s = surfaces[q[0].page * TEXTURE_PALETTES_PER_PAGE + q[0].palette];
        if ((!s.upper && !s.shop) || !p.read(q))
            continue;
        if (s.shop) hasShop = true;
        if (s.upper) rows.push_back({p.frame, p.width, p.top, p.bottom});
    }
    // Models can contain separate wings with a gap between their storeys.
    // Never connect a stair flight or projecting bay across a missing section.
    std::sort(rows.begin(), rows.end(), [](const Column& a, const Column& b) { return a.top < b.top; });
    for (const auto& row : rows) {
        auto it = std::find_if(columns.begin(), columns.end(), [&](const Column& c) {
            return c.aligned(row.frame, row.width) && row.top <= c.bottom + 2;
        });
        if (it == columns.end())
            columns.push_back(row);
        else
            it->bottom = std::max(it->bottom, row.bottom);
    }
    if (columns.empty() && !hasShop)
        return;
    // Prefer a continuous street-facing run. At the prototype's original models,
    // retain the frontages facing local -Z and the warehouse's central window bay.
    const bool prototype = GameLevel == 0 && (model == 231 || model == 227 || model == 214 || model == 257);
    const Column* main = nullptr;
    int best = -1;
    for (const auto& c : columns) {
        if (prototype &&
            (c.frame.tx < .999f || c.frame.center.z != ((model == 231 || model == 227) ? -1024 : 0)))
            continue;
        int score = c.bottom - c.top + std::min(1400, c.width);
        if (prototype && model == 214 && std::abs(c.frame.center.x) < 100)
            score += 10000;
        if (score > best) {
            main = &c;
            best = score;
        }
    }
    constexpr Form forms[] = {Form::cornice, Form::balcony, Form::setback,
                              Form::stairs,  Form::bay,     Form::stepped};
    Form form = forms[(model * 37) % 6];
    if (prototype && model == 231)
        form = alternate ? Form::stairs : Form::stepped;
    if (prototype && model == 227)
        form = Form::setback;
    if (prototype && model == 214)
        form = Form::bay;
    if (prototype && model == 257)
        form = Form::balcony;
    // Office towers get setbacks and cornices. Stair flights need at least four landings.
    if (main && (main->bottom - main->top > 5200 || main->width < 950 || main->bottom - main->top < 2000) &&
        (form == Form::stairs || (main->bottom - main->top > 5200 && form == Form::balcony)))
        form = Form::cornice;
    const bool bay = main && form == Form::bay && main->bottom - main->top >= 950;
    int left = main ? -main->width / 2 : 0, right = main ? main->width / 2 : 0;
    bool roof = false;
    if (main && main->top <= meshTop + 32) {
        // An independent upper-floor section can be stacked. Require a matching roof
        // edge or a complete building with a ground floor before capping its skyline.
        roof = prototype || hasShop;
        for (int i = source.first; !roof && i < end; i += 3) {
            const auto& a = out[i];
            const auto& c = out[i + 1];
            const auto& d = out[i + 2];
            if (std::abs(a.y - main->top) > 24 || a.y != c.y || a.y != d.y)
                continue;
            int edge = 0;
            for (const auto& p : {a, c, d}) {
                const int x = p.x - main->frame.center.x, z = p.z - main->frame.center.z;
                if (std::abs(-x * main->frame.tz + z * main->frame.tx) < 24 &&
                    std::abs(x * main->frame.tx + z * main->frame.tz) <= right + 24)
                    ++edge;
            }
            roof = edge >= 2;
        }
        // Extend trim across adjoining columns, never across a courtyard gap.
        for (size_t pass = 0; roof && pass < columns.size(); ++pass) {
            const int wasLeft = left, wasRight = right;
            for (const auto& c : columns) {
                const int x = c.frame.center.x - main->frame.center.x,
                          z = c.frame.center.z - main->frame.center.z;
                if (std::abs(c.top - main->top) > 24 ||
                    c.frame.tx * main->frame.tx + c.frame.tz * main->frame.tz < .999f ||
                    std::abs(-x * main->frame.tz + z * main->frame.tx) > 16)
                    continue;
                const int mid = int(std::lround(x * main->frame.tx + z * main->frame.tz));
                if (mid - c.width / 2 <= right + 16 && mid + c.width / 2 >= left - 16) {
                    left = std::min(left, mid - c.width / 2);
                    right = std::max(right, mid + c.width / 2);
                }
            }
            if (left == wasLeft && right == wasRight)
                break;
        }
    }
    detail.first = int(out.size());
    bool changed = false;
    for (int i = source.first; i < end;) {
        Quad q;
        Panel p;
        if (!readQuad(out, i, end, q)) {
            const std::array<CityVertex, 3> triangle{out[i], out[i + 1], out[i + 2]};
            out.insert(out.end(), triangle.begin(), triangle.end());
            i += 3;
            continue;
        }
        i += 6;
        const auto& s = surfaces[q[0].page * TEXTURE_PALETTES_PER_PAGE + q[0].palette];
        b.frame = {};
        if ((s.shop || s.upper) && p.read(q)) {
            if (s.shop && p.carve(b, s)) {
                changed = true;
                if (s.shop->canopy && !(model == 231 && alternate) && p.width >= 640) {
                    const int half = std::min(p.width / 2 - 44, 580);
                    // A storefront texture can repeat on upper floors or on a stacked module.
                    // Select the panel against the pavement once the building is placed.
                    const int yaw = (ratan2(-int(p.frame.tz * ONE), int(p.frame.tx * ONE)) + 32) >> 6;
                    attachments.awnings.push_back({p.frame.center.x, p.frame.center.z, p.top, p.bottom, yaw, half, alternate});
                }
                continue;
            }
            if (s.upper && main && main->matches(p)) {
                if (bay) {
                    for (auto& v : q) {
                        v.x += int(std::lround(140 * p.frame.tz));
                        v.z -= int(std::lround(140 * p.frame.tx));
                    }
                    changed = true;
                    // Close the side returns per window panel, including split or cropped storeys.
                    b.frame = p.frame;
                    const int h = p.width / 2;
                    for (int x : {-h, h})
                        b.face({x, p.top, 0}, {x, p.top, -140}, {x, p.bottom, -140}, {x, p.bottom, 0}, stone,
                               true);
                    if (p.bottom == main->bottom)
                        b.box(-h, h, p.bottom - 18, p.bottom, -142, 0, stone);
                    if (p.top == main->top)
                        b.box(-h, h, p.top, p.top + 18, -142, 0, stone);
                } else if (form == Form::balcony && p.balconySite(s, attachments)) {
                    changed = true;
                }
            }
        }
        b.emit(q);
    }
    if (main) {
        b.frame = main->frame;
        if (form == Form::stairs) {
            b.frame.center.y = main->bottom + 512;
            b.attachment = true;
            b.stairs(0);
            b.attachment = false;
            b.frame.center.y = 0;
            changed = true;
        }
        if (roof) {
            const int y = main->top, mid = (left + right) / 2, half = (right - left) / 2;
            const int width = std::min(half - 36, 450);
            b.box(left, right, y - 72, y + 18, bay ? -153 : -45, 90, stone);
            if (form == Form::stepped) {
                b.box(mid - half * 2 / 3, mid + half * 2 / 3, y - 174, y - 72, -32, 88, stone);
                b.box(mid - half / 3, mid + half / 3, y - 260, y - 174, -22, 88, stone);
            } else if ((form == Form::setback || bay) && width >= 180) {
                b.box(mid - width - 70, mid + width + 70, y - 52, y + 16, 60, 850, stone);
                b.box(mid - width, mid + width, y - 360, y - 52, 290, 785, stone);
                b.box(mid - width - 16, mid + width + 16, y - 385, y - 360, 274, 801, stone);
            }
            changed = true;
        }
    }
    if (changed) {
        detail.shadowCount = int(out.size()) - detail.first;
        out.insert(out.end(), b.attachments.begin(), b.attachments.end());
        detail.count = int(out.size()) - detail.first;
    } else
        out.resize(detail.first);
    if (!attachments.balconies.empty()) {
        // One shared slab and railing for all the eligible windows on this frontage.
        b.frame = {{}, attachments.tangentX, attachments.tangentZ};
        b.attachment = true;
        b.attachments.clear();
        b.balcony(0, 0, 0);
        attachments.balconyMesh.first = int(out.size());
        attachments.balconyMesh.count = int(b.attachments.size());
        attachments.balconyMesh.shadowCount = 0;
        out.insert(out.end(), b.attachments.begin(), b.attachments.end());
    }
}

CityMesh QuestBuildAwning(int halfWidth, std::vector<CityVertex>& vertices) {
    CityMesh mesh;
    mesh.first = int(vertices.size());
    mesh.shadowCount = 0;
    Builder b{vertices, stone, awning, grating, railing};
    b.attachment = true;
    b.canopy(-halfWidth, halfWidth, 0);
    vertices.insert(vertices.end(), b.attachments.begin(), b.attachments.end());
    mesh.count = int(vertices.size()) - mesh.first;
    return mesh;
}
