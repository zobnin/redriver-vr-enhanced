#include "driver2.h"
#include "denting.h"
#include "driver1/runtime/chassis.h"
#include "system.h"
#include "mission.h"
#include "cars.h"
#include "convert.h"
#include "pause.h"
#include "camera.h"
#include "draw.h"
#include "dr2roads.h"
#include "debris.h"
#include "players.h"
#include "main.h"
#ifdef REDRIVER2_ENHANCED
#include "scenery.h"
#include "settings.h"
#include <cmath>
#include <utility>
#endif

#if USE_PC_FILESYSTEM
extern int gContentOverride;

// [A] loads car model from file
char* LoadCustomCarDentingFromFile(char* dest, int modelNumber)
{
	char* mem;
	char filename[64];

	sprintf(filename, "LEVELS\\%s\\CARMODEL_%d.DEN", LevelNames[GameLevel], modelNumber);
	if (FileExists(filename))
	{
		mem = dest ? dest : ((char*)_other_buffer + modelNumber * 4096);

		// get model from file
		Loadfile(filename, mem);
		return mem;
	}

	return NULL;
}
#endif

char* DentingFiles[] =
{
	"LEVELS\\CHICAGO.DEN",
	"LEVELS\\HAVANA.DEN",
	"LEVELS\\VEGAS.DEN",
	"LEVELS\\RIO.DEN",
};

// DO NOT CHANGE THIS!
#define NUM_DAMAGE_ZONES			6
#define MAX_FILE_DAMAGE_ZONE_VERTS	50
#define MAX_FILE_DAMAGE_ZONE_POLYS	70
#define MAX_FILE_DAMAGE_LEVELS		256

u_char gCarDamageZoneVerts[MAX_CAR_RESIDENT_MODELS][NUM_DAMAGE_ZONES][MAX_DAMAGE_ZONE_VERTS];
u_char gHDCarDamageZonePolys[MAX_CAR_RESIDENT_MODELS][NUM_DAMAGE_ZONES][MAX_DAMAGE_ZONE_POLYS];
u_char gHDCarDamageLevels[MAX_CAR_RESIDENT_MODELS][MAX_DAMAGE_LEVELS];	// the damage level (texture) count for polygons

// [D] [T]
void InitialiseDenting(void)
{
	if (!IsDriver1City(GameLevel))
		LoadDenting(GameLevel);
	InitHubcap();
}

#ifdef REDRIVER2_ENHANCED
// Impact dents (ported from Redriver ReExtended): a hit pushes the body in around the
// point of contact, on top of the zone damage that DentCar blends from the crushed
// model. They are cosmetic only: damage zones, the damage bar and the handling keep
// the original rules, so replays and mission results are unchanged.
// Hit points are in model space (x right, y down, z towards the rear; the physics
// axes are negated), measured from the centre of the body mesh.
namespace {
SVECTOR dentOffset[MAX_CARS][MAX_DENTING_VERTS];
bool dentDirty[MAX_CARS];

constexpr int MIN_DENT_VALUE = 250;     // a weaker hit leaves no dent
constexpr int DEPTH_DIVISOR = 24;       // (damage value - minimum) / this = dent depth of a Driver 2 sized car
constexpr int MAX_DEPTH = 85;
constexpr int MIN_RADIUS = 90;
constexpr int MAX_TOTAL = 110;          // no vertex moves farther than this in all dents together
constexpr float FRONT_STRETCH = 1.6f;   // front and rear dents reach this much farther along the car
constexpr float SIDE_STRETCH = 2.0f;    // side dents reach from wheel arch to wheel arch
constexpr int CABIN_PERCENT = 35;       // part of a dent that reaches the cabin: the driver's space stays whole
constexpr float SIDE_BEND = 0.5f;       // a side hit swings the ends of the car this much of the depth towards the hit
constexpr int ROOF_SAG = 30;            // percent of the depth the roof beside a side hit sinks
constexpr int CRINKLE = 15;             // percent of random variation between neighbouring vertices
}

static bool ImpactDentsActive()
{
	return EnhancementEnabled(Enhancement::impactDents);
}

