#include "street_population.h"
#include <algorithm>

namespace {
// QEV1 shuffles five event types, QEV2 eleven. QEV3 adds the two tunings
// that affect the physical world. QEV4 enables checkpoint fire, night
// shootouts and new traffic endings using the same six reserved words.
constexpr int firstRoster = 0x31564551;
constexpr int fullRoster = 0x32564551;
constexpr int tunedRoster = 0x33564551;
constexpr int nightRoster = 0x34564551;
constexpr int felonyRoster = 0x35564551;
constexpr int rareSpillRoster = 0x36564551;
constexpr int junctionRoster = 0x37564551;
constexpr int throughRoster = 0x38564551;
}

void StreetRecording::save(int (&words)[6]) const {
    const bool tuned = population.density != 100 || population.frequency != 100;
    words[0] = throughJunctions ? throughRoster : recklessJunctions ? junctionRoster : rareSpills ? rareSpillRoster : yieldChaseToPlayer ? felonyRoster : newEncounters ? nightRoster :
               tuned ? tunedRoster : (extended ? fullRoster : firstRoster);
    words[1] = int(seed);
    words[2] = int(police);
    if (tuned || newEncounters) {
        words[3] = population.density;
        words[4] = population.frequency;
    }
}

StreetRecording StreetRecording::load(const int (&words)[6]) {
    StreetRecording recording;
    recording.throughJunctions = words[0] == throughRoster;
    recording.recklessJunctions = recording.throughJunctions || words[0] == junctionRoster;
    recording.rareSpills = recording.recklessJunctions || words[0] == rareSpillRoster;
    recording.yieldChaseToPlayer = recording.rareSpills || words[0] == felonyRoster;
    recording.newEncounters = recording.yieldChaseToPlayer || words[0] == nightRoster;
    recording.extended = recording.newEncounters || words[0] == tunedRoster || words[0] == fullRoster;
    if (recording.extended || words[0] == firstRoster) {
        recording.seed = unsigned(words[1]);
        recording.police = words[2] == 1;
    }
    if (recording.newEncounters || words[0] == tunedRoster)
        recording.population = {std::clamp(words[3], 0, 200), std::clamp(words[4], 0, 200)};
    return recording;
}
