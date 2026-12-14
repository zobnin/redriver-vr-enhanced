#pragma once

namespace CabinTest {
// Debug-only free ride. The normal level IDs and saved rides never use this map.
constexpr int city = 0;
constexpr int bays = 6;
bool active();
int startBay();
void prepare();
void parkCars();
void drawMarkings();
}
