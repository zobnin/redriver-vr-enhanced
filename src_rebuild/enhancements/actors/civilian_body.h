#pragma once

void QuestInitCivilianBodies();
void QuestCaptureCivilianStep();
void QuestStepCivilianStances();
void QuestResetCivilianSlot(const PEDESTRIAN& ped);
void QuestBeginCivilianFrame(float fraction);
void QuestDrawCivilian(const PEDESTRIAN& ped);
struct StreetPerformance;
void QuestPreviewCivilian(int slot, const PEDESTRIAN& ped, int first, int last, float fraction,
                          float standing, float left, float right, const StreetPerformance& job);
