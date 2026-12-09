#pragma once

enum class GameMenuKey { none, up, down, left, right, confirm, back };
bool QuestUpdatePause(bool menu, GameMenuKey key, float stickX, float stickY, bool rotateMap);
void QuestFrontendFrame(GameMenuKey key);
const char* QuestPrepareRide(int city, bool night);
void QuestShowGameResult(bool complete);
bool QuestRideMenuVisible();
bool QuestRideRequested();
bool QuestRidePoliceEnabled();
bool QuestMapPanelOpaque();
void QuestDefaultRideSpawn();
void QuestApplyRideSpawn(int& x, int& z, int& heading);
bool QuestUpdateRideMenu(bool toggle, bool confirm, float x, float y);
void QuestDrawRideMenu();
bool QuestSampleFps();
void QuestDrawFps();
void QuestStartSelectedRide();
void QuestShowProgressSaveError();
void QuestStoryError(const char* message);
