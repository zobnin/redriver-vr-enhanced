#include "driver2.h"
#include <string.h>
#include "map.h"
#include "system.h"
#include "spool.h"
#include "texture.h"
#include "mission.h"
#include "draw.h"
#include "camera.h"
#include "glaunch.h"
#include "players.h"
#include "main.h"

char *map_lump = NULL;
int initarea = 0;
int LoadedArea;

int current_region = 0;
int old_region = 0;

int current_cell_x = 0;
int current_cell_z = 0;

int num_regions;
int view_dist;
int pvs_square;
int pvs_square_sq;

int units_across_halved;
int units_down_halved;

int regions_across;
int regions_down;

PACKED_CELL_OBJECT** pcoplist;
CELL_OBJECT** coplist;

OUT_CELL_FILE_HEADER cell_header;

int cells_across = 1000;
int cells_down = 1000;

unsigned short* cell_ptrs;
PACKED_CELL_OBJECT* cell_objects;
int sizeof_cell_object_computed_values;
CELL_DATA* cells;
int num_straddlers;		// objects between regions

#define MAX_REGIONS 1024

// [D] [T]
void InitCellData(void)
{
	int loop;

	D_MALLOC_BEGIN();

	cell_ptrs = (ushort*)D_MALLOC(4096 * sizeof(short));

	// init cell pointers
	for (loop = 0; loop < 4096; loop++)
		cell_ptrs[loop] = 0xFF;

	// (mallocptr + 8192);
	cell_objects = (PACKED_CELL_OBJECT*)D_MALLOC((num_straddlers + cell_objects_add[4]) * sizeof(PACKED_CELL_OBJECT));
	cells = (CELL_DATA*)D_MALLOC(cell_slots_add[4] * sizeof(CELL_DATA));

	D_MALLOC_END();

	sizeof_cell_object_computed_values = (num_straddlers + cell_objects_add[4] + 7) / sizeof(PACKED_CELL_OBJECT);
}

// [D] [T]
void ProcessMapLump(char* lump_ptr, int lump_size)
{
	memcpy((u_char*)&cell_header, (u_char*)lump_ptr, sizeof(OUT_CELL_FILE_HEADER));

	cells_across = cell_header.cells_across;
	cells_down = cell_header.cells_down;
	num_regions = cell_header.num_regions;

	view_dist = PVS_CELL_COUNT / 2;
	pvs_square = PVS_CELL_COUNT;
	pvs_square_sq = PVS_CELL_COUNT * PVS_CELL_COUNT;

	units_across_halved = cells_across / 2 * MAP_CELL_SIZE;
	units_down_halved = cells_down / 2 * MAP_CELL_SIZE;

	regions_across = cells_across / MAP_REGION_SIZE;
	regions_down = cells_down / MAP_REGION_SIZE;

	lump_ptr += sizeof(OUT_CELL_FILE_HEADER);

	num_straddlers = *(int*)lump_ptr;

	InitCellData();
	memcpy((u_char*)cell_objects, (u_char*)lump_ptr + 4, num_straddlers * sizeof(PACKED_CELL_OBJECT));
}


// [D] [T]
int newPositionVisible(VECTOR *pos, char *pvs, int ccx, int ccz)
{
 	int dx; // $a2
 	int dz; // $a0
 	int cellx; // $v1
 	int cellz; // $v0

	dx = pos->vx + units_across_halved;
	dz = pos->vz + units_down_halved;

	cellx = (dx / MAP_CELL_SIZE) - ccx;
	cellz = (dz / MAP_CELL_SIZE) - ccz;

	cellx = MIN(MAX(cellx, -9), PVS_CELL_COUNT / 2);
	cellz = MIN(MAX(cellz, -9), PVS_CELL_COUNT / 2);

	if (ABS(cellx) <= view_dist && 
		ABS(cellz) <= view_dist)
	{
		return pvs[cellx + 10 + (cellz + 10) * pvs_square] != 0;
	}

	return 0;
}

// FIXME: move it somewhere else
extern int saved_leadcar_pos;

int region_x = 0;
int region_z = 0;

int current_barrel_region_xcell = 0;
int current_barrel_region_zcell = 0;