static void ImpactDent(CAR_DATA* cp, int hx, int hy, int hz, int value)
{
	if (!ImpactDentsActive() || value <= 0 || unsigned(cp->id) >= MAX_CARS || unsigned(cp->ap.model) >= MAX_CAR_RESIDENT_MODELS)
		return;

	// god mode keeps the player's car whole
	if (gInvincibleCar && cp->controlType == CONTROL_TYPE_PLAYER)
		return;

	MODEL* model = gCarCleanModelPtr[cp->ap.model];
	const CAR_COSMETICS* cos = cp->ap.carCos;
	if (!model || !cos || model->num_vertices <= 0 || model->num_vertices > MAX_DENTING_VERTS || cos->colBox.vz <= 0)
		return;

	const SVECTOR* clean = GET_MODEL_DATA(SVECTOR, model, vertices);
	SVECTOR* off = dentOffset[cp->id];

	// sizes are for a Driver 2 car (half length 375); longer cars dent over a larger area
	const int scale = cos->colBox.vz * 4096 / 375;
	int depth = MIN(MAX(value - MIN_DENT_VALUE, 0) / DEPTH_DIVISOR, MAX_DEPTH) * scale >> 12;
	const int radius = MAX(1, (MIN_RADIUS + value / 16) * scale >> 12);
	const int maxTotal = MAX_TOTAL * scale >> 12;

	// inwards: from the hit towards the middle of the car, mostly horizontal
	int dirX = cos->cog.vx - hx;
	int dirY = (cos->cog.vy - hy) / 3;
	int dirZ = cos->cog.vz - hz;
	int len = SquareRoot0(dirX * dirX + dirY * dirY + dirZ * dirZ);

	if (len < 1 || depth < 1)
		return;

	dirX = dirX * 4096 / len;
	dirY = dirY * 4096 / len;
	dirZ = dirZ * 4096 / len;

	int minY = 32767, maxY = -32767;
	for (int vi = 0; vi < model->num_vertices; vi++)
	{
		minY = MIN(minY, clean[vi].vy);
		maxY = MAX(maxY, clean[vi].vy);
	}

	const int beltLine = minY + (maxY - minY) * 55 / 100;	// y is down: above this line lies the cabin
	int roofLine = -32767;

	// a hit on the front or the rear crumples back to the wheel arch and stays on its side;
	// a hit on the side pushes the doors straight in and presses the roof beside it down
	const bool frontRear = ABS(hz - cos->cog.vz) > cos->colBox.vz * 6 / 10;
	float zStretch, xStretch;

	if (frontRear)
	{
		zStretch = FRONT_STRETCH;
		xStretch = 0.75f;
	}
	else
	{
		zStretch = SIDE_STRETCH;
		xStretch = 1.0f;
		dirX = dirX < 0 ? -4096 : 4096;
		dirY = 0;
		dirZ = 0;
		depth = depth * 14 / 10;
		roofLine = minY + (maxY - minY) * 35 / 100;
	}

	for (int vi = 0; vi < model->num_vertices; vi++)
	{
		const int px = clean[vi].vx + off[vi].vx;
		const int py = clean[vi].vy + off[vi].vy;
		const int pz = clean[vi].vz + off[vi].vz;
		const float nx = (px - hx) / (radius * xStretch), ny = (py - hy) / (radius * 1.2f), nz = (pz - hz) / (radius * zStretch);
		const float n2 = nx * nx + ny * ny + nz * nz;
		int sag = 0;

		if (!frontRear)
		{
			// banana shape: the ends of the car lean towards the hit while the middle gives in
			float ez = (ABS(pz - cos->cog.vz) - cos->colBox.vz * 0.4f) / (cos->colBox.vz * 0.6f);

			if (ez > 0.0f)
			{
				ez = MIN(ez, 1.0f);
				off[vi].vx -= (int)(depth * SIDE_BEND * ez * ez) * (dirX < 0 ? -1 : 1);
				off[vi].vx = MAX(-maxTotal, MIN(maxTotal, off[vi].vx));
			}
		}

		if (py < roofLine)
		{
			const float rx = (px - hx) / (radius * 1.5f), rz = (pz - hz) / (radius * zStretch * 1.2f);
			const float r2 = rx * rx + rz * rz;

			if (r2 < 1.0f)
			{
				const int t = (int)((1.0f - sqrtf(r2)) * 4096);
				sag = (depth * ROOF_SAG / 100 * (t * t >> 12) >> 12) * CABIN_PERCENT / 100;
			}
		}

		if (n2 >= 1.0f)
		{
			off[vi].vy += sag;	// only the roof moves
			continue;
		}

		const int t = (int)((1.0f - sqrtf(n2)) * 4096);
		int w = t * t >> 12;

		// the middle of the body resists front and rear hits
		if (frontRear)
		{
			const int middle = SquareRoot0((px - cos->cog.vx) * (px - cos->cog.vx) + (pz - cos->cog.vz) * (pz - cos->cog.vz));
			w = w * MIN(4096, middle * 4096 / (cos->colBox.vz / 2 + 1)) >> 12;
		}

		if (py < beltLine && ABS(pz - cos->cog.vz) < cos->colBox.vz * 6 / 10)
			w = w * CABIN_PERCENT / 100;

		w = w * (4096 + RSIN(vi * 977 + hx * 3 + hz * 7) * CRINKLE / 100) >> 12;
		const int push = depth * w >> 12;

		int ox = off[vi].vx + (dirX * push >> 12);
		int oy = off[vi].vy + (dirY * push >> 12) + sag;
		int oz = off[vi].vz + (dirZ * push >> 12);

		len = SquareRoot0(ox * ox + oy * oy + oz * oz);

		if (len > maxTotal)
		{
			ox = ox * maxTotal / len;
			oy = oy * maxTotal / len;
			oz = oz * maxTotal / len;
		}

		off[vi].vx = ox;
		off[vi].vy = oy;
		off[vi].vz = oz;
	}

	dentDirty[cp->id] = true;
	cp->ap.needsDenting = 1;
}

