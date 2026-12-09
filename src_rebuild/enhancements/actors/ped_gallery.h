#pragma once

struct DriveInput;
bool QuestInPedGallery();
void QuestLeavePedGallery();
void QuestStepPedGallery(const DriveInput& input);
void QuestGalleryCamera(float fraction);
void QuestDrawPedGallery(float fraction);
void QuestDrawGalleryControls();
