#include "driver2.h"
#include "C/traffic_distances.h"
#include "gte/rcossin_tbl.h"
#include <cmath>
#include <cstdio>
#include <initializer_list>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main()
{
    for (int city = 0; city < CITY_COUNT; ++city) {
        for (bool busy : {false, true}) {
            const bool imported = IsDriver1City(city);
            const TrafficDistances ride{city, busy};
            CHECK(ride.carRange() == (imported ? (busy ? 43875 : 40500) : (busy ? 26000 : 24000)));
            CHECK(ride.inCarRange(ride.carRange(), 0));
            CHECK(!ride.inCarRange(ride.carRange(), 1));
            CHECK(!ride.inCarRange(0, -ride.carRange() - 1));
            CHECK(!ride.inCarRange(65536, 65536));
            CHECK(ride.backgroundStartMetres() == (imported ? (busy ? 117 : 108) : 100));
            CHECK(ride.pedestrianRange() == CityLength(city, busy ? 24576 : 20496));
            CHECK(ride.pedestrianStep(1536) == (imported ? 2250 : 1536));
            // In Havana a wide road can move the sampled point beyond 26,000 units.
            if (city == 1 && busy) {
                CHECK(ride.inCarRange(10240, 20480));
                CHECK(!ride.inCarRange(10240, 24576));
            }

            for (int i = 0; i < 44; ++i) {
                const int angle = i * ONE / 44;
                const int x = ride.carOffset(RSIN(angle)), z = ride.carOffset(RCOS(angle));
                const double distance = std::hypot(x, z);
                CHECK(ride.inCarRange(x, z));
                if (imported)
                    CHECK(std::abs(distance / 375 - (busy ? 104.5 : 76.0)) < .03);
                else {
                    CHECK(x == FIXEDH(RSIN(angle) * (busy ? 11 : 8)) * 2048);
                    CHECK(z == FIXEDH(RCOS(angle) * (busy ? 11 : 8)) * 2048);
                }
            }
        }
    }
}
