#pragma once

namespace Driver1 {
OrientedBox collisionBox(const CAR_DATA& car, const CAR_DATA& other);
void applyCarImpact(RigidBodyState& delta, const CAR_DATA& car, const CAR_DATA& other, const int* lever,
                    const int* normal, int strike, int sign);
int findSurface(VECTOR* position, int* normal, VECTOR* contact, sdPlane** plane);
bool resolveBodyContacts(CAR_DATA& car, const int* velocity, const int* angularVelocity);
void applyParkingFriction(CAR_DATA& car, int grip);
unsigned stoppingPad(int wheelSpeed);
int padThrust(const CAR_DATA& car, unsigned pad, const CAR_DATA* chaseTarget);
} // namespace Driver1
