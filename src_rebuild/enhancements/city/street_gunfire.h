#pragma once
#include "driver2.h"

// Positions here use the rendering convention (Y increases downwards).
void QuestResetGunfire();
void QuestRoadblockFire(PEDESTRIAN& officer);
void QuestFireStreetShot(const PEDESTRIAN& actor, VECTOR_NOPAD target, bool roadblock);
void QuestDrawStreetGunfire();
