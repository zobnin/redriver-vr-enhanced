#include "driver2.h"
#include "C/bcollide.h"
#include "C/wheelforces.h"
#include "driver1/cities.h"
#include "driver1/mission_rules.h"
#include "driver1/runtime/damage.h"
#include <cstdio>

int GameLevel = CITY_MIAMI;
int gPlayerDamageFactor = 2048, gCopDifficultyLevel = 1;
HANDLING_TYPE handlingType[7]{};

// Retail Pursuit requests city slot 2. Undercover also uses slots 1 and 3 and the selected player car.
static_assert(Driver1::missionBody(2, Driver1::playerBody(0)) == 1);
static_assert(Driver1::chassisRow(Driver1::missionBody(2, Driver1::playerBody(0))) == 6);
static_assert(Driver1::missionBody(1, Driver1::playerBody(0)) == 0 && Driver1::missionResidentSlot(1) == 3);
static_assert(Driver1::missionBody(3, Driver1::playerBody(0)) == 2 && Driver1::missionResidentSlot(3) == 1);
static_assert(Driver1::missionBody(0, Driver1::playerBody(3)) == 11);

int main() {
    // US PS1, Bust Out Jean Paul. Three rear rams. A single ram can make
    // several contacts on consecutive simulation ticks, on either rear panel.
    constexpr int hits[][3] = {
        {112117,4,1711}, {89279,4,2802}, {62026,3,3833}, {52043,3,4842}, {9724,3,5759}, {9724,3,6676},
        {116069,4,7825}, {94702,4,8927}, {65755,3,9966}, {58186,3,10988}, {12821,3,11912}, {13873,3,12837},
        {118729,4,13992}, {97509,4,15100}, {54729,4,16115}
    };
    CAR_DATA lead{}, tanner{}, traffic{};
    tanner.controlType = CONTROL_TYPE_PLAYER;
    lead.controlType = CONTROL_TYPE_LEAD_AI;
    traffic.controlType = CONTROL_TYPE_CIV_AI;
    lead.hd.where.m[0][0] = lead.hd.where.m[2][2] = 4096;
    for (const auto& hit : hits) {
        int lever[3]{hit[1] == 3 ? 180 : -180, 0, -520};
        Driver1::damageFromCar(lead, lever, hit[0], tanner);
        if (lead.totalDamage != hit[2]) {
            std::fprintf(stderr, "Impact %d, got %u damage, expected %d\n",hit[0],lead.totalDamage,hit[2]);
            return 1;
        }
    }
    if (lead.ap.damage[3] != 4095 || lead.ap.damage[4] != 4095) return 2;
    const int lever[3]{-180,0,520};
    if (Driver1::damageFromCar(lead, lever, 4095, tanner) || lead.ap.damage[0]) return 3;
    if (!Driver1::damageFromCar(lead, lever, 4096, traffic) || !lead.ap.damage[0] || lead.totalDamage != 16115)
        return 4;
    if (Driver1::scaleDamage(tanner, 1025) != 513 || Driver1::scaleDamage(lead, 1025) != 1025) return 5;
    handlingType[1].fourWheelDrive = 1;
    traffic.hndType = 1;
    constexpr int expected[] = {1024, 768, 448};
    for (gCopDifficultyLevel = 0; gCopDifficultyLevel < 3; ++gCopDifficultyLevel) {
        if (Driver1::scaleDamage(traffic,1024) != expected[gCopDifficultyLevel]) return 6;
    }
    GameLevel = 0; // Chicago
    ApplyDamage(&tanner,2,1025,0);
    if (tanner.totalDamage != 1025) return 7;

    using Range = Driver1::ChaseRange;
    Range range;
    if (range.check(15901,0,false,false) != Range::chasing || range.check(20000,20000,false,false) != Range::chasing ||
        range.check(28285,0,false,true) != Range::escaped || range.check(28284,0,false,true) != Range::caught ||
        range.check(10239,0,true,false) != Range::caught || range.check(10240,0,true,false) != Range::escaped)
        return 8;
    range.finish = 100000000; // San Francisco Pursuit 1
    if (range.check(9999,0,true,false) != Range::caught || range.check(10000,0,true,false) != Range::escaped ||
        range.check(400000,500000,false,false) != Range::escaped) return 9;
    return 0;
}
