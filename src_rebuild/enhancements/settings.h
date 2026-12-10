#pragma once

struct ini_t;

enum class Enhancement {
    grade, haze, shadows, lights, facades, trees, streetScenery, events,
    traffic, ambience, water, reflections, impactDents, smartTraffic, busyStreets, debugMenu, fps, count
};

enum class DriveCamera : char { chase = 0, bumper = 2, seat = 3 };
DriveCamera PreferredCamera(bool onFoot);
bool SavePreferredCamera(bool onFoot, DriveCamera view);

struct EnhancementSettings {
    int treeVariation = 100;
    int streetDensity = 100;
    int eventFrequency = 100;
    int ambienceVolume = 100;
};

const EnhancementSettings& GetEnhancementSettings();
void LoadEnhancementSettings(ini_t* config, const char* directory);
const char* EnhancementLabel(Enhancement option);
bool EnhancementEnabled(Enhancement option);
bool SetEnhancementEnabled(Enhancement option, bool enabled);