void ImpactDentFromLever(CAR_DATA* cp, const int* lever, int value)
{
	// The lever runs from the centre of mass to the contact in world space; back to
	// model space with the car matrix (whose model axes are negated) and the cog.
	const auto& m = cp->hd.where.m;
	const int lx = FIXEDH(m[0][0] * lever[0] + m[1][0] * lever[1] + m[2][0] * lever[2]);
	const int ly = FIXEDH(m[0][1] * lever[0] + m[1][1] * lever[1] + m[2][1] * lever[2]);
	const int lz = FIXEDH(m[0][2] * lever[0] + m[1][2] * lever[1] + m[2][2] * lever[2]);
	const SVECTOR& cog = cp->ap.carCos->cog;

	ImpactDent(cp, cog.vx - lx, cog.vy + ly, cog.vz - lz, value);
}

void ImpactDentFromSide(CAR_DATA* cp, int nose, int door, int value)
{
	ImpactDent(cp, -door, cp->ap.carCos->cog.vy, -nose, value);
}

void ResetImpactDents(int carId)
{
	if (unsigned(carId) < MAX_CARS && dentDirty[carId])
	{
		memset(dentOffset[carId], 0, sizeof(dentOffset[carId]));
		dentDirty[carId] = false;
	}
}

void SwapImpactDents(int a, int b)
{
	if (unsigned(a) >= MAX_CARS || unsigned(b) >= MAX_CARS || a == b)
		return;
	std::swap(dentOffset[a], dentOffset[b]);
	std::swap(dentDirty[a], dentDirty[b]);
}

// Called after the zone damage has been rebuilt in gTempCarVertDump from the clean
// and crushed models: weaken that blend to 3/5 and add the dents of this car.
void ApplyImpactDents(CAR_DATA* cp, MODEL* clean)
{
	const MODEL* crushed = unsigned(cp->ap.model) < MAX_CAR_RESIDENT_MODELS ? gCarDamModelPtr[cp->ap.model] : NULL;
	if (!ImpactDentsActive() || !clean || !crushed || crushed->num_vertices != clean->num_vertices ||
	    clean->num_vertices > MAX_DENTING_VERTS || unsigned(cp->id) >= MAX_CARS)
		return;

	const SVECTOR* source = GET_MODEL_DATA(SVECTOR, clean, vertices);
	const SVECTOR* off = dentOffset[cp->id];
	const bool dented = dentDirty[cp->id];
	SVECTOR* dest = gTempCarVertDump[cp->id];

	for (int i = 0; i < clean->num_vertices; i++)
	{
		dest[i].vx = source[i].vx + (dest[i].vx - source[i].vx) * 3 / 5 + (dented ? off[i].vx : 0);
		dest[i].vy = source[i].vy + (dest[i].vy - source[i].vy) * 3 / 5 + (dented ? off[i].vy : 0);
		dest[i].vz = source[i].vz + (dest[i].vz - source[i].vz) * 3 / 5 + (dented ? off[i].vz : 0);
	}
}
#endif

