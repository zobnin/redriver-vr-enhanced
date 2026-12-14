#pragma once

#include <psx/libgte.h>
#include <psx/libgpu.h>

// PsyCross custom primitive. Keep eye-space positions through the ordering
// table, since distinct far-away corners can have identical PSX screen XY.
struct QuestEyePoint {
    float x, y, z;
};

struct QuestWorldQuad {
    P_TAG tag;
    QuestEyePoint points[4];
    unsigned char uv[4][2];
    unsigned short tpage, clut;
};

// Extended PsyCross tags reserve 16 bits for length, but getlen/setlen use the
// low byte and setlen clears the high byte on packet reuse. Keep the PGXP index intact.
inline void QuestSetCarShadowOwner(P_TAG* tag, int owner) {
    tag->len = getlen(tag) | (owner << 8);
}

constexpr unsigned char questWorldQuadCode = 0xb3;
constexpr unsigned char questCarPaintCode = 0xb4;
constexpr unsigned char questBlendedQuadCode = 0xb5;
constexpr unsigned char questOpenWaterCode = 0xb6;
constexpr unsigned char questWaterBackdropCode = 0xb7;
constexpr unsigned char questActorFadeCode = 0xb8;
constexpr unsigned char questLampQuadCode = 0xb9;
constexpr unsigned char questTreeCrownCode = 0xba;
constexpr unsigned char questEffectQuadCode = 0xbb;
constexpr unsigned char questBuildingQuadCode = 0xbc; // Same low bits and layout as an opaque POLY_FT4.
constexpr unsigned char questGlassQuadCode = 0xbd;
constexpr unsigned short questLensMarker = 0x8000; // Low byte holds the visible fraction of the lamp.
constexpr unsigned short questPaintMarker = 0x8100; // Distant body with a flat normal and no gloss.
constexpr unsigned short questUnlitMarker = 0xfffc; // Opaque world geometry unaffected by scene lighting.
constexpr unsigned short questSunMarker = 0xfffd;
constexpr unsigned short questSkyMarker = 0xfffe;
constexpr unsigned short questFlatPage = 0xffff;
constexpr int questWorldQuadLength = sizeof(QuestWorldQuad) / 4 - P_LEN;
static_assert(sizeof(QuestWorldQuad) == 76 && questWorldQuadLength <= 32);

// A car body triangle (code questCarPaintCode). The high byte of pad2 holds the
// strength of the paint's gloss and sky reflection, 0..127. The corners carry
// eye-space unit normals (x right, y down, z forward) times 127, so the body is
// lit per pixel across its smoothed corners rather than by each flat triangle.
struct QuestCarPaintTri {
    POLY_GT3 poly;
    signed char normal[3][4];
};
constexpr int questCarPaintLength = sizeof(QuestCarPaintTri) / 4 - P_LEN;
static_assert(sizeof(QuestCarPaintTri) == sizeof(POLY_GT3) + 12 && questCarPaintLength <= 32);
