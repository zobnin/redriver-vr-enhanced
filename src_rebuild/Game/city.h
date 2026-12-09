#pragma once

enum {
    CITY_MIAMI = 4, CITY_FRISCO, CITY_LA, CITY_NEWYORK, CITY_NEWCASTLE, CITY_TRAIN, CITY_GARAGE, CITY_COUNT,
    DRIVER1_RIDE_MISSION = 900
};

static inline int IsDriver1City(int city) { return city >= CITY_MIAMI && city < CITY_COUNT; }
// Los Angeles has a single night setting for every PS1 scenario, including free rides.
static inline int Driver1NightOnlyCity(int city) { return city == CITY_LA; }
// Driver 1 keeps its native world coordinates. Convert lengths originating in Driver 2 only.
static inline int Driver1Length(int length) { return length * 375 / 256; }
static inline int CityLength(int city, int length) { return IsDriver1City(city) ? Driver1Length(length) : length; }
static inline int CityUnitsPerMetre(int city) { return IsDriver1City(city) ? 375 : 256; }
enum { DRIVER1_WHEEL_REST = 20, DRIVER2_WHEEL_REST = 14 };
static inline int WheelRestCompression(int city) { return IsDriver1City(city) ? DRIVER1_WHEEL_REST : DRIVER2_WHEEL_REST; }
static inline int CityAssetSet(int city) { return IsDriver1City(city) ? 0 : city; }
static inline int IsDriver1RideMission(int mission) { return (unsigned)mission - DRIVER1_RIDE_MISSION < 2 * (CITY_COUNT - CITY_MIAMI); }
static inline int Driver1RideMission(int city) { return DRIVER1_RIDE_MISSION + 2 * (city - CITY_MIAMI); }
