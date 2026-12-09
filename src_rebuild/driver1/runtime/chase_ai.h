#pragma once

struct _CAR_DATA;

// The PS1 replay stores sparse world positions as well as the driver's inputs.
void Driver1ResetChaseRoute(const unsigned char* positions, int frames);
bool Driver1RecoveringChase();
int Driver1TakeResumeTick();
void Driver1FollowChaseRoute(_CAR_DATA& car);

// Maximum approach speed along a steered path, in native world units per tick.
int Driver1ChaseSpeed(const _CAR_DATA& car, int& steer, int desired, const _CAR_DATA* ramTarget = nullptr);
