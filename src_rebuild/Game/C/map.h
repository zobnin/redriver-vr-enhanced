#ifndef MAP_H
#define MAP_H

#define PVS_CELL_COUNT		21		// cells. Do not modify


extern OUT_CELL_FILE_HEADER cell_header;

// universal definition

// size in cells
#define MAP_REGION_SIZE			cell_header.region_size

// cell size
#define MAP_CELL_SIZE			cell_header.cell_size


extern int cells_across; // offset 0xAA67C
extern int cells_down; // offset 0xAA680

extern int current_region;
extern int old_region;

extern int LoadedArea;
extern int initarea;

extern char *map_lump;
extern PACKED_CELL_OBJECT** pcoplist;
extern CELL_OBJECT** coplist;
extern unsigned short *cell_ptrs;
extern PACKED_CELL_OBJECT* cell_objects;
extern int sizeof_cell_object_computed_values;
extern CELL_DATA* cells;
extern int num_straddlers;

extern int current_cell_x;
extern int current_cell_z;

extern int region_x;
extern int region_z;

extern int current_barrel_region_xcell;
extern int current_barrel_region_zcell;

extern char* PVS_Buffers[4];
extern int pvsSize[4];

extern int num_regions;
extern int view_dist;
extern int pvs_square;
extern int pvs_square_sq;

extern int units_across_halved;
extern int units_down_halved;

extern int regions_across;
extern int regions_down;

struct MapRegion
{
	int index;
	int slot; // One of four streaming buffers, selected by the region coordinates.
};

inline MapRegion MapRegionAt(int x, int z)
{
	return {x + z * regions_across, (x & 1) + (z & 1) * 2};
}

// Road cells use world coordinates offset by half a cell from the scenery grid.
inline int RoadMapBufferSlot(int x, int z)
{
	const int column = ((x >> 16) & 1) ^ ((regions_across / 2) & 1);
	const int row = ((z >> 15) & 2) ^ (regions_down & 2);
	return column | row;
}

// x and z are already relative to the road grid (world coordinates minus 512).
inline MapRegion RoadMapRegionAt(int x, int z)
{
	const int size = MAP_REGION_SIZE * MAP_CELL_SIZE;
	x += units_across_halved;
	z += units_down_halved;
	if (size <= 0 || x < 0 || z < 0 || x / size >= regions_across || z / size >= regions_down)
		return {-1, -1};
	return MapRegionAt(x / size, z / size);
}

inline int NearbyMapRegions(int margin, MapRegion (&neighbors)[3])
{
	const auto direction = [margin](int cell, int region, int count) {
		// The normal prefetch margins overlap. The original game tries the lower side first.
		if (cell < margin)
			return region > 0 ? -1 : 0;
		return cell > MAP_REGION_SIZE - margin && region + 1 < count ? 1 : 0;
	};

	const int dx = direction(current_barrel_region_xcell, region_x, regions_across);
	const int dz = direction(current_barrel_region_zcell, region_z, regions_down);
	int count = 0;
	if (dx) neighbors[count++] = MapRegionAt(region_x + dx, region_z);
	if (dz) neighbors[count++] = MapRegionAt(region_x, region_z + dz);
	if (dx && dz) neighbors[count++] = MapRegionAt(region_x + dx, region_z + dz);
	return count;
}

extern void InitMap(); // 0x0005CD80

extern void ProcessMapLump(char* lump_ptr, int lump_size); // 0x00040608

extern int newPositionVisible(VECTOR *pos, char *pvs, int ccx, int ccz); // 0x0005D61C

extern void ControlMap(); // 0x0005CC00
extern void ControlMapAt(const VECTOR& position);
extern void GetVisSetAtPosition(VECTOR *pos, char *tgt, int *ccx, int *ccz); // 0x0005D6E4
extern void GetPVSRegionCell2(int source_region, int region, int cell, char *output); // 0x0005D224


#endif
