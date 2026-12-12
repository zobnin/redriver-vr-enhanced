#include "driver2.h"
#include "C/map.h"
#include <cstdio>
#include <initializer_list>

OUT_CELL_FILE_HEADER cell_header{};
int regions_across, regions_down, region_x, region_z;
int units_across_halved, units_down_halved;
int current_barrel_region_xcell, current_barrel_region_zcell;

static bool expect(int x, int z, int cellX, int cellZ, int margin, std::initializer_list<MapRegion> expected)
{
	region_x = x;
	region_z = z;
	current_barrel_region_xcell = cellX;
	current_barrel_region_zcell = cellZ;
	MapRegion neighbors[3];
	const int count = NearbyMapRegions(margin, neighbors);
	if (count == int(expected.size()))
	{
		int i = 0;
		for (MapRegion region : expected)
		{
			if (region.index != neighbors[i].index || region.slot != neighbors[i].slot)
				break;
			++i;
		}
		if (i == count)
			return true;
	}
	std::fprintf(stderr, "region (%d,%d), cell (%d,%d), margin %d: got", x, z, cellX, cellZ, margin);
	for (int i = 0; i < count; ++i)
		std::fprintf(stderr, " [region %d, slot %d]", neighbors[i].index, neighbors[i].slot);
	std::fputc('\n', stderr);
	return false;
}

int main()
{
	cell_header.region_size = 32;
	regions_across = 3;
	regions_down = 2;
	bool ok = expect(0, 0, 31, 31, 9, {{1, 1}, {3, 2}, {4, 3}});
	ok &= expect(2, 1, 0, 0, 9, {{4, 3}, {2, 0}, {1, 1}});
	ok &= expect(2, 1, 31, 31, 9, {});
	ok &= expect(2, 0, 31, 31, 9, {{5, 2}});
	ok &= expect(0, 1, 0, 0, 9, {{0, 0}});
	ok &= expect(1, 0, 9, 23, 9, {});
	ok &= expect(1, 0, 8, 24, 9, {{0, 0}, {4, 3}, {3, 2}});
	ok &= expect(1, 0, 13, 19, 13, {});
	ok &= expect(1, 0, 12, 20, 13, {{0, 0}, {4, 3}, {3, 2}});
	ok &= expect(1, 1, 16, 16, 18, {{3, 2}, {1, 1}, {0, 0}});
	ok &= expect(0, 0, 16, 16, 18, {});

	// A Driver 1 player in cell 17 can have live cars on both sides of
	// the current region. The west and east roads share a buffer slot.
	cell_header.cell_size = 2048;
	const int playerX = 65536 + 17 * 2048 + 1024;
	const auto west = RoadMapRegionAt(playerX - 39188 - 512, 0);
	const auto east = RoadMapRegionAt(playerX + 39188 - 512, 0);
	ok &= west.index == 0 && east.index == 2 && west.slot == east.slot;
	ok &= RoadMapRegionAt(-1, 0).index == -1 && RoadMapRegionAt(3 * 65536, 0).index == -1;
	units_across_halved = units_down_halved = 65536;
	ok &= RoadMapRegionAt(0, -1).index == 1 && RoadMapRegionAt(0, 0).index == 4;

	// The neighbour stride and the high-edge threshold both come from the map header.
	cell_header.region_size = 64;
	ok &= expect(1, 0, 40, 55, 9, {});
	ok &= expect(1, 0, 56, 56, 9, {{2, 0}, {4, 3}, {5, 2}});
	regions_across = regions_down = 1;
	ok &= expect(0, 0, 0, 63, 18, {});
	return ok ? 0 : 1;
}
