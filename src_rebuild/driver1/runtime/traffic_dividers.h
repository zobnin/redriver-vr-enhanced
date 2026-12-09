#pragma once
#include <vector>

namespace Driver1 {
// Model indices in the retail city packs. The LA copy has no model name.
inline int dividerPostModel(int city) {
    return city == CITY_LA ? 536 : city == CITY_FRISCO ? 330 : -1;
}
void applyTrafficDividers(const std::vector<VECTOR_NOPAD>& posts, DRIVER2_STRAIGHT* roads, int count);
int openTrafficLane(const DRIVER2_STRAIGHT& road, int preferred, bool reverse);
}
