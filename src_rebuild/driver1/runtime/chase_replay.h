#pragma once

namespace Driver1 {
void resetChase();
bool loadChase(int entry, int& x, int& z, int& heading);
int spawnChaseLead(int entry, int modelSlot, int palette);
bool stepChaseCar(CAR_DATA* car);
int chaseFramesLeft();
void resetChaseTimer();
void showChaseTimer();
bool stepChaseTraffic();
void forgetTrafficCar(int slot);
bool recordedTrafficCar(int slot);
} // namespace Driver1