// [D] [T]
void DentCar(CAR_DATA *cp)
{
	int Zone;
	int Damage;
	int MaxDamage;
	DENTUVS *dentptr;
	SVECTOR *CleanVertPtr;
	int VertNo;
	unsigned char *DamPtr;
	SVECTOR *DamVertPtr;
	MODEL *pCleanModel;
	int model;
	int Poly;

	short tempDamage[256];
	memset((u_char*)tempDamage, 0, sizeof(tempDamage));

	MaxDamage = 0;
	model = cp->ap.model;
	cp->lowDetail = -1;
	cp->ap.qy = 0;
	cp->ap.qw = 0;

	if (IsDriver1City(GameLevel))
	{
		Driver1::dentCar(cp);
#ifdef REDRIVER2_ENHANCED
		ApplyImpactDents(cp, gCarCleanModelPtr[model]);
#endif
		return;
	}

	pCleanModel = gCarCleanModelPtr[model];

	// collect vertices from zones
	if (pCleanModel != NULL) 
	{
		for (VertNo = 0; VertNo < pCleanModel->num_vertices; VertNo++)
			tempDamage[VertNo] = 0;

		for (Zone = 0; Zone < NUM_DAMAGE_ZONES; Zone++)
		{
			Damage = cp->ap.damage[Zone];

			if (Damage > MaxDamage)
				MaxDamage = Damage;

			DamPtr = gCarDamageZoneVerts[cp->ap.model][Zone];

			for (VertNo = 0; VertNo < MAX_DAMAGE_ZONE_VERTS && *DamPtr != 0xFF; VertNo++, DamPtr++)
			{
				if (tempDamage[*DamPtr] == 0)
					tempDamage[*DamPtr] += Damage;
				else 
					tempDamage[*DamPtr] += Damage / 2;
			}
		} 
	}

	// update vertices positon
	if (gCarCleanModelPtr[model] != NULL && gCarDamModelPtr[model] != NULL) 
	{
		DamVertPtr = GET_MODEL_DATA(SVECTOR, gCarDamModelPtr[model], vertices);
		CleanVertPtr = GET_MODEL_DATA(SVECTOR, gCarCleanModelPtr[model], vertices);

		for (VertNo = 0; VertNo < pCleanModel->num_vertices; VertNo++, DamVertPtr++, CleanVertPtr++)
		{
			gTempCarVertDump[cp->id][VertNo].vx = CleanVertPtr->vx + FIXEDH((DamVertPtr->vx - CleanVertPtr->vx) * tempDamage[VertNo] / 2);
			gTempCarVertDump[cp->id][VertNo].vy = CleanVertPtr->vy + FIXEDH((DamVertPtr->vy - CleanVertPtr->vy) * tempDamage[VertNo] / 2);
			gTempCarVertDump[cp->id][VertNo].vz = CleanVertPtr->vz + FIXEDH((DamVertPtr->vz - CleanVertPtr->vz) * tempDamage[VertNo] / 2);
		}

#ifdef REDRIVER2_ENHANCED
		ApplyImpactDents(cp, pCleanModel);
#endif
	}

	// update polygon UVs
	if (pCleanModel != NULL) 
	{
		dentptr = gTempHDCarUVDump[cp->id];

		// reset UV coordinates
		
		for (Poly = 0; Poly < pCleanModel->num_polys; Poly++)
		{
			dentptr->u3 = 0;
			dentptr++;
		}

		for(Zone = 0; Zone < NUM_DAMAGE_ZONES; Zone++)
		{
			Damage = cp->ap.damage[Zone];

			for (Poly = 0; Poly < MAX_DAMAGE_ZONE_POLYS; Poly++)
			{
				if (gHDCarDamageZonePolys[cp->ap.model][Zone][Poly] == 0xFF)
					break;

				dentptr = gTempHDCarUVDump[cp->id] + gHDCarDamageZonePolys[cp->ap.model][Zone][Poly];

				// add a damage level
				dentptr->u3 += (Damage >> 0xA);

				// clamp level
				if (dentptr->u3 > 2)
					dentptr->u3 = 2;
			}
		}

		DamPtr = gHDCarDamageLevels[model];
		dentptr = gTempHDCarUVDump[cp->id];

		for (Poly = 0; Poly < pCleanModel->num_polys; Poly++, DamPtr++, dentptr++)
		{
			// calculate the UV offset with strange XORs
			if(dentptr->u3 > 0)
				dentptr->u3 = (*DamPtr ^ 1 ^ (*DamPtr ^ 1 | dentptr->u3)) * 64;
		}
	}
}

