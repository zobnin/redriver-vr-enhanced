#undef NDEBUG // The CTest target also runs in optimized builds.
#include <cassert>

#include "street_population.h"
#include "tree_variation.h"

#include <algorithm>
#include <cmath>

int main() {
    for (int percent : {0, 1, 50, 100, 150, 200}) {
        // Differing density and frequency catch swapped fields in replay IO.
        StreetRecording ride{0xd02347c1u, true, true, {percent, 200 - percent}};
        int words[6]{};
        ride.save(words);
        const auto replay = StreetRecording::load(words);
        assert(replay.seed == ride.seed && replay.police && replay.extended);
        assert(replay.population.density == percent && replay.population.frequency == 200 - percent);
        assert(words[0] == (percent == 100 ? 0x32564551 : 0x33564551));

        assert(!replay.newEncounters);
        ride.newEncounters = true;
        ride.save(words);
        const auto night = StreetRecording::load(words);
        assert(words[0] == 0x34564551 && night.newEncounters && night.extended && night.police);
        assert(night.seed == ride.seed && night.population.density == percent &&
               night.population.frequency == 200 - percent);
        assert(!night.yieldChaseToPlayer);
        ride.yieldChaseToPlayer = true;
        ride.save(words);
        const auto chase = StreetRecording::load(words);
        assert(words[0] == 0x35564551 && chase.yieldChaseToPlayer && chase.newEncounters && chase.police);
        assert(!chase.rareSpills);
        assert(chase.population.density == percent && chase.population.frequency == 200 - percent);
        ride.rareSpills = true;
        ride.save(words);
        const auto current = StreetRecording::load(words);
        assert(words[0] == 0x36564551 && current.rareSpills && current.yieldChaseToPlayer);
        assert(current.population.frequency == ride.population.frequency && current.seed == ride.seed);

        assert(!current.recklessJunctions);
        ride.recklessJunctions = true;
        ride.save(words);
        const auto junction = StreetRecording::load(words);
        assert(words[0] == 0x37564551 && junction.recklessJunctions && junction.rareSpills);
        assert(junction.population.frequency == ride.population.frequency && junction.seed == ride.seed);

        assert(!junction.throughJunctions);
        ride.throughJunctions = true;
        ride.save(words);
        const auto through = StreetRecording::load(words);
        assert(words[0] == 0x38564551 && through.throughJunctions && through.recklessJunctions && through.rareSpills);
        assert(through.population.frequency == ride.population.frequency && through.seed == ride.seed);

        int furniturePasses = 0;
        for (unsigned seed = 0; seed < 100; ++seed) {
            furniturePasses += replay.population.count(1, seed);
            assert(replay.population.count(16, seed) <= 32);
        }
        assert(furniturePasses == percent);
        const int frequency = replay.population.frequency;
        const int wait = replay.population.wait(600);
        if (frequency)
            assert(std::abs(wait * frequency - 60000) <= frequency / 2);
        else
            assert(wait == 0);

        CityTrees::configure(percent);
        float low = 1.f, high = 1.f;
        for (const auto& shape : CityTrees::shapes) {
            low = std::min(low, shape.height);
            high = std::max(high, shape.height);
        }
        assert(std::abs((high - low) - .30f * percent / 100) < .000001f);
        int tinted = 0;
        for (int i = 0; i < 10000; ++i) {
            const int x = 9474 + i, z = -4383 - i;
            tinted += (CityTrees::style(0, x, z, 11, false, false) >> 6) != 0;
            if (percent == 0) assert(CityTrees::yaw(x, z, 36) == 36);
        }
        assert(std::abs(tinted - 50 * percent) < 180);
        if (percent == 100) assert(tinted == 4957); // Previous city palette for these placements.
    }
    for (int tag : {0, 0x31564551, 0x32564551}) {
        int words[6] = {tag, 983, 1, 0, 0, 0};
        const auto old = StreetRecording::load(words);
        assert(old.population.density == 100 && old.population.frequency == 100);
        assert(old.seed == (tag ? 983u : 0u) && old.police == (tag != 0));
        assert(old.extended == (tag == 0x32564551));
    }
    const int damaged[6] = {0x33564551, 983, 0, -1, 999, 0};
    const auto replay = StreetRecording::load(damaged);
    assert(replay.population.density == 0 && replay.population.frequency == 200);
}
