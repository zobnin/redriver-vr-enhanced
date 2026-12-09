#include "driver2.h"
#include "bcoll3d.h"
#include "mission.h"
#include "driver1/runtime/vehicle_physics.h"

// [D] [T]
static int PointFaceCheck(const MATRIX& matrix, const OrientedBox& box, const OrientedBox& other, int i, TestResult *least, int nSign)
{
	int partialDepth, depth;
	const SVECTOR_NOPAD* radii;
	int k;

	VECTOR normal;
	VECTOR diff;
	VECTOR point;

	point.vx = other.location.vx;
	point.vy = other.location.vy;
	point.vz = other.location.vz;

	normal.vx = matrix.m[0][i];
	normal.vy = matrix.m[1][i];
	normal.vz = matrix.m[2][i];

	diff.vx = point.vx - box.location.vx;
	diff.vy = point.vy - box.location.vy;
	diff.vz = point.vz - box.location.vz;

	depth = FIXEDH(diff.vx * normal.vx + diff.vy * normal.vy + diff.vz * normal.vz);

	if (depth < 0)
	{
		normal.vx = -normal.vx;
		normal.vy = -normal.vy;
		normal.vz = -normal.vz;
	}
	else
	{
		depth = -depth;
	}

	radii = other.radii;
	depth += box.length[i];

	for (k = 0; k < 3; k++)
	{
		diff.vx = radii[k].vx;
		diff.vy = radii[k].vy;
		diff.vz = radii[k].vz;

		partialDepth = FIXEDH(diff.vx * normal.vx + diff.vy * normal.vy + diff.vz * normal.vz);

		if (partialDepth < 0)
		{
			partialDepth = -partialDepth;
		}
		else
		{
			diff.vx = -diff.vx;
			diff.vy = -diff.vy;
			diff.vz = -diff.vz;
		}

		point.vx += diff.vx;
		point.vy += diff.vy;
		point.vz += diff.vz;

		depth += partialDepth;
	}

	if (depth < least->depth)
	{
		least->depth = depth;

		if (depth >= 0)
		{
			least->location.vx = point.vx;
			least->location.vy = point.vy;
			least->location.vz = point.vz;

			if (nSign < 0)
			{
				normal.vx = -normal.vx;
				normal.vy = -normal.vy;
				normal.vz = -normal.vz;
			}

			least->normal.vx = normal.vx;
			least->normal.vy = normal.vy;
			least->normal.vz = normal.vz;
		}

		return depth;
	}

	return least->depth;
}

// [D] [T]
static int collided3d(const CAR_DATA& a, const CAR_DATA& b, const OrientedBox& boxA, const OrientedBox& boxB, TestResult *least)
{
	int i;
	
	least->depth = 0x40000000;

	// check up-down first
	if (PointFaceCheck(a.hd.where, boxA, boxB, 1, least, 1) >= 0 &&
		PointFaceCheck(b.hd.where, boxB, boxA, 1, least, -1) >= 0)
	{
		least->depth = 0x40000000;
		
		i = 0;

		// check sides
		while (PointFaceCheck(a.hd.where, boxA, boxB, i, least, 1) >= 0)
		{
			if (PointFaceCheck(b.hd.where, boxB, boxA, i, least, -1) >= 0)
			{
				i += 2;

				if (i <= 2)
					continue;
				
				return 1;
			}
		}
	}

	return 0;
}

// [D] [T]
int CarCarCollision3(CAR_DATA *c0, CAR_DATA *c1, int *depth, VECTOR *where, VECTOR *normal)
{
	int res;
	TestResult tr;

	if (IsDriver1City(GameLevel))
		res = collided3d(*c0, *c1, Driver1::collisionBox(*c0, *c1), Driver1::collisionBox(*c1, *c0), &tr);
	else
		res = collided3d(*c0, *c1, c0->hd.oBox, c1->hd.oBox, &tr);

	if (res)
	{
		*depth = tr.depth;
		
		where->vx = tr.location.vx;
		where->vy = tr.location.vy;
		where->vz = tr.location.vz;
		
		normal->vx = tr.normal.vx;
		normal->vy = tr.normal.vy;
		normal->vz = tr.normal.vz;
	}

	return res;
}





