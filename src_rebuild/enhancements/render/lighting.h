#pragma once

bool QuestBeaconActive(const CAR_DATA* car);
float QuestBeaconPulse(const CAR_DATA& car, SVECTOR& localLamp);
float QuestLampDarkness();
int QuestIndicatorBrightness(const CAR_DATA& car);
void QuestStepLights();
void QuestPrepareFrameLights();
struct QuestEyeLights;
const QuestEyeLights& QuestPrepareEyeLights(const VECTOR& centre);
void QuestVisitObjectLights(CELL_OBJECT* cop, MODEL* model);
int QuestLampBrightness(const CELL_OBJECT& cop);
void QuestTrafficLamp(CELL_OBJECT* cop, int x, int y, int z, int flag, int yaw);
void QuestStreetLamp(CELL_OBJECT* cop, int x, int y, int z, int type, int colour);
void QuestSmallLamp(CELL_OBJECT* cop, int x, int y, int z, int type);
void QuestCollectFlames();
void QuestAddFlame(int x, int y, int z, float brightness);
