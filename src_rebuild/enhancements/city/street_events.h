#pragma once

struct _CAR_DATA;
struct PEDESTRIAN;
struct REPLAY_SAVE_HEADER;

unsigned QuestResetStreetEvents(unsigned freshSeed, bool playableCity);
void QuestStepStreetEvents();
bool QuestStreetEventsEnabled();
bool QuestStreetGunfireEnabled();
bool QuestRecordedPolice(bool setting);
void QuestSaveStreetEvents(REPLAY_SAVE_HEADER& header);
void QuestLoadStreetEvents(const REPLAY_SAVE_HEADER& header);
void QuestForgetEventCar(_CAR_DATA* car);
void QuestSwapEventCars(int first, int second);
bool QuestDriveEventCar(_CAR_DATA* car);
void QuestEventDriving(_CAR_DATA* car, int& steer, int& thrust, bool obstacleAhead);
bool QuestIsStreetPatrol(const _CAR_DATA* car);
bool QuestStreetEventCar(const _CAR_DATA* car); // any car a street event drives or keeps standing
bool QuestStreetEventHazards(const _CAR_DATA* car);
struct StreetPerformance;
bool QuestIncidentReactionsEnabled();
void QuestWitnessImpact(int x, int y, int z);
bool QuestWatchingCrash(PEDESTRIAN* ped);
bool QuestIsWitness(const PEDESTRIAN& ped);
void QuestForgetEventPed(PEDESTRIAN* ped);
bool QuestIncidentGesture(const PEDESTRIAN& ped, float& left, float& right);
bool QuestIncidentJob(const PEDESTRIAN& ped, float fraction, StreetPerformance& job);
bool QuestEventDoorPose(const PEDESTRIAN& ped, float fraction);
bool QuestEventReversing(const _CAR_DATA* car);
void QuestDrawIncident();
bool QuestActorOwnVehicle(const PEDESTRIAN& ped, const _CAR_DATA* car);
void QuestEventCarContact(const _CAR_DATA& first, const _CAR_DATA& second);
