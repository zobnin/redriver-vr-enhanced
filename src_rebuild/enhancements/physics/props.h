#pragma once

// Included after driver2.h. Moved map objects keep their identity for the ride.
void QuestResetProps();
void QuestInitPropModels();
bool QuestDislodgeProp(const CELL_OBJECT& object, const PACKED_CELL_OBJECT* packed,
                       const CRET2D& contact, const LONGVECTOR4& pointVelocity);
void QuestStepProps(bool gameTick, float fraction);
void QuestDrawProps();
extern unsigned char questMovedPropSlots[2048];
bool QuestPropMovedAt(int region, unsigned index);
bool QuestPropMovedInResidentRegion(unsigned index);
inline bool QuestMapPropMoved(unsigned index)
{
    return (questMovedPropSlots[index / 8] & (1u << (index % 8))) &&
           QuestPropMovedInResidentRegion(index);
}
bool QuestHitCourseCone(int modelType, const VECTOR& position, const VECTOR& velocity);
bool QuestWakeStreetProp(const CELL_OBJECT& object);
void QuestDrawStreetProp(const CELL_OBJECT& object);

unsigned QuestPlaceRoadCone(const VECTOR& road, int yaw);
unsigned QuestPlaceEventCrate(const VECTOR& position, int yaw, const VECTOR& velocity, float spin);
bool QuestFindEventProp(unsigned handle, VECTOR& physicsPosition);
void QuestRemoveEventProp(unsigned handle);
