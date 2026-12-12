#pragma once

// Captured per ride: furniture can become a physics body and events use real
// civilian slots, so replay playback must use the recorded population settings.
struct StreetPopulation {
    int density = 100;
    int frequency = 100;

    // Round fractional objects stochastically with a stable per-block value.
    // Do not consume the game's random stream or change placement at 100%.
    int count(int baseline, unsigned seed) const {
        return (baseline * density + int(seed % 100u)) / 100;
    }

    unsigned wait(unsigned baselineTicks) const {
        return frequency ? (baselineTicks * 100u + unsigned(frequency / 2)) / unsigned(frequency) : 0;
    }
};

struct StreetRecording {
    unsigned seed{};
    bool police{}, extended{};
    StreetPopulation population;
    bool newEncounters{}; // QEV4 enables gunfire and changes traffic event endings.
    bool yieldChaseToPlayer{}; // QEV5 releases the ambient patrol when Tanner gains felony.
    bool rareSpills{}; // QEV6 samples cargo spills less often when choosing an encounter.

    bool recklessJunctions{}; // QEV7 replaces the periodic weave with a junction encounter.
    bool throughJunctions{}; // QEV8 runs only junctions where the road carries on straight ahead.

    void save(int (&words)[6]) const;
    static StreetRecording load(const int (&words)[6]);
};

const StreetPopulation& RideStreetPopulation();
bool StreetPopulationFollowsPlayer();
