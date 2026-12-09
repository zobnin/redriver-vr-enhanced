#pragma once

typedef struct _CAR_DATA CAR_DATA;
namespace Driver1Story {
void resetCargo();
void loadCargo(const CAR_DATA& car);
bool stepCargo(const CAR_DATA& car);
void drawCargo(const CAR_DATA& car);
}
