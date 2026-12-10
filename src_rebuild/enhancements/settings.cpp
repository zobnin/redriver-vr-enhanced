#include "settings.h"
#include "utils/ini.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <climits>
#include <cstdlib>
#include <filesystem>

namespace {
EnhancementSettings settings;
struct Option { const char* key; const char* label; };
constexpr Option options[] = {
    {"grade", "Colour grading"}, {"haze", "Distance haze"}, {"shadows", "Sun shadows"},
    {"lights", "Local lighting"}, {"facades", "Facade details"}, {"trees", "Tree variation"},
    {"streetScenery", "Street scenery"}, {"events", "Street events"}, {"traffic", "Background traffic"},
    {"ambience", "Street ambience"}, {"water", "Water effects"}, {"reflections", "Paint reflections"},
    {"impactDents", "Impact dents"}, {"smartTraffic", "Smart traffic"}, {"busyStreets", "Busy streets"},
    {"debugMenu", "Debug menu"}, {"fps", "FPS counter"}
};
static_assert(std::size(options) == int(Enhancement::count));
std::array<bool, std::size(options)> switches;
std::filesystem::path settingsFile;
std::array<DriveCamera, 2> cameras{};
bool validCamera(int view, bool onFoot) {
    return view == int(DriveCamera::chase) || view == int(DriveCamera::bumper) ||
           (!onFoot && view == int(DriveCamera::seat));
}

int number(ini_t* config, const char* section, const char* key, int fallback, int maximum) {
    const char* text = config ? ini_get(config, section, key) : nullptr;
    if (!text) return fallback;
    char* end;
    long value = std::strtol(text, &end, 10);
    if (end == text) return fallback;
    while (std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end && *end != '#' && *end != ';') return fallback;
    return static_cast<int>(std::clamp(value, 0L, static_cast<long>(maximum)));
}
}

const EnhancementSettings& GetEnhancementSettings() { return settings; }

void LoadEnhancementSettings(ini_t* config, const char* directory) {
    const std::filesystem::path dir(directory);
    settingsFile = dir / "enhancements.ini";
    auto* saved = ini_load(settingsFile.string().c_str());
    std::error_code error;
    const bool legacyFacades = std::filesystem::exists(dir / "quest-chicago-facade-details", error);
    for (size_t i = 0; i < switches.size(); ++i) {
        // Smart traffic and busy streets change the original traffic, so they start off like the debug options.
        const bool fallback = i == int(Enhancement::facades) ? legacyFacades
                            : i < int(Enhancement::debugMenu) && i != int(Enhancement::smartTraffic) &&
                              i != int(Enhancement::busyStreets);
        switches[i] = number(saved, "options", options[i].key, fallback, 1) != 0;
    }
    for (int foot = 0; foot < 2; ++foot) {
        const int view = number(saved, "camera", foot ? "foot" : "car", 0, INT_MAX);
        cameras[foot] = validCamera(view, foot) ? DriveCamera(view) : DriveCamera::chase;
    }
    if (saved) ini_free(saved);
    auto percent = [&](const char* key) { return number(config, "enhancements", key, 100, 200); };
    settings.treeVariation = percent("treeVariation");
    settings.streetDensity = percent("streetDensity");
    settings.eventFrequency = percent("eventFrequency");
    settings.ambienceVolume = percent("ambienceVolume");
}

const char* EnhancementLabel(Enhancement option) { return options[int(option)].label; }
bool EnhancementEnabled(Enhancement option) { return switches[int(option)]; }

static bool savePreferences(const decltype(switches)& optionsToSave, const decltype(cameras)& views) {
    const auto temp = settingsFile.string() + ".tmp";
    FILE* f = std::fopen(temp.c_str(), "w");
    if (!f) return false;
    bool ok = std::fputs("[options]\n", f) >= 0;
    for (size_t i = 0; i < switches.size() && ok; ++i) {
        const bool value = optionsToSave[i];
        ok = std::fprintf(f, "%s=%d\n", options[i].key, int(value)) >= 0;
    }
    ok = ok && std::fprintf(f, "[camera]\ncar=%d\nfoot=%d\n", int(views[0]), int(views[1])) >= 0;
    ok = std::fclose(f) == 0 && ok;
    if (!ok || std::rename(temp.c_str(), settingsFile.string().c_str()) != 0) {
        std::remove(temp.c_str());
        return false;
    }
    return true;
}

bool SetEnhancementEnabled(Enhancement option, bool enabled) {
    auto updated = switches;
    updated[int(option)] = enabled;
    if (!savePreferences(updated, cameras)) return false;
    switches = updated;
    return true;
}

DriveCamera PreferredCamera(bool onFoot) { return cameras[onFoot]; }

bool SavePreferredCamera(bool onFoot, DriveCamera view) {
    if (!validCamera(int(view), onFoot)) return false;
    if (view == cameras[onFoot]) return true;
    auto updated = cameras;
    updated[onFoot] = view;
    if (!savePreferences(switches, updated)) return false;
    cameras = updated;
    return true;
}
