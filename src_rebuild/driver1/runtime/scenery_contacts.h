#pragma once

struct WallContact;

namespace Driver1 {
void resolveWalls(CAR_DATA& car, WallContact* walls, int count);
void positionSceneryBox(BUILDING_BOX& box, const CAR_DATA& car, const CELL_OBJECT& object,
                        const COLLISION_PACKET& packet, int offsetX, int offsetZ);
} // namespace Driver1