// [D] [T]
void CreateDentableCar(CAR_DATA *cp)
{
	MODEL *srcModel;
	SVECTOR *dst;
	int count;
	SVECTOR *src;
	int vcount;
	int model;

	model = cp->ap.model;

	srcModel = gCarCleanModelPtr[model];
	if (srcModel != NULL)
	{
		src = GET_MODEL_DATA(SVECTOR, srcModel, vertices);
		dst = gTempCarVertDump[cp->id];

		vcount = srcModel->num_vertices;

		while (vcount-- != -1) 
			*dst++ = *src++;

		for (count = 0; count < srcModel->num_polys; count++)
		{
			gTempHDCarUVDump[cp->id][count].u3 = 0;
		}
	}
	else
	{
		printError("gCarCleanModelPtr is NULL in CreateDentableCar\n");
	}

	srcModel = gCarLowModelPtr[model];
	if (srcModel != NULL)
	{
		for (count = 0; count < srcModel->num_polys; count++)
		{
			gTempLDCarUVDump[cp->id][count].u3 = 0;
		}
	}
	else
	{
		printError("gCarLowModelPtr is NULL in CreateDentableCar\n");
	}

	if (gDontResetCarDamage == 0) 
	{
#ifdef REDRIVER2_ENHANCED
		ResetImpactDents(cp->id);
#endif
		for (count = 0; count < NUM_DAMAGE_ZONES; count++)
		{
			cp->ap.damage[count] = 0;
		}

		cp->totalDamage = 0;
	}
}

extern HUBCAP gHubcap;
int gHubcapTime = 0;
#ifdef REDRIVER2_ENHANCED
static VECTOR lastHubPosition;
static int lastHubRotation;
#endif

// [D] [T]
void InitHubcap(void)
{
	gHubcap.Duration = 0;
	gHubcapTime = Random2(1) & 0x7ff;
}


