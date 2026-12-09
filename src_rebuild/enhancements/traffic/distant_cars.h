#pragma once

// Called with the interpolated game car during each eye pass.
bool QuestDrawBeaconLens(const CAR_DATA& car, float pulse, SVECTOR& localLamp);
// Returns true when the complete wheels have also been drawn.
bool QuestDrawCarAxles(const CAR_DATA& car, const MATRIX& modelToEye, const VECTOR& eye);
void QuestDrawDistantCar(const CAR_DATA& car);
// Road heights and building occluders come from the immutable city index.
bool QuestRoadDeck(int x, int z, int& road, int& y);
bool QuestBuildingHides(const VECTOR_NOPAD& eye, const VECTOR_NOPAD& target);
void QuestInitCrossTraffic();
void QuestStepCrossTraffic();
void QuestDrawCrossTraffic(float fraction);
void QuestDrawCrossingBody(int model, int palette, const VECTOR_NOPAD& road, int heading, float coverage);

void QuestDrawRecordedCar(int model, int palette, const VECTOR_NOPAD& centre, const MATRIX& matrix);
