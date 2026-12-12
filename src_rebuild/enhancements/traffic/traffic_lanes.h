#pragma once
#include "C/traffic_distances.h"

// Both kinds of background driver use immutable road and facade data.
namespace quest_traffic {
float separation(const VECTOR_NOPAD& a, const VECTOR_NOPAD& b);
unsigned hash(unsigned value);
VECTOR_NOPAD laneEnd(const DRIVER2_STRAIGHT& road, int lane, bool high);
bool usable(const DRIVER2_STRAIGHT& road, int lane, bool reverse);
bool hidden(const VECTOR_NOPAD& eye, const VECTOR_NOPAD& car, int heading);

bool crossingUsesJunction(int junction, int fromTick, int toTick);
bool avenueUsesJunction(int junction, int fromTick, int toTick);
void buildAvenues();
void clearAvenueCars();
int stepAvenues(const VECTOR_NOPAD& eye, int vx, int vz, int now, int available, bool haveCrossings);
void drawAvenues(const VECTOR_NOPAD& eye, float tick);
} // namespace quest_traffic
