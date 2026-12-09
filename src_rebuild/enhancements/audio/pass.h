#pragma once

struct DriveView;
struct _CAR_DATA;
void QuestPassListener(const DriveView& head);
void QuestSilencePassEffects();
void QuestClosePassEffects();

enum class ContactSurface { scenery, bodywork, breakable };

void QuestInitPassEffects();
void QuestBeginPassTick();
void QuestDryRoadTyres(const _CAR_DATA& car, int wheelsOnPavement);
void QuestCarContact(const _CAR_DATA& car, ContactSurface surface, int depth, int x, int y, int z, int nx, int nz, int vx, int vz);
void QuestStepPassEffects();
