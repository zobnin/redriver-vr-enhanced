#pragma once

// One bit per light, four neighbouring tile masks per shader uniform.
constexpr int questWorldLights = 12, questVehicleSignals = 12;
constexpr int questMaxLights = questWorldLights + questVehicleSignals;
constexpr int questLightColumns = 12, questLightRows = 8;
constexpr int questTileCount = questLightColumns * questLightRows, questDepthSlices = 4;
constexpr float questSliceDepths[questDepthSlices-1] = {6.f, 16.f, 36.f};
constexpr int questTileUniforms = questDepthSlices * questTileCount / 4;
static_assert(questTileCount % 4 == 0 && questMaxLights < 31);
struct QuestLightView {
    float left, right, down, up; // tangents of this eye's OpenXR angles
    int width, height;
};
struct QuestLightPacket {
    float position[4];  // eye metres, inverse radius squared
    float colour[4];    // RGB intensity, outer cone cosine (-1 for a point)
    float direction[4]; // emission axis, reciprocal cone transition width
    float up[4];        // cutoff plane normal; positive w for a dipped beam, negative w for a wall at -w metres
};
struct QuestEyeLights {
    QuestLightPacket lights[questMaxLights];
    int tiles[questTileUniforms][4];
    float bounds[4];    // PGXP half-display dimensions, furthest lit depth, sun shadow strength
    float tileScale[2]; // framebuffer pixels to tile coordinates
    float worldY[4]; // eye-to-world Y in metres; X and Z are shared with water
    float water[6][4]; // eye-to-world X/Z, deep colour and phase, sky and sun strength, sun X/Z and SEA page/CLUT, ocean coverage and eye height above sea
    float sunShadow[4][4]; // eye metres to near UV/depth; far UV offset, scale and inverse map size
    float sunCover[4]; // sun slope in UV, depth scale, and UV scale of the wall offset
    float air[15][4]; // 0..12 shared with scenery, 13..14 diffuse sun/shade on car paint.
    int count;

    // Driver 1's cyan and yellow paints have two equally strong channels.
    // A full warm sun or cool shade grade makes green dominate both. Keep
    // the luminance and leave the full city colour in the sky and glints.
    void setPaintTints(bool soften) {
        for (int light = 0; light < 2; ++light) {
            const float* tint = air[8 + light];
            const float luma = .299f*tint[0] + .587f*tint[1] + .114f*tint[2];
            for (int i = 0; i < 3; ++i)
                air[13 + light][i] = soften ? .75f*luma + .25f*tint[i] : tint[i];
        }
    }
};
// Shared material variants for city geometry and the three PSX texture formats.
enum class QuestMaterialLight { mixed, noStreetLamps, noSunShadows, noLocalLights, unlitEffects, sky, count };
QuestMaterialLight QuestMaterialLightMode(const QuestEyeLights& eye);
constexpr const char* questMaterialDefines[] = {
    "", "\n#define QUEST_NO_STREET_LAMPS\n", "\n#define QUEST_NO_SUN_SHADOWS\n", "\n#define QUEST_NO_LOCAL_LIGHTS\n", "\n#define QUEST_EFFECT_SPRITES\n", "\n#define QUEST_SKY_PASS\n"
};
static_assert(sizeof(questMaterialDefines)/sizeof(*questMaterialDefines) == int(QuestMaterialLight::count));

struct QuestLampUniforms {
    int grid, worldY, wet, sunCover;
};
QuestLampUniforms QuestLocateLampUniforms(unsigned program);
void QuestSetLampUniforms(const QuestLampUniforms& uniforms, const QuestEyeLights& eye);
QuestLightView GetPresentationLightView();
void QuestSetSkyPass(bool active, bool background);
void QuestSetEffectPass(bool active);
void QuestUploadLights(const QuestEyeLights& eye);

void QuestSkyClearColor(float rgb[3]);
