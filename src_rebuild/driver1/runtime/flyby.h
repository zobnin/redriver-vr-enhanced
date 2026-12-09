#pragma once
#include "Game/dr2types.h"

namespace Driver1::Flyby {
bool start(int id, int titleTicks);
bool active();
bool skipping();
bool cameraActive();
bool showingTitle();
int fadeFromBlack();
bool camera(VECTOR& eye, SVECTOR& angles);
void advance();
void skip();
void reset();
}
