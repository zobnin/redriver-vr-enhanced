#pragma once

namespace Driver1 {
// Defaults in the US PS1 mission variable table. Slots 47 and 48 scale
// police engine power and desired speed respectively as felony increases.
struct PoliceRules {
    int respawnTicks = 300;
    int speed = 4096, power = 4096;
    int powerGain = 819, speedGain = 819, respawnGain = 2048;
    int batterFelony = 3072, roadblockFelony = 1638, immortal = 0;

    bool set(int slot, int value) {
        switch (slot) {
        case 15: respawnTicks = value; break;
        case 42: speed = value; break;
        case 43: power = value; break;
        case 47: powerGain = value; break;
        case 48: speedGain = value; break;
        case 49: respawnGain = value; break;
        case 51: batterFelony = value; break;
        case 53: immortal = value; break;
        case 57: roadblockFelony = value; break;
        default: return false;
        }
        return true;
    }
    void apply() const;
};

struct ChaseRange {
    // During playback these two script fields are squared X/Z distances.
    int finish = 104857600, lost = 800000000;
    enum Result { chasing, caught, escaped };
    Result check(long long dx, long long dz, bool ended, bool wrecked) const {
        const auto distance = dx * dx + dz * dz;
        if (distance > lost) return escaped;
        if (wrecked) return caught;
        if (!ended) return chasing;
        return distance < finish ? caught : escaped;
    }
};
}