// [D] [T]
static void CheckUnpackNewRegions()
{
	if (saved_leadcar_pos)
		return;

	MapRegion neighbors[3];
	const int count = NearbyMapRegions(lead_car ? 13 : 18, neighbors);
	struct PendingRegion
	{
		MapRegion region;
		unsigned short sector;
	};
	PendingRegion pending[3];
	int pendingCount = 0;
	for (int i = 0; i < count; ++i)
	{
		const MapRegion region = neighbors[i];
		if (regions_unpacked[region.slot] == region.index || loading_region[region.slot] != -1)
			continue;

		ClearRegion(region.slot);
		const unsigned short offset = spoolinfo_offsets[region.index];
		if (offset == 0xffff)
		{
			regions_unpacked[region.slot] = region.index;
			continue;
		}

		const Spool* spool = (const Spool*)(RegionSpoolInfo + offset);
		if (old_region == -1 && spool->super_region != 0xff)
			initarea = spool->super_region;

		// Issue reads in disc order.
		int j = pendingCount++;
		while (j > 0 && spool->offset < pending[j - 1].sector)
		{
			pending[j] = pending[j - 1];
			--j;
		}
		pending[j] = {region, spool->offset};
	}

	for (int i = 0; i < pendingCount; ++i)
		UnpackRegion(pending[i].region.index, pending[i].region.slot);
}

// [D] [T]
void ControlMap(void)
{
	ControlMapAt(*MainPlayer.spoolXZ);
}

void ControlMapAt(const VECTOR& position)
{
	current_cell_x = (position.vx + units_across_halved) / MAP_CELL_SIZE;
	current_cell_z = (position.vz + units_down_halved) / MAP_CELL_SIZE;
	current_cell_x = MIN(MAX(current_cell_x, 0), cells_across - 1);
	current_cell_z = MIN(MAX(current_cell_z, 0), cells_down - 1);

	region_x = current_cell_x / MAP_REGION_SIZE;
	region_z = current_cell_z / MAP_REGION_SIZE;

	old_region = current_region;

	current_barrel_region_xcell = current_cell_x - region_x * MAP_REGION_SIZE;
	current_barrel_region_zcell = current_cell_z - region_z * MAP_REGION_SIZE;

	const MapRegion region = MapRegionAt(region_x, region_z);
	current_region = region.index;
	const int slot = region.slot;
	// A camera cut can land in a region that was never prefetched as a neighbour.
	if (regions_unpacked[slot] != current_region && loading_region[slot] == -1)
	{
		if (regions_unpacked[slot] != -1)
			ClearRegion(slot);
		UnpackRegion(current_region, slot);
	}
	
	CheckLoadAreaData(current_barrel_region_xcell, current_barrel_region_zcell);

	CheckUnpackNewRegions();

	current_cell_x = (camera_position.vx + units_across_halved) / MAP_CELL_SIZE;
	current_cell_z = (camera_position.vz + units_down_halved) / MAP_CELL_SIZE;

	StartSpooling();
}

// [D] [T]
void InitMap(void)
{
	int region_to_unpack;
	int barrel_region;
	int i;

	initarea = -1;
	LoadedArea = -1;
	current_region = -1;

	i = slotsused;

	while (i < 19)
	{
		int tpage = tpageslots[i];

		if (tpage != 0xff)
			tpageloaded[tpage] = 0;

		tpageslots[i] = 0xff;
		i++;
	}

	// load regions synchronously
	if (doSpooling)
	{
		regions_unpacked[0] = -1;
		regions_unpacked[1] = -1;
		regions_unpacked[2] = -1;
		regions_unpacked[3] = -1;

		ControlMap();
	}
	else
	{
		old_region = -1;

		if (multiplayerregions[1] == -1)
		{
			multiplayerregions[1] = multiplayerregions[0] + 1;
			multiplayerregions[2] = multiplayerregions[0] - (cells_across >> 5);
			multiplayerregions[3] = multiplayerregions[2] + 1;
		}

		for (i = 0; i < 4; i++)
		{
			region_to_unpack = multiplayerregions[i];

			if (spoolinfo_offsets[region_to_unpack] != 0xffff)
			{
				Spool* spoolptr = (Spool*)(RegionSpoolInfo + spoolinfo_offsets[region_to_unpack]);

				if (spoolptr->super_region != 0xff)
					initarea = spoolptr->super_region;

				barrel_region = (region_to_unpack % regions_across & 1U) +
								(region_to_unpack / regions_across & 1U) * 2;

				UnpackRegion(region_to_unpack, barrel_region);
			}
		}

		LoadInAreaTSets(initarea);
		LoadInAreaModels(initarea);

		current_cell_x = (camera_position.vx + units_across_halved) / MAP_CELL_SIZE;
		current_cell_z = (camera_position.vz + units_down_halved) / MAP_CELL_SIZE;

		StartSpooling();
	}
}

// [D] [T] [A]
void GetVisSetAtPosition(VECTOR *pos, char *tgt, int *ccx, int *ccz)
{
	int cx, cz;
	int rx, rz;
	int barrel_region_x, barrel_region_z;

	cx = (pos->vx + units_across_halved) / MAP_CELL_SIZE;
	cz = (pos->vz + units_down_halved) / MAP_CELL_SIZE;

	if (*ccx == cx && *ccz == cz)
	{
		return;
	}

	*ccx = cx;
	*ccz = cz;

	rx = cx / MAP_REGION_SIZE;
	rz = cz / MAP_REGION_SIZE;

	barrel_region_x = (rx & 1);
	barrel_region_z = (rz & 1);

	GetPVSRegionCell2(
		barrel_region_x + barrel_region_z * 2,
		rx + rz * regions_across,
		(cz - rz * MAP_REGION_SIZE) * MAP_REGION_SIZE + cx - rx * MAP_REGION_SIZE,
		tgt);
}

