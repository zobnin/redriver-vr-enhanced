#include "enhancements/settings.h"
#include "utils/ini.h"
#include <cstdlib>
#include <cstdio>
#include <unistd.h>
#include <filesystem>

int main() {
    char directory[] = "/tmp/redriver-options-XXXXXX";
    if (!mkdtemp(directory)) return 1;
    LoadEnhancementSettings(nullptr, directory);
    const auto& settings = GetEnhancementSettings();
    if (settings.treeVariation != 100 || settings.eventFrequency != 100 || !EnhancementEnabled(Enhancement::haze) ||
        !EnhancementEnabled(Enhancement::impactDents) || EnhancementEnabled(Enhancement::smartTraffic) ||
        !EnhancementEnabled(Enhancement::busyStreets)) return 1;
    if (EnhancementEnabled(Enhancement::debugMenu) || EnhancementEnabled(Enhancement::fps) ||
        !SetEnhancementEnabled(Enhancement::debugMenu, true) ||
        !SetEnhancementEnabled(Enhancement::fps, true)) return 1;

    if (PreferredCamera(false) != DriveCamera::chase || PreferredCamera(true) != DriveCamera::chase ||
        !SavePreferredCamera(false, DriveCamera::seat) || !SavePreferredCamera(true, DriveCamera::bumper) ||
        SavePreferredCamera(true, DriveCamera::seat)) return 1;

    char filename[] = "/tmp/redriver-settings-XXXXXX";
    int fd = mkstemp(filename);
    if (fd < 0) return 1;
    FILE* file = fdopen(fd, "w");
    if (!file) { close(fd); unlink(filename); return 1; }
    std::fputs("[game]\nquestDistantScenery=0\nquestSkyline=0\n"
               "[enhancements]\nfullCity=1\ntreeVariation=0\nstreetDensity=325\n"
               "eventFrequency=2bad\nambienceVolume=50 # half volume\n", file);
    int status = std::fclose(file);
    ini_t* ini = ini_load(filename);
    unlink(filename);
    if (!ini || status) return 1;
    if (EnhancementEnabled(Enhancement::facades) || !SetEnhancementEnabled(Enhancement::haze, false) ||
        !SetEnhancementEnabled(Enhancement::facades, true) || !SetEnhancementEnabled(Enhancement::impactDents, false) ||
        !SetEnhancementEnabled(Enhancement::smartTraffic, true) ||
        !SetEnhancementEnabled(Enhancement::busyStreets, false)) return 1;
    LoadEnhancementSettings(ini, directory);
    std::filesystem::remove_all(directory);
    ini_free(ini);
    return PreferredCamera(false) != DriveCamera::seat || PreferredCamera(true) != DriveCamera::bumper ||
           settings.treeVariation != 0 || settings.streetDensity != 200 ||
           settings.eventFrequency != 100 || settings.ambienceVolume != 50 ||
           EnhancementEnabled(Enhancement::haze) || !EnhancementEnabled(Enhancement::facades) ||
           EnhancementEnabled(Enhancement::impactDents) || !EnhancementEnabled(Enhancement::smartTraffic) ||
           EnhancementEnabled(Enhancement::busyStreets) ||
           !EnhancementEnabled(Enhancement::debugMenu) || !EnhancementEnabled(Enhancement::fps);
}
