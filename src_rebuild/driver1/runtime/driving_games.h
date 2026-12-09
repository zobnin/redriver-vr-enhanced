#pragma once
#include "driver1/driving_games.h"
#include "Game/dr2types.h"

int Driver1GameRoute(int type, int city, int mission);
int Driver1GameNumber(int type, int city, int route);
bool Driver1LoadGame(int mission);
bool Driver1StepGame(MR_THREAD* thread);
const Driver1::DrivingGame& Driver1CurrentGame();
SCORE_ENTRY* Driver1ScoreTable();
void Driver1SaveScoreTable();
