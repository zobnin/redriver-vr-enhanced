#pragma once
// Site selection, road coordinates and vehicle ownership shared by street events.
#include "driver2.h"

namespace street_events {
enum class Event {
    chase,
    weaving,
    crossing,
    parking,
    delivery,
    spill,
    accident,
    taxi,
    parallelPark,
    breakdown,
    roadworks,
    alleyShootout,
    count
};
struct Road {
    int x, z, y, angle, halfWidth, lanes, id;
    VECTOR at(int side, int along) const;
};
extern unsigned tick;
unsigned next(unsigned bound);
int distance(int x, int z, int bx, int bz);
bool ground(int x, int z, int y, int& surface, int& height);
bool footpath(int surface);
bool roadAt(int x, int z, Road& road);
bool sidewalk(const Road& road, int sign, VECTOR& point, int along = 0);
bool clear(int x, int z, int y, int gap);
bool inRange(int x, int z, int y);
bool modernStreetEvents();
bool ambientCar(const CAR_DATA* car);
bool tooCloseAhead(int x, int z);
bool carSpace();
int parkCar(VECTOR pos, int yaw, int model);
int bodyModel(bool cargo);
void resumeTraffic(CAR_DATA& car, const Road& road);
void rejoinTraffic(CAR_DATA& car);
void beginTrafficStop(CAR_DATA& suspect, CAR_DATA& police);
bool trafficStopActive();
void walkOn(PEDESTRIAN* ped);
bool startIncident(Event kind, const Road& road, int side);
bool startAlleyShootout(int x, int z, int axis);
bool stepIncident();
void finishIncident();
void resetIncidents();
void collectAbandonedProps();
void forgetIncidentCar(CAR_DATA* car);
void swapIncidentCars(int first, int second);
void swapCarRef(CAR_DATA*& car, int first, int second);
bool driveIncidentCar(CAR_DATA* car);
bool incidentHazards(const CAR_DATA* car);
bool incidentCar(const CAR_DATA* car);
} // namespace street_events
