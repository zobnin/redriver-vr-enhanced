#pragma once
#include "../Game/city.h"

#ifdef __cplusplus
namespace Driver1 {
inline constexpr int garageParkedModel = 12; // Spare IVIEW car slot for the textured PLAYER1LA.
inline constexpr int roadBarrierFlag = 0x4000; // Imported COLLISION_PACKET.flags
// PS1 slot 0 is the selected player car. Slots 1–3 are the police car and two civilians.
inline constexpr int playerBody(int ps1Selection) { return 8 + (unsigned(ps1Selection) <= 4 ? ps1Selection : 0); }
inline constexpr int missionBody(int ps1Slot, int playerModel) {
    if (ps1Slot == 0) return playerModel;
    return unsigned(ps1Slot) <= 3 ? ps1Slot - 1 : -1;
}
// San Francisco and New York carry the PS1 cab (texture set D, with its roof sign) as body 9.
inline constexpr int taxiBody(int city) { return city == CITY_FRISCO || city == CITY_NEWYORK ? 9 : -1; }
inline constexpr int chassisRow(int body) { return body >= 8 ? body - 8 : body + 5; }
// The port keeps police in resident slot 3 and the two civilian bodies in slots 2 and 1.
inline constexpr int missionResidentSlot(int ps1Slot) { return ps1Slot == 0 ? 0 : 4 - ps1Slot; }
inline constexpr int civilianSlot(int ps1Model) { return missionResidentSlot(ps1Model == 3 ? 3 : 2); }
// The retail Brooklyn Bridge median uses three unnamed resident models.
inline constexpr bool isBridgeMedian(int city, int model) {
    return city == CITY_NEWYORK && (model == 646 || model == 647 || model == 665);
}
inline constexpr bool isTrackFence(int city, int model) {
    return city == CITY_TRAIN && model == 84;
}
struct City {
    const char *name, *file, *discFile;
    int x, z, heading;
    int sky[3], music[2];
};
// The PS1 LA and Newcastle rides each have a single time variant.
inline constexpr City cities[] = {
    {"Miami", "MIAMI", "MIAMI.LEV", 64500, -22500, 0, {4, 5, 6}, {3, 4}},
    {"San Francisco", "FRISCO", "FRISCO.LEV", -255000, 203250, 1024, {10, 11, 12}, {5, 6}},
    {"Los Angeles", "LA", "LA.LEV", -159000, -169500, 1024, {2, 2, 3}, {7, 7}},
    {"New York", "NEWYORK", "NEWYORK.LEV", -87000, 56250, 0, {7, 8, 9}, {0, 1}},
    {"Newcastle", "NEWCASTLE", "CREDITS.LEV", -8250, 48750, 0, {1, 1, 1}, {2, 2}},
    {"Desert", "TRAIN", "TRAIN.LEV", -6750, -37500, 0, {0, 0, 0}, {7, 7}},
    {"Parking garage", "IVIEW", "IVIEW.LEV", -10500, -22144, 0, {4, 5, 6}, {3, 4}}
};
static_assert(sizeof(cities) / sizeof(*cities) == CITY_COUNT - CITY_MIAMI);
}
#endif