// [D] [T]
void LoseHubcap(int car, int Hubcap, int Velocity)
{
	SVECTOR InitialLocalAngle = { 0, 0, 10 };
	CAR_DATA* cp;

	SVECTOR* wheelDisp;
	
	cp = &car_data[car];

	// check speed and if hubcap lost
	if (cp->hd.wheel_speed < 0 || (cp->ap.flags & 1 << Hubcap))
		return;

	wheelDisp = &cp->ap.carCos->wheelDisp[Hubcap];

	cp->ap.flags |= (1 << Hubcap);		// [A] cars now hold hubcaps

	gHubcap.Position.vx = wheelDisp->vx;
	gHubcap.Position.vy = wheelDisp->vy;
	gHubcap.Position.vz = wheelDisp->vz;

	SetRotMatrix(&cp->hd.where);
	_MatrixRotate(&gHubcap.Position);

	gHubcap.Position.vx += cp->hd.where.t[0];
	gHubcap.Position.vy -= cp->hd.where.t[1];
	gHubcap.Position.vz += cp->hd.where.t[2];

	gHubcap.Orientation = cp->hd.where;
	gHubcap.Rotation = 0;
	
	if (Hubcap > 1)
	{
		gHubcap.Orientation.m[0][0] = -gHubcap.Orientation.m[0][0];
		gHubcap.Orientation.m[1][0] = -gHubcap.Orientation.m[1][0];

		gHubcap.Orientation.m[2][0] = -gHubcap.Orientation.m[2][0];
		gHubcap.Orientation.m[0][2] = -gHubcap.Orientation.m[0][2];

		gHubcap.Orientation.m[1][2] = -gHubcap.Orientation.m[1][2];
		gHubcap.Orientation.m[2][2] = -gHubcap.Orientation.m[2][2];
	}

	gHubcap.Duration = 100;
#ifdef REDRIVER2_ENHANCED
    lastHubPosition = gHubcap.Position;
    lastHubRotation = 0;
#endif
	
	gHubcap.Direction.vx = FIXEDH(FIXEDH(cp->st.n.angularVelocity[1]) * wheelDisp->vz) + FIXEDH(cp->st.n.linearVelocity[0]);
	gHubcap.Direction.vy = FIXEDH(cp->st.n.linearVelocity[1]);
	gHubcap.Direction.vz = FIXEDH(-FIXEDH(cp->st.n.angularVelocity[1]) * wheelDisp->vx) + FIXEDH(cp->st.n.linearVelocity[2]);
}


// [A]
void HandlePlayerHubcaps(int playerId)
{
	int VelocityMagnitude;
	CAR_DATA* cp;
	int playerCarId;

	playerCarId = player[playerId].playerCarId;

	if (playerCarId < 0)
		return;

	cp = &car_data[playerCarId];

	if (gHubcap.Duration < 1 && gHubcapTime == 0)
	{
		VelocityMagnitude = cp->st.n.angularVelocity[0] + cp->st.n.angularVelocity[1] + cp->st.n.angularVelocity[2];

		if (VelocityMagnitude < -1000000)
		{
			LoseHubcap(playerCarId, Random2(2) & 1, VelocityMagnitude);
			VelocityMagnitude = 3;
		}
		else if (VelocityMagnitude > 1000001)
		{
			LoseHubcap(playerCarId, Random2(4) & 1 | 2, VelocityMagnitude);
			VelocityMagnitude = 5;
		}
		else
			return;

		gHubcapTime = Random2(VelocityMagnitude) & 0x417;
	}
}

// [D] [T]
void StepHubcap()
{
	if (gHubcapTime > 0)
		gHubcapTime--;
	if (gHubcap.Duration <= 0 || CurrentPlayerView != 0)
		return;

#ifdef REDRIVER2_ENHANCED
    lastHubPosition = gHubcap.Position;
    lastHubRotation = gHubcap.Rotation;
#endif
    gHubcap.Duration--;
	gHubcap.Position.vx += gHubcap.Direction.vx;
	gHubcap.Position.vy += gHubcap.Direction.vy;
	gHubcap.Position.vz += gHubcap.Direction.vz;
	gHubcap.Rotation -= 220;
	gHubcap.Direction.vy += 5;

	VECTOR floor = {gHubcap.Position.vx, -gHubcap.Position.vy, gHubcap.Position.vz};
	const int floorY = -40 - MapHeight(&floor);
	if (gHubcap.Position.vy >= floorY)
	{
		gHubcap.Direction.vy = -(gHubcap.Direction.vy / 2);
		gHubcap.Position.vy = floorY;
	}
}

