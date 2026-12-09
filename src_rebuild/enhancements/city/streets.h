#pragma once

// Decorations are rebuilt per ride, stepped at game rate, and drawn from either eye.
void QuestClearParkZones();
void QuestAddParkZone(int x0,int z0,int x1,int z1);
void QuestResetStreets();
void QuestStepStreets(bool horn);
void QuestDrawStreets();
float QuestWindPhase();
float QuestWindStrength();
void QuestStreetListener();
void QuestSilenceStreets();
void QuestCloseStreetAudio();
struct PEDESTRIAN;
PEDESTRIAN* QuestShopPorter(int x, int groundY, int z, unsigned seed);
void QuestFinishShopPorter(PEDESTRIAN* p, unsigned seed);
bool QuestSpawnStreetVisitor(int available);
void QuestEndStreetVisit(PEDESTRIAN* ped);
void QuestConversationGesture(const PEDESTRIAN& ped, float& left, float& right);
bool QuestInitialParkSeat(int x, int z);
void QuestTalkGesture(unsigned tick, unsigned seed, unsigned speakerSeed, bool secondSpeaker, float& left, float& right);

bool QuestPedFooting(int x, int z, int renderY, bool allowVerge, int& height);
void QuestLoadMiamiGroundNames(const char* names, int size);
bool QuestPedestrianExcluded(int x, int z, int renderY);
bool QuestCasinoCabStand(VECTOR& road);
