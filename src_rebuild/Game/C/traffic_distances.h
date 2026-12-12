#pragma once
#include "city.h"
#include "dr2math.h"
#include <stdint.h>

// Gameplay and rendering must use the same distances in the city's world units.
struct TrafficDistances
{
	int city;
	bool busy;

	int metre() const { return CityUnitsPerMetre(city); }
	int carRange() const
	{
		// The original Driver 1 retires cars at 27 road cells. Busy streets adds 1/12.
		if (IsDriver1City(city)) return (27 * 1500) * (busy ? 13 : 12) / 12;
		return busy ? 26000 : 24000;
	}
	bool inCarRange(int64_t dx, int64_t dz) const
	{
		const int64_t radius = carRange();
		return dx * dx + dz * dz <= radius * radius;
	}
	int carOffset(int trig) const
	{
		// Driver 1's 19-cell ring grows by the same 11/8 as Driver 2's.
		// Only Driver 2 rounds each coordinate to whole 2048-unit cells.
		const int multiplier = busy ? 11 : 8;
		if (IsDriver1City(city))
		{
			const int radius = (19 * 1500 * multiplier + 4) / 8;
			return FIXEDH(trig * radius);
		}
		return FIXEDH(trig * multiplier) * 2048;
	}
	int pedestrianRange() const { return CityLength(city, busy ? 24576 : 20496); }
	int pedestrianStep(int step) const { return CityLength(city, step); }
	int backgroundStartMetres() const { return IsDriver1City(city) ? carRange() / metre() : 100; }
};

struct _CAR_DATA;
TrafficDistances CurrentTrafficDistances();
TrafficDistances CarTrafficDistances(const _CAR_DATA& car);
bool HasScriptedTrafficLifetime(int carId);
