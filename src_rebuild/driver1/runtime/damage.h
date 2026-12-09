#pragma once

namespace Driver1 {
int scaleDamage(const CAR_DATA& car, int damage);
bool damageFromCar(CAR_DATA& car, const int* lever, int impact, const CAR_DATA& other);
bool damageFromWall(CAR_DATA& car, const CDATA2D& box, const CRET2D& contact, int impact);
}
