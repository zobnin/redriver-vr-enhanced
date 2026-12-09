#pragma once
#include "city.h"

struct CELL_OBJECT;
namespace Driver1 {
inline bool hasRailTraffic(int city) { return city == CITY_MIAMI || city == CITY_FRISCO; }
void initMetro();
void stepMetro();
void prepareMetroFrame(float fraction);
void drawMetro();
int writeTramColliders(CELL_OBJECT* output, int capacity);
} // namespace Driver1
