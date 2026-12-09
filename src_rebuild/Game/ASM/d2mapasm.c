#include "driver2.h"
#include "d2mapasm.h"
#include "C/map.h"
#include "C/dr2roads.h"

extern int sdLevel;
extern short* RoadMapDataRegions[4];

extern short* sdGetBSP(sdNode* node, XYPAIR* pos);

// [D] [T]
sdPlane* sdGetCell_alpha16(VECTOR* pos)
{
	sdPlane* plane;
	int iVar1;
	short* BSPSurface;
	XYPAIR cellPos;
	XYPAIR cell;
	short* surface;
	short* buffer;
	int nextLevel;

	cellPos.x = pos->vx - 512;
	cellPos.y = pos->vz - 512;

	cell.x = cellPos.x & 1023;
	cell.y = cellPos.y & 1023;

	buffer = RoadMapDataRegions[RoadMapBufferSlot(cellPos.x, cellPos.y)];

	plane = NULL;

	if (*buffer == 2)
	{
		sdPlane* planeData = (sdPlane*)((char*)buffer + buffer[1]);
		short* bspData = (short*)((char*)buffer + buffer[2]);
		sdNode* nodeData = (sdNode*)((char*)buffer + buffer[3]);

		surface = &buffer[(cellPos.x >> 10 & 63) +
						  (cellPos.y >> 10 & 63) * 64 + 4];

		// initial surface
		if (*surface == -1)
			return GetSeaPlane();

		// check surface has overlapping planes flag (aka multiple levels)
		if (*surface & 0x8000)
		{
			surface = &bspData[*surface & 0x1fff];
			do {
				if (-256 - pos->vy > *surface)
				{
					surface += 2;
					sdLevel++;
				}
				else
					break;
			} while (*surface != -0x8000); // end flag

			surface += 1;
		}

		// iterate surfaces if BSP
		do {
			nextLevel = 0;

			// check if it's has BSP properties
			// basically it determines surface bounds
			if (*surface & 0x4000)
			{
				// get closest surface by BSP lookup
				BSPSurface = sdGetBSP(&nodeData[*surface & 0x1fff], &cell);		// 0x3fff in final

				if (*BSPSurface == 0x7fff)
				{
					sdLevel++;
					nextLevel = 1;
					BSPSurface = surface + 2; // get to the next node
				}

				surface = BSPSurface;
			}
		} while (nextLevel);

		plane = &planeData[*surface];
	}

	return plane;
}
