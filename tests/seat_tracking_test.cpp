#undef NDEBUG
#include <cassert>
#include <cmath>
#include "drive.h"
#include "driver_seat.h"

int main() {
    // Turn and lean, with the eyes 64 mm apart along the head's right axis.
    const DriveView head = {{{.8f,0,.6f},{0,1,0},{-.6f,0,.8f}}, {.12f,-.04f,.08f}, .78f};
    auto track = [&](float side) {
        auto view = head;
        for (int i = 0; i < 3; ++i) view.offset[i] += side * head.rotation[i][0];
        view.scalePosition(DriveView::firstPersonScale);
        return view;
    };
    const auto left = track(-.032f), right = track(.032f), centre = track(0);
    float separation[3];
    for (int i = 0; i < 3; ++i) {
        separation[i] = right.offset[i] - left.offset[i];
        assert(std::abs((left.offset[i] + right.offset[i]) * .5f - centre.offset[i]) < 1e-6f);
        for (int j = 0; j < 3; ++j) assert(left.rotation[i][j] == head.rotation[i][j]);
    }
    assert(left.horizontalHalfAngle == head.horizontalHalfAngle);
    const float scale = std::hypot(separation[0], separation[1], separation[2]) / .064f;
    for (int i = 0; i < 3; ++i) assert(std::abs(centre.offset[i] - head.offset[i] * scale) < 1e-6f);

    // Body widths in the starter meshes, in each game's native units.
    const float havana = 282.f / (CityUnitsPerMetre(1) * scale);
    const float miami = 404.f / (CityUnitsPerMetre(CITY_MIAMI) * scale);
    assert(havana > 1.75f && havana < 1.9f);
    assert(miami > 1.75f && miami < 1.9f);

    for (int city : {1, int(CITY_MIAMI)}) {
        const float metre = CityUnitsPerMetre(city) * DriveView::firstPersonScale;
        const int eyes = DriveView::standingEyeHeight(CityUnitsPerMetre(city));
        assert(std::abs(eyes - 1.62f * metre) <= .501f);
        assert(eyes > CityLength(city, 226) && eyes < CityLength(city, 262)); // Chin to crown.
        auto tallCabin = [metre](float length, float glass) {
            return DriverSeat::tallCabin(length * metre, glass * metre, metre);
        };
        assert(!tallCabin(4.92f, .40f));  // Miami car
        assert(!tallCabin(8.58f, .40f));  // Vegas limousine
        assert(!tallCabin(10.38f, .18f)); // Body strip above the Rio door
        assert(tallCabin(8.50f, 1.02f));
        assert(tallCabin(10.38f, 1.34f));
        auto checkFit = [metre](float setback, float reach, float advance, float wheelReach) {
            const auto fit = DriverSeat::fitSeat(setback * metre, reach * metre, metre);
            assert(std::abs(fit.advance / metre - advance) < 1e-6f);
            assert(std::abs(fit.wheelReach / metre - wheelReach) < 1e-6f);
        };
        checkFit(.45f, .63f, .08f, .42f);
        checkFit(.45f, .49f, .08f, .41f);
        checkFit(.35f, .44f, .04f, .40f);
        checkFit(.10f, .55f, .05f, .42f);
        checkFit(.25f, .37f, 0.f, .37f);
        checkFit(0.f, .62f, 0.f, .42f);
    }
}
