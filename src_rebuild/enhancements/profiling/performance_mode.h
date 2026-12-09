#pragma once

enum class QuestBenchmarkEffect {
    Full, NoGrade, NoHaze, NoGradeHaze, NoLocalLights, NoSunShadows, NoWaterDetail, NoOceanWaves, BlendedWater, LowFoveation, NoDiscCache
};

bool QuestBenchmarkActive();
QuestBenchmarkEffect QuestBenchmarkSelectedEffect();
