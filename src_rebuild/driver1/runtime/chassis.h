#pragma once

namespace Driver1 {
void loadChassis();
void setReplayStartPose(CAR_DATA& car, int heading, int fallbackHeight);
int followCameraLift(const CAR_DATA& car);
bool hasCargoBed(int slot);
void setupChassis(int slot, int body, int externalModel);
void restoreCleanPanels(MODEL* source);
void prepareDenting(int slot, int body, const MODEL* source);
void dentCar(CAR_DATA* car);
} // namespace Driver1