char* PVS_Buffers[4] = { 0 };
int pvsSize[4] = { 0, 0, 0, 0 };
unsigned char *PVSEncodeTable = NULL;

// [D] [T]
void PVSDecode(char *output, u_char *celldata, ushort sz, int havanaCorruptCellBodge)
{
	u_char* nybblearray;
	int pixelIndex;
	u_char* decodebuf;
	u_char* op;
	int i, j;
	int symIndex;
	int size;

	decodebuf = (u_char*)getScratchAddr(0);
	nybblearray = (u_char*)getScratchAddr(0) + pvs_square_sq;

	ClearMem((char*)decodebuf,pvs_square_sq);

	// decode byte-swapped array
	for (i = 0; i < sz; i++)
		((ushort*)nybblearray)[i] = M_SHRT_2(celldata[i], celldata[i] >> 4) & 0xf0f;

	pixelIndex = 0;
	symIndex = 0;
	i = 0;

	// decompress image
	while (i < sz * 2)
	{
		u_int ni;
		u_int sym;

		ni = nybblearray[i++];
		if (ni < 12)
		{
			symIndex = ni * 2;
		spod:
			sym = M_SHRT_2(PVSEncodeTable[symIndex], PVSEncodeTable[symIndex + 1]);
		}
		else
		{
			if (i == sz * 2)
				break;

			sym = (ni & 3) * 16 + nybblearray[i++];
			if (sym < 60)
			{
				symIndex = sym * 2 + 24;
				goto spod;
			}

			sym = ((sym & 3) * 16 + nybblearray[i]) * 16 + nybblearray[i + 1];
			i += 2;
		}

		pixelIndex += (sym >> 1);
		decodebuf[pixelIndex++] = 1;
		if ((sym & 1) != 0)
		{
			decodebuf[pixelIndex++] = 1;
		}
	}

	if (havanaCorruptCellBodge == 0) 
		decodebuf[pvs_square_sq-1] ^= 1;

	size = pvs_square - 2;
	op = (decodebuf - 1) + (size+1) * pvs_square;
	for (i = size; i >= 0; --i)
	{
		for (j = pvs_square; j > 0; --j, --op)
		{
			op[0] ^= op[pvs_square];
		}
	}

	size = pvs_square - 1;
	op = (decodebuf - 2) + (size+1) * pvs_square;
	for (i = size; i >= 0; --i, --op)
	{
		for (j = pvs_square - 2; j >= 0; --j, --op)
		{
			*op ^= op[1];
		}
	}

#if 0
	printf("=========================\n");
	for (i = 0; i < pvs_square; i++)
	{
		char line[64];
		memcpy(line, (char*)decodebuf + i * pvs_square, pvs_square);
		for (j = 0; j < pvs_square; j++)
		{
			if (line[j] == 0)
				line[j] = '.';
			else
				line[j] = 'O';
		}
		line[j] = 0;
		printf("%s\n", line);
	}
	printf("=========================\n");
#endif
	memcpy((u_char*)output, decodebuf, pvs_square_sq-1);	// 110*4
}


// [D] [T]
void GetPVSRegionCell2(int source_region, int region, int cell, char *output)
{
	int k;
	u_int havanaCorruptCellBodge;
	u_char *tbp;
	u_char *bp;
	ushort length;

	if (gDemoLevel)
	{
		// don't draw non-loaded regions
		for (k = 0; k < pvs_square_sq; k++)
			output[k] = 1;

		return;
	}

	if (regions_unpacked[source_region] == region && loading_region[source_region] == -1) 
	{
		bp = (u_char*)PVS_Buffers[source_region];
		PVSEncodeTable = (u_char *)(bp + 0x802);
		tbp = bp + cell * 2;

		length = M_SHRT_2(tbp[2], tbp[3]) - M_SHRT_2(tbp[0], tbp[1]);

		if (length != 0) 
		{
			havanaCorruptCellBodge = (regions_unpacked[source_region] == 158 && cell == 168);

			PVSDecode(output, bp + M_SHRT_2(tbp[0], tbp[1]), length, havanaCorruptCellBodge);
		}
		else 
		{
			for (k = 0; k < pvs_square_sq; k++)
				output[k] = 1;
		}
	}
	else 
	{
		// don't draw non-loaded regions
		for (k = 0; k < pvs_square_sq; k++)
			output[k] = 0;
	}
}





