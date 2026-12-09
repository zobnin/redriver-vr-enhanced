#pragma once
#include <string>
#include "performance_mode.h"

inline bool QuestBenchmarkOmitsGrade(QuestBenchmarkEffect effect) {
    return effect == QuestBenchmarkEffect::NoGrade || effect == QuestBenchmarkEffect::NoGradeHaze;
}

inline bool QuestBenchmarkOmitsHaze(QuestBenchmarkEffect effect) {
    return effect == QuestBenchmarkEffect::NoHaze || effect == QuestBenchmarkEffect::NoGradeHaze;
}

// Insert after the shared lighting functions, before their call sites in water
// and scene materials. The full shader keeps its original functions and calls.
inline std::string QuestBenchmarkFragmentOverrides(QuestBenchmarkEffect effect) {
    std::string source;
    if (QuestBenchmarkOmitsGrade(effect))
        source += "\n#define outdoorLight(base, shadow) ((base) * (shadow))\n";
    if (QuestBenchmarkOmitsHaze(effect))
        source += "\n#define QUEST_BENCHMARK_NO_HAZE\n"
                  "#define throughAir(colour, ray) (colour)\n"
                  "#define airOpacity(distance, rise) 0.0\n";
    if (effect == QuestBenchmarkEffect::NoLocalLights)
        source += "\n#define localLighting(albedo) vec3(0.0)\n";
    if (effect == QuestBenchmarkEffect::NoSunShadows)
        source += "\n#define sunVisibility(movingCasters, receiver) 1.0\n";
    return source;
}

// Insert after the shared water functions. Both tests keep the submitted water
// geometry. The ocean-only test still shades its tiles and reflected panorama.
inline const char* QuestBenchmarkWaterOverrides(QuestBenchmarkEffect effect) {
    if (effect == QuestBenchmarkEffect::NoWaterDetail)
        return "\n#define shadeWater(texel) vec4(u_water[2].rgb*u_air[9].rgb, .65)\n"
               "#define shadeReflectedHorizon(skyline) (skyline)\n"
               "#define oceanBackdrop(backdrop) (backdrop)\n";
    if (effect == QuestBenchmarkEffect::NoOceanWaves)
        return "\n#define oceanBackdrop(backdrop) (backdrop)\n";
    return "";
}