void DrawHubcap(float fraction)
{
	if (gHubcap.Duration <= 0 || !gHubcapModelPtr)
		return;

#ifdef REDRIVER2_ENHANCED
    auto lerp = [fraction](int a, int b) { return a + int((b - a)*fraction); };
    const VECTOR_NOPAD centre{lerp(lastHubPosition.vx, gHubcap.Position.vx),
                              lerp(lastHubPosition.vy, gHubcap.Position.vy),
                              lerp(lastHubPosition.vz, gHubcap.Position.vz)};
    if (!QuestEyeSphereInView(centre, gHubcapModelPtr->bounding_sphere)) return;
    MATRIX spin = identity, orientation, eye;
    _RotMatrixX(&spin, lastHubRotation + int(DIFF_ANGLES(lastHubRotation, gHubcap.Rotation)*fraction));
    MulMatrix0(&gHubcap.Orientation, &spin, &orientation);
    MulMatrix0(&inv_camera_matrix, &orientation, &eye);
    QuestTranslateScenery(centre);
    gte_SetRotMatrix(&eye);
    const int light = (combointensity & 255) / (gTimeOfDay == TIME_NIGHT ? 3 : 1);
    QuestDrawRigidMesh(gHubcapModelPtr, light * 0x010101);
#else
	int savecombo, cmb;
	VECTOR ShadowPos, Position;
	MATRIX Orientation;
	CVECTOR col = {72,72,72};
	InitMatrix(Orientation);
	_RotMatrixX(&Orientation, gHubcap.Rotation);
	MulMatrix0(&gHubcap.Orientation, &Orientation, &Orientation);

	ShadowPos.vx = gHubcap.Position.vx - camera_position.vx;
	ShadowPos.vy = -MapHeight(&gHubcap.Position);
	ShadowPos.vz = gHubcap.Position.vz - camera_position.vz;

	Position.vx = ShadowPos.vx;
	Position.vy = gHubcap.Position.vy - camera_position.vy;
	Position.vz = ShadowPos.vz;

	SetRotMatrix(&inv_camera_matrix);

	_MatrixRotate(&Position);
	savecombo = combointensity;

	if (gTimeOfDay == TIME_NIGHT)
	{
		cmb = (combointensity & 255) / 3;
		combointensity = cmb << 0x10 | cmb << 8 | cmb;
	}

	RenderModel(gHubcapModelPtr, &Orientation, &Position, 0, 0, 0, 0);
	ShadowPos.vy -= camera_position.vy;

	combointensity = savecombo;

	RoundShadow(&ShadowPos, &col, 65);
#endif
}

// [D] [T]
void ProcessDentLump(char *lump_ptr, int lump_size)
{
	int model;
	int i;
	int offset;
	u_char* mem;

	for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
	{
		model = ResidentCarModel(i);

		if (model != -1) 
		{
			offset = *(int *)(lump_ptr + model * 4);
			mem = (u_char*)lump_ptr;
#if USE_PC_FILESYSTEM
			if (gContentOverride)
			{
				char* newDenting;
				newDenting = LoadCustomCarDentingFromFile(NULL, model);
				if (newDenting)
				{
					mem = (u_char*)newDenting;
					offset = 0;
				}
			}
#endif

			memcpy((u_char*)gCarDamageZoneVerts[i], mem + offset, NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_VERTS);
			offset += NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_VERTS;
			
			memcpy((u_char*)gHDCarDamageZonePolys[i], mem + offset, NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_POLYS);
			offset += NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_POLYS;
			
			memcpy((u_char*)gHDCarDamageLevels[i], mem + offset, MAX_FILE_DAMAGE_LEVELS);
		}
	}
}


// [D] [T]
void SetupSpecDenting(char *loadbuffer)
{
	int offset;

#if USE_PC_FILESYSTEM
	if (gContentOverride)
	{
		char* newDenting;
		int model;
		model = residentCarModels[SPECIAL_CAR_SLOT];

		newDenting = LoadCustomCarDentingFromFile(NULL, model);
		if (newDenting)
			loadbuffer = newDenting;
	}
	
#endif

	// [A] this is better
	memcpy((u_char*)gCarDamageZoneVerts[SPECIAL_CAR_SLOT], (u_char*)loadbuffer, NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_VERTS);
	offset = NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_VERTS;

	memcpy((u_char*)gHDCarDamageZonePolys[SPECIAL_CAR_SLOT], (u_char*)loadbuffer + offset, NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_POLYS);
	offset += NUM_DAMAGE_ZONES * MAX_FILE_DAMAGE_ZONE_POLYS;

	memcpy((u_char*)gHDCarDamageLevels[SPECIAL_CAR_SLOT], (u_char*)loadbuffer + offset, MAX_FILE_DAMAGE_LEVELS);
}

// [D] [T]
void LoadDenting(int level)
{
	LoadfileSeg(DentingFiles[level], (char*)_other_buffer, 0, 12727);
	ProcessDentLump((char*)_other_buffer, 0);
}



