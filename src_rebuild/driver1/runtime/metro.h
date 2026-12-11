#pragma once
#include "city.h"

struct CELL_OBJECT;
namespace Driver1 {
// Trains, streetcars and the ambient objects of the PS1 city event lists.
inline bool hasEventTraffic(int city) { return city == CITY_MIAMI || city == CITY_FRISCO || city == CITY_LA; }
void initMetro();
void stepMetro();
void prepareMetroFrame(float fraction);
void drawMetro();
int writeTramColliders(CELL_OBJECT* output, int capacity);
} // namespace Driver1
