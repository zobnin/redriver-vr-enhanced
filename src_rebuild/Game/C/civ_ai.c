#include "driver2.h"
#include "civ_ai.h"
#ifdef REDRIVER2_ENHANCED
#include "drive.h"
#include "ride_menu.h"
#include "street_events.h"
#include "actor_appearance.h"
#include "traffic_distances.h"
#include "driver1/runtime/story.h"
#include "driver1/runtime/chase_replay.h"
#include "driver1/runtime/roadblock.h"
#include "driver1/runtime/traffic_dividers.h"
#include "settings.h"
#endif

#include "system.h"
#include "handling.h"
#include "dr2roads.h"
#include "cosmetic.h"
#include "mission.h"
#include "cop_ai.h"
#include "denting.h"
#include "cars.h"
#include "camera.h"
#include "cutscene.h"
#include "replays.h"
#include "convert.h"
#include "spool.h"
#include "players.h"
#include "gamesnd.h"
#include "sound.h"
#include "bcollide.h"
#include "leadai.h"
#include "main.h"
#include "pedest.h"
#include "objcoll.h"
#include "overlay.h"
#include "cutrecorder.h"
#include "draw.h"

const u_char speedLimits[3] = { 56, 97, 138 };

#ifdef DEBUG
struct
{
	int NumPingedIn;
	int OffRoad;
	int NotDrivable;
	int TooShortStr;
	int NearEndStr;
	int TooShortCrv;
	int NearEndCrv;
	int TooCloseNuddaCar;
	int TooClosePlayer;
	int InvalidRegion;
} civPingTest;
#endif // DEBUG

char modelRandomList[16] = { 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 0, 1, 0, 4 };
u_char reservedSlots[MAX_CARS] = { 0 };

int distFurthestCivCarSq = 0;

#ifdef REDRIVER2_ENHANCED
// Smart traffic (Options > Smart traffic), adapted from E75's Redriver ReExtended: per-driver speed, faster multi-lane fast roads,
// bend braking, a time gap to the car ahead, overtaking and keeping right, junction exits weighted by road size, and stuck cars
// that go round a standing car or back away from what they ran into. Cars of missions, police, street events and the recorded
// Driver 1 chases keep the original driving. gSmartTraffic is latched when a game starts and stored in its replay.
int gSmartTraffic = 0;

// Busy streets raises the population and extends the civilian spawn and retirement rings.
// Police, Caine's limo and recorded pings keep their own spawn rules.
int gBusyStreets = 0;

TrafficDistances CurrentTrafficDistances()
{
	return {GameLevel, gBusyStreets != 0};
}

static bool IsCivilianTraffic(const CAR_DATA& car)
{
	return car.controlType == CONTROL_TYPE_CIV_AI && !car.inform && !reservedSlots[car.id] &&
		!(car.controlFlags & (CONTROL_FLAG_COP | CONTROL_FLAG_COP_SLEEPING));
}

TrafficDistances CarTrafficDistances(const CAR_DATA& car)
{
	// Police and mission cars still use the engine's Driver 2 distances.
	return {IsCivilianTraffic(car) ? GameLevel : 0, gBusyStreets != 0};
}

bool HasScriptedTrafficLifetime(int carId)
{
	// Recorded cars follow the lead's route. The script can also keep a target
	// alive however far Tanner drives from it.
	return IsDriver1City(GameLevel) && (Driver1::recordedTrafficCar(carId) || Driver1Story::protectedCar(carId));
}

extern int brakeLength[MAX_CARS];
static int brakeLeadSpeed[MAX_CARS];		// speed of the car that sets brakeLength, along the own heading (0 when it crosses or comes on)
static int brakeLeadCar[MAX_CARS];			// index + 1 of that car, 0 = none or Tanner

static int civStuckSteps[MAX_CARS];		// steps the car stood still for no good reason (CivJamBreaker)
static int civBargeLeft[MAX_CARS];			// steps it may still ignore the cars in front
static int civReverseLeft[MAX_CARS];		// steps it still backs up
static int civSwerveLeft[MAX_CARS];		// steps it still drives round a standing car (CivTrySwerve); negative = once it has backed up
static int civSwerveStart[MAX_CARS];		// civStuckSteps when going round started
static int civSwerveX[MAX_CARS];			// world offset of its aim point while it goes round
static int civSwerveZ[MAX_CARS];
static int civSwerveCar[MAX_CARS];			// index of the car it goes round, -1 = an object
static u_char civDriverFactor[MAX_CARS];	// percent of the road speed and acceleration this driver uses
static u_char civHasty[MAX_CARS];			// a hasty driver keeps a shorter gap
static short civTripHeading[MAX_CARS];		// rough heading the driver keeps for a few junctions (4096 = full turn)
static signed char civYieldCar[MAX_CARS];	// a yielding car waits for: 1 = only standing cars, -1 = moving traffic, 0 = nothing (CivAccelTrafficRules)
#define CIV_SWERVE_FADE			30			// last steps of going round: the aim point slides back to the lane
#define CIV_SWERVE_MARGIN		60			// room left between the cars when going round
#define CIV_OBJECT_HALF			120			// assumed half size of an object the car ran into

static int SmartCar(CAR_DATA* cp)
{
	return gSmartTraffic && IsCivilianTraffic(*cp) &&
		!QuestStreetEventCar(cp) && !(IsDriver1City(GameLevel) && Driver1::recordedTrafficCar(cp->id));
}

static void ClearSmartManoeuvres(int id)
{
	civStuckSteps[id] = 0;
	civBargeLeft[id] = 0;
	civReverseLeft[id] = 0;
	civSwerveLeft[id] = 0;
	civSwerveStart[id] = 0;
}

// 3 % hasty drivers (115-125 %), the rest 85-115 % of the road speed; Random2 is one value per frame, so its bits are split per car
static void InitSmartCar(int id)
{
	int r = (Random2(0) + id * 40503) & 65535;

	ClearSmartManoeuvres(id);
	civYieldCar[id] = 0;
	civHasty[id] = (r & 127) < 4;
	civDriverFactor[id] = civHasty[id] ? 115 + (r >> 7) % 11 : 85 + (r >> 7) % 31;
	civTripHeading[id] = (r * 2654435761u >> 20) & 4095;
}

void SwapSmartTraffic(int a, int b)
{
#define SWAP_CIV(arr) { auto t = arr[a]; arr[a] = arr[b]; arr[b] = t; }
	SWAP_CIV(civStuckSteps) SWAP_CIV(civBargeLeft) SWAP_CIV(civReverseLeft) SWAP_CIV(civSwerveLeft) SWAP_CIV(civSwerveStart)
	SWAP_CIV(civSwerveX) SWAP_CIV(civSwerveZ) SWAP_CIV(civSwerveCar) SWAP_CIV(civDriverFactor) SWAP_CIV(civHasty) SWAP_CIV(civTripHeading)
#undef SWAP_CIV
}

static int CivLanesSameWay(DRIVER2_ROAD_INFO* rd, int lane)
{
	int i, sameWay = 0;

	for (i = 0; i < (int)ROAD_WIDTH_IN_LANES(rd); i++)
	{
		if (ROAD_IS_AI_LANE(rd, i) && ROAD_LANE_DIR(rd, i) == ROAD_LANE_DIR(rd, lane))
			sameWay++;
	}

	return sameWay;
}

// main roads draw more traffic and a car keeps a rough heading for a while, so traffic flows instead of zig-zagging;
// mild bias (main road about 2x, trip heading 2x): a strong pull piled cars into queues on the main roads
static int CivExitWeight(CAR_DATA* cp, DRIVER2_ROAD_INFO* rd, int lane, int heading)
{
	int roadClass = ROAD_SPEED_LIMIT(rd) + CivLanesSameWay(rd, lane) + 2;

	return roadClass * (12288 + RCOS(DIFF_ANGLES(civTripHeading[cp->id], heading & 4095))) / 1024 + 1;
}

// a quarter faster on a fast road with two or more lanes the car's way; drivers differ in speed
static int CivRoadSpeed(CAR_DATA* cp, DRIVER2_ROAD_INFO* rd, int lane)
{
	int speed = speedLimits[ROAD_SPEED_LIMIT(rd)];

	if (!SmartCar(cp))
		return speed;

	if (ROAD_SPEED_LIMIT(rd) >= 2 && CivLanesSameWay(rd, lane) >= 2)
		speed += speed / 4;

	return speed * civDriverFactor[cp->id] / 100;
}
#endif
char furthestCivID = 0;
char makeLimoPullOver = 0;
int frameStart = 0;

char limoId = 0;	// Seems to be unused
char playerNum = 0;
char PingOutCivsOnly = 0;
char cookieCount = 0;
int roadSeg = 0;
int testNumPingedOut = 0;
int currentAngle = 0;
int closeEncounter = 3;

char junctionLightsPhase[2];


// check path node validty in cars
#define IS_NODE_VALID(cp, node) \
	((node) >= cp->ai.c.targetRoute && (node) <= cp->ai.c.targetRoute+12)

#define GET_NEXT_NODE(cp, relNode)\
	(relNode + 1 > cp->ai.c.targetRoute+12 ? relNode - 12 : relNode + 1)

#define GET_NODE_ID(cp, node)	int((node) - cp->ai.c.targetRoute)

#ifdef _DEBUG
#define CIV_STATE_SET_CONFUSED(cp) \
	printInfo("CIV confused: at %s, %d\n", FUNCNAME, __LINE__);\
	cp->ai.c.thrustState = CIV_AI_THRUST_STOP; cp->ai.c.ctrlState = CIV_AI_CTRL_EMPTY;
#else
#define CIV_STATE_SET_CONFUSED(cp) \
	cp->ai.c.thrustState = CIV_AI_THRUST_STOP; cp->ai.c.ctrlState = CIV_AI_CTRL_EMPTY;
#endif



// [D] [T]
int InitCar(CAR_DATA* cp, int direction, LONGVECTOR4* startPos, unsigned char control, int model, int palette, char* extraData)
{
	VECTOR tmpStart;
#ifdef REDRIVER2_ENHANCED
	QuestForgetEventCar(cp);
	if (IsDriver1City(GameLevel)) {
		Driver1::forgetTrafficCar(CAR_INDEX(cp));
		Driver1Story::forgetCar(CAR_INDEX(cp));
	}
#endif

	ClearMem((char*)cp, sizeof(CAR_DATA));

	cp->wasOnGround = 1;

	cp->id = CAR_INDEX(cp);
#ifdef REDRIVER2_ENHANCED
	InitSmartCar(cp->id);
#endif

	if (startPos == NULL)
		return 0;

	cp->ap.model = model;
	cp->lowDetail = -1;
	cp->ap.qy = 0;
	cp->ap.qw = 0;
	cp->ap.carCos = &car_cosmetics[model];

	tmpStart.vx = (*startPos)[0];
	tmpStart.vy = (*startPos)[1];
	tmpStart.vz = (*startPos)[2];

	tmpStart.vy = MapHeight(&tmpStart) - cp->ap.carCos->wheelDisp[0].vy;

	// not valid request
	if (control == CONTROL_TYPE_NONE)
		return 1;

	InitCarPhysics(cp, (LONGVECTOR4 *)&tmpStart, direction);
	cp->ap.palette = palette;

	cp->controlType = control;
#ifdef REDRIVER2_ENHANCED
	QuestAppearance::createdCar(cp->id);
#endif

	switch (control)
	{
		case CONTROL_TYPE_PLAYER:
		case CONTROL_TYPE_CUTSCENE:
			// player car or cutscene car
			cp->ai.padid = extraData;

			player[cp->id].worldCentreCarId = cp->id;
			cp->hndType = 0;
			break;
		case CONTROL_TYPE_CIV_AI:
			cp->hndType = 1;

			if (extraData == NULL)
			{
				cp->controlFlags = 0;
				cp->ap.palette = 0;
			}
			else
			{
				cp->controlFlags = ((EXTRA_CIV_DATA*)extraData)->controlFlags;
				cp->ap.palette = ((EXTRA_CIV_DATA*)extraData)->palette;
			}

			InitCivState(cp, (EXTRA_CIV_DATA*)extraData);

			break;
		case CONTROL_TYPE_PURSUER_AI:
			InitCopState(cp, extraData);
			cp->ap.palette = 0;
			numCopCars++;
			break;
		case CONTROL_TYPE_LEAD_AI:
			// Driver 1 plays recorded controls with the same handling as the recording car.
			if (IsDriver1City(GameLevel))
				cp->hndType = 0;
			else
				InitLead(cp);
			break;
	}

	CreateDentableCar(cp);
	DentCar(cp);

	return 1;
}

// [D] [T]
CAR_DATA* FindClosestCar(int x, int y, int z, int* distToCarSq)
{
	u_int distSq;
	CAR_DATA* lcp;
	u_int retDistSq;
	CAR_DATA* retCar;
	int dx; // $a0
	int dz; // $v1

	retCar = NULL;
	retDistSq = INT_MAX;
	lcp = car_data;

	do {

		if (lcp->controlType != CONTROL_TYPE_NONE)
		{
			if (ABS(y - lcp->hd.where.t[1]) < 800)
			{
				dx = x - lcp->hd.where.t[0];
				dz = z - lcp->hd.where.t[2];

				if (ABS(dx) < 4096 && ABS(dz) < 4096)
				{
					distSq = dx * dx + dz * dz;

					if (distSq < retDistSq)
					{
						retDistSq = distSq;
						retCar = lcp;
					}
				}
			}
		}
		lcp++;
	} while (lcp < &car_data[MAX_CARS]);

	if (distToCarSq)
		*distToCarSq = retDistSq;

	return retCar;
}

// [D] [T]
int NotTravellingAlongCurve(int x, int z, int dir, DRIVER2_CURVE* cv)
{
	int curveDir;
	int cvDiff;

	curveDir = ratan2(x - cv->Midx, z - cv->Midz);
	cvDiff = DIFF_ANGLES(curveDir, dir); //((dir - curveDir) + 2048U & 0xfff) - 2048U;

	return (cvDiff < 1) * 2048;
}

// [D] [T]
void CivCarFX(CAR_DATA* cp)
{
	const int indicator = CarIndicatorType(cp);
	if (indicator >= 0) AddIndicatorLight(cp, indicator);
	if (CarBrakeLightsOn(cp)) AddBrakeLight(cp);
}

enum class LaneBound { Left, Right };

static int GetBoundLane(const DRIVER2_ROAD_INFO& road, bool reverse, LaneBound bound)
{
	const int lanes = ROAD_WIDTH_IN_LANES(&road);
	const bool fromLeft = bound == LaneBound::Left;
	const int first = fromLeft ? lanes - 1 : int(ROAD_IS_LEFTMOST_LANE_PARKING(&road));
	int fallback = fromLeft ? lanes : first;
	for (int i = first; i >= 0 && i < lanes; i += fromLeft ? -1 : 1)
	{
		if (!ROAD_IS_AI_LANE(&road, i) || ROAD_IS_PARKING_ALLOWED_AT(&road, i))
			continue;
		if (bool(ROAD_LANE_DIR(&road, i)) == reverse)
			return i;
		fallback = i;
	}
	return fallback;
}

static int JunctionTurnAngle(int entry, int exit)
{
	switch ((exit + 4 - entry) % 4)
	{
	case 1: return -1024;
	case 3: return 1024;
	default: return 0;
	}
}

// [D] [T]
int GetNextRoadInfo(CAR_DATA* cp, int randomExit, int* turnAngle, int* startDist, CIV_ROUTE_ENTRY* oldNode)
{
	u_int junctionFlags;
	DRIVER2_JUNCTION* jn;

	DRIVER2_ROAD_INFO currentRoadInfo;
	DRIVER2_ROAD_INFO roadInfo;

	int tmpNewRoad[2];
	int tmpNewLane[2];
	int laneFit[2];
	short validExitIdx[4];

	int newRoad, newLane, newExit, numExits;
	int currentRoadId, leftLane, rightLane;

	int oppDir, oldOppDir;
	int turnDir, currentLaneDir;
#ifdef REDRIVER2_ENHANCED
	int exitWeight[3];
#endif

	currentRoadId = cp->ai.c.currentRoad;

	if (GetSurfaceRoadInfo(&currentRoadInfo, currentRoadId))
	{
		int laneNo;

		currentLaneDir = ROAD_LANE_DIR(&currentRoadInfo, cp->ai.c.currentLane);

		if (currentRoadInfo.straight)
		{
			oldOppDir = (currentRoadInfo.straight->angle - oldNode->dir) + 1024U & 2048;
		}
		else
		{
			int dx, dz;
			dx = oldNode->x - currentRoadInfo.curve->Midx;
			dz = oldNode->z - currentRoadInfo.curve->Midz;

			oldOppDir = DIFF_ANGLES(ratan2(dx, dz), oldNode->dir);
			oldOppDir = (oldOppDir < 1) * 2048;
		}

		// first road is picked from road direction
		tmpNewRoad[0] = currentRoadInfo.ConnectIdx[(oldOppDir > 0) * 2];

		// and second picked from lane direction
		tmpNewRoad[1] = currentRoadInfo.ConnectIdx[(currentLaneDir > 0) ? 3 : 1];
		laneNo = GetBoundLane(currentRoadInfo, currentLaneDir, LaneBound::Left);

		if (oldOppDir == 0)
			leftLane = laneNo;
		else
			rightLane = laneNo;

		laneNo = GetBoundLane(currentRoadInfo, currentLaneDir, LaneBound::Right);

		if (oldOppDir != 0)
			leftLane = laneNo;
		else
			rightLane = laneNo;
	}

	newLane = -1;
	
	if (IS_JUNCTION_SURFACE(tmpNewRoad[0]))
	{
		int exitFrom, exitCnt, bestExit;
#ifdef REDRIVER2_ENHANCED
		int dividerExitLane[4];
#endif
		int rnd;
		
		cp->ai.c.changeLaneCount = 0;
		jn = GET_JUNCTION(tmpNewRoad[0]);

		exitFrom = -1;	// best exit id

		// check if road is valid for this junction
		// by determining connection with junction
		for(exitCnt = 0; exitCnt < 4; exitCnt++)
		{
			if(jn->ExitIdx[exitCnt] == currentRoadId)
			{
				exitFrom = exitCnt;
				break;
			}
		}

		if (exitFrom == -1)
		{
			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}

		// check directions of exits
		numExits = 0;

		// only need 3 cycles because we don't want make U-turns
		for (exitCnt = 0; exitCnt < 3; exitCnt++)
		{
			int exitSurfId, exitIdx, valid;

			exitIdx = (exitFrom + exitCnt + 1) % 4;
			
			valid = 0;
			exitSurfId = jn->ExitIdx[exitIdx];
			
			if (exitSurfId != -1)
			{
				const int turnAng = JunctionTurnAngle(exitFrom, exitIdx);
				turnDir = oldNode->dir + turnAng;

				if (GetSurfaceRoadInfo(&roadInfo, exitSurfId))
				{
					int dx, dz;
					int numLanes;

					numLanes = ROAD_WIDTH_IN_LANES(&roadInfo);

					if(roadInfo.straight)
					{
						oppDir = (roadInfo.straight->angle - turnDir) + 1024U & 2048;
					}
					else
					{
						dx = oldNode->x - roadInfo.curve->Midx;
						dz = oldNode->z - roadInfo.curve->Midz;

						oppDir = DIFF_ANGLES(ratan2(dx, dz), turnDir);
						oppDir = (oppDir < 1) * 2048;
					}
			
					if (turnAng == 0) // going forward
					{
						if (oppDir != oldOppDir) // next road is flipped
							newLane = numLanes - (cp->ai.c.currentLane + 1);
						else
							newLane = cp->ai.c.currentLane;
					}
					else if (turnAng == -1024) // going left
					{
						newLane = GetBoundLane(roadInfo, oppDir, LaneBound::Right);
					}
					else if (turnAng == 1024)
					{
						newLane = GetBoundLane(roadInfo, oppDir, LaneBound::Left);
					}

					// validate lane
#ifdef REDRIVER2_ENHANCED
					if (roadInfo.straight && roadInfo.straight->blockedLanes)
					{
						newLane = Driver1::openTrafficLane(*roadInfo.straight, newLane, oppDir != 0);
						dividerExitLane[exitIdx] = newLane;
					}
#endif
					if (newLane >= 0 && newLane < numLanes)
					{
						valid = ROAD_IS_AI_LANE(&roadInfo, newLane) && !ROAD_IS_PARKING_ALLOWED_AT(&roadInfo, newLane);
					}

					if (valid && oppDir != oldOppDir)
					{
						if (currentLaneDir == ROAD_LANE_DIR(&roadInfo, newLane))
							valid = 0;
					}
					else if (valid)
					{
						if (currentLaneDir != ROAD_LANE_DIR(&roadInfo, newLane))
							valid = 0;
					}
				}
			}

			if (valid)
			{
				validExitIdx[exitCnt] = exitIdx;
				numExits++;
#ifdef REDRIVER2_ENHANCED
				exitWeight[exitCnt] = CivExitWeight(cp, &roadInfo, newLane, turnDir);
#endif
			}
			else
			{
				validExitIdx[exitCnt] = 42;
			}
		}

		if (leftLane != rightLane && numExits != 1 && ROAD_LANES_COUNT(&currentRoadInfo) > 1)
		{
			if (cp->ai.c.currentLane == leftLane)
			{
				if (validExitIdx[2] != 42)
					numExits--;
				
				validExitIdx[2] = 42;
			}
			else if (cp->ai.c.currentLane == rightLane)
			{
				if (validExitIdx[0] != 42)
					numExits--;
				
				validExitIdx[0] = 42;
			}
			else if (validExitIdx[1] != 42)
			{
				if (validExitIdx[0] != 42)
					numExits--;
				
				if (validExitIdx[2] != 42)
					numExits--;
				
				validExitIdx[2] = 42;
				validExitIdx[0] = 42;
			}
		}

		if (numExits == 0)
		{
			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}
		
#ifdef REDRIVER2_ENHANCED
		if (SmartCar(cp))
		{
			int r = (Random2(0) + cp->id * 40503) & 65535;
			int total = 0, pick;

			for (exitCnt = 0; exitCnt < 3; exitCnt++)
				total += validExitIdx[exitCnt] != 42 ? exitWeight[exitCnt] : 0;

			pick = (r & 8191) % MAX(total, 1);

			// a new trip heading every few junctions, used from the next one on
			if ((r >> 13) == 0)
				civTripHeading[cp->id] = (r * 2654435761u >> 20) & 4095;

			for (exitCnt = 0; exitCnt < 3; exitCnt++)
			{
				if (validExitIdx[exitCnt] == 42)
					continue;

				bestExit = validExitIdx[exitCnt];
				pick -= exitWeight[exitCnt];

				if (pick < 0)
					break;
			}
		}
		else
#endif
		{
			// randomize exit selection
			rnd = Random2(0) % 3;

			do
			{
				bestExit = validExitIdx[rnd % 3];
				rnd++;
			} while (bestExit == 42);
		}
		
		newRoad = jn->ExitIdx[bestExit];

		*turnAngle = JunctionTurnAngle(exitFrom, bestExit);

		junctionFlags = jn->flags;

		// manage states
		if (cp->ai.c.ctrlState != CIV_AI_CTRL_STOP_AT_NODE)
		{
			if (junctionFlags & 1)
			{
				// wait for traffic light
				cp->ai.c.trafficLightPhaseId = (exitFrom & 1);
				cp->ai.c.ctrlState = CIV_AI_CTRL_WAIT_TRAFFIC_LIGHT;

				if (junctionLightsPhase[exitFrom & 1] == 3)
				{
					if (*turnAngle != 0)
						cp->ai.c.ctrlNode = oldNode;
					else
						cp->ai.c.ctrlState = CIV_AI_CTRL_YIELD_STRAIGHT;
				}
				else
					cp->ai.c.ctrlNode = oldNode;
			}
			else
			{
				int yield = 0;

				if (exitFrom == 0 || exitFrom == 2)
					yield = 1;

				if (junctionFlags & 2)
				{
					if (yield || *turnAngle != 0)
					{
						cp->ai.c.ctrlNode = oldNode;
						cp->ai.c.ctrlState = CIV_AI_CTRL_YIELD_TURN;
					}
					else
						cp->ai.c.ctrlState = CIV_AI_CTRL_YIELD_STRAIGHT;
				}
				else
				{
					if (!yield || *turnAngle != 0)
					{
						cp->ai.c.ctrlNode = oldNode;
						cp->ai.c.ctrlState = CIV_AI_CTRL_YIELD_TURN;
					}
					else
						cp->ai.c.ctrlState = CIV_AI_CTRL_YIELD_STRAIGHT;
				}
			}
		}

		if(!GetSurfaceRoadInfo(&roadInfo, newRoad))
		{
			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}

		turnDir = oldNode->dir + *turnAngle;

		// determine the new lane on the new road
#ifdef REDRIVER2_ENHANCED
		if (roadInfo.straight && roadInfo.straight->blockedLanes)
			newLane = dividerExitLane[bestExit];
		else
#endif
		{
			int numLanes, turnAng;

			numLanes = ROAD_WIDTH_IN_LANES(&roadInfo);
			turnAng = *turnAngle;

			if (roadInfo.straight)
			{
				oppDir = (turnDir - roadInfo.straight->angle) + 1024 & 2048;
			}
			else
			{
				int dx, dz;
				dx = oldNode->x - roadInfo.curve->Midx;
				dz = oldNode->z - roadInfo.curve->Midz;

				oppDir = DIFF_ANGLES(ratan2(dx, dz), turnDir);
				oppDir = (oppDir < 1) * 2048;
			}

			if (turnAng == 0)
			{
				//printWarning("car %d check forward lane\n", cp->id);
				
				if (oppDir == oldOppDir)
					newLane = cp->ai.c.currentLane;
				else
					newLane = numLanes - (cp->ai.c.currentLane + 1);

				if (ROAD_LANE_DIR(&roadInfo, newLane))
				{
					if (oppDir == 0)
						newLane = -1;
				}
				else
				{
					if (oppDir != 0)
						newLane = -1;
				}

				if (!ROAD_IS_AI_LANE(&roadInfo, newLane))
					newLane = -1;
			}
			else if (turnAng == -1024)
			{
				newLane = GetBoundLane(roadInfo, oppDir, LaneBound::Right);
			}
			else if (turnAng == 1024)
			{
				newLane = GetBoundLane(roadInfo, oppDir, LaneBound::Left);
			}


			if (*turnAngle != 0)
			{
				if (numLanes - 1 == newLane)
				{
					// [A] might be incorrect
					if (ROAD_LANE_DIR(&roadInfo, newLane) == ROAD_LANE_DIR(&roadInfo, newLane - 1))
						newLane = newLane - 1;
				}
				else if (newLane == 0)
				{
					// [A] might be incorrect
					if (ROAD_LANE_DIR(&roadInfo, 0) == ROAD_LANE_DIR(&roadInfo, newLane + 1))
						newLane = newLane + 1;
				}
			}
		}
	}
	else
	{
		// road continuation using connections
		int roadCnt;
		
		if (turnAngle == NULL)
		{
			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}

		*turnAngle = 0;
		newExit = -1;
		numExits = 0;
		
		if (tmpNewRoad[0] != -1)
			numExits++;
		
		if (tmpNewRoad[1] != -1)
			numExits++;

		// check the connections
		// determine new lanes on possible new roads based on the old node position
		for (roadCnt = 0; roadCnt < 2; roadCnt++)
		{
			if (tmpNewRoad[roadCnt] != -1)
			{
				int px, pz;
				int dx, dz;
				int numLanes;

				numLanes = 0;

				// [A] fix lane changingg issues
				if(cp->ai.c.changeLaneCount > 0)
				{
					GetNodePos(currentRoadInfo.straight, NULL, currentRoadInfo.curve, oldNode->distAlongSegment, NULL, &px, &pz, cp->ai.c.currentLane);
				}
				else
				{
					px = oldNode->x;
					pz = oldNode->z;
				}

				if (GetSurfaceRoadInfo(&roadInfo, tmpNewRoad[roadCnt]))
				{
					numLanes = ROAD_WIDTH_IN_LANES(&roadInfo);

					// determine new lane by old node position
					if(roadInfo.straight)
					{
						dx = (px - roadInfo.straight->Midx);
						dz = (pz - roadInfo.straight->Midz);

						tmpNewLane[roadCnt] = ROAD_LANES_COUNT(&roadInfo)
											- (FIXEDH(dx * RCOS(roadInfo.straight->angle) - dz * RSIN(roadInfo.straight->angle)) + 512 >> 9);

					}
					else
					{
						dx = px - roadInfo.curve->Midx;
						dz = pz - roadInfo.curve->Midz;

						tmpNewLane[roadCnt] = (SquareRoot0(dx * dx + dz * dz) >> 9) - roadInfo.curve->inside * 2;
					}
				}

				// [A] if there are more than one connections we check the bounds strictly
				if(numExits > 1)
				{
					if (tmpNewLane[roadCnt] < 0 || tmpNewLane[roadCnt] >= numLanes)
					{
						laneFit[roadCnt] = 666;
						numExits--;	// there has to be one exit
						continue;
					}
				}

				// fit new lane
				newLane = tmpNewLane[roadCnt];

				if (newLane < 0)
					laneFit[roadCnt] = 0;
				else if (newLane <= numLanes - 1)
					laneFit[roadCnt] = 0;
				else
					laneFit[roadCnt] = newLane - numLanes - 1;

				// clamp lane
				if (tmpNewLane[roadCnt] >= numLanes - 1)
					tmpNewLane[roadCnt] = numLanes - 1;

				if (tmpNewLane[roadCnt] < 0)
					tmpNewLane[roadCnt] = 0;
				
				// set this a s correct exit
				newExit = roadCnt;
			}
			else
			{
				laneFit[roadCnt] = 666;
			}
		}

		if (newExit == -1 || laneFit[newExit] == 666)
		{
			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}

		newExit = (ABS(laneFit[0]) < ABS(laneFit[1])) ^ 1;
	
		newRoad = tmpNewRoad[newExit];
		newLane = tmpNewLane[newExit];
#ifdef REDRIVER2_ENHANCED
		if (IS_STRAIGHT_SURFACE(newRoad) && GET_STRAIGHT(newRoad)->blockedLanes)
		{
			const auto& road = *GET_STRAIGHT(newRoad);
			newLane = Driver1::openTrafficLane(road, newLane, ((road.angle - oldNode->dir + 1024) & 2048) != 0);
		}
#endif
		
		if (cp->ai.c.ctrlState != CIV_AI_CTRL_EMPTY)
		{
			// [A] removed old lane fitting code
			
			if (laneFit[newExit] != 0)
			{
				cp->ai.c.turnNode = GET_NODE_ID(cp, GET_NEXT_NODE(cp, oldNode));
				cp->ai.c.turnDir = ROAD_LANE_DIR(&roadInfo, laneFit[newExit]);				
			}
		}
	}

	if (newLane < 0)
	{
		CIV_STATE_SET_CONFUSED(cp);
		return 0;
	}

	// determine distance and speed limit
	if (startDist != NULL)
	{
		if (GetSurfaceRoadInfo(&roadInfo, newRoad))
		{
			if(roadInfo.straight)
			{
				if (ROAD_LANE_DIR(&roadInfo, newLane))
					*startDist = roadInfo.straight->length;
				else
					*startDist = 0;
			}
			else
			{
				if (ROAD_LANE_DIR(&roadInfo, newLane))
					*startDist = roadInfo.curve->end - roadInfo.curve->start & 0xfff;
				else
					*startDist = 0;
			}

#ifdef REDRIVER2_ENHANCED
			cp->ai.c.maxSpeed = CivRoadSpeed(cp, &roadInfo, newLane);
#else
			cp->ai.c.maxSpeed = speedLimits[ROAD_SPEED_LIMIT(&roadInfo)];
#endif
		}
	}

	if (newRoad < 0)
	{
		CIV_STATE_SET_CONFUSED(cp);
		return 0;
	}

	cp->ai.c.currentLane = newLane;

	return newRoad;
}

// [D] [T]
void InitNodeList(CAR_DATA* cp, EXTRA_CIV_DATA* extraData)
{
	int dx; // $s1
	int dz; // $s2
	int i;
	DRIVER2_CURVE* curve;
	DRIVER2_STRAIGHT* straight;
	int surfInd;

	CIV_ROUTE_ENTRY* cr;
	cr = cp->ai.c.targetRoute;

	for (i = 0; i < 13; i++)
	{
		cr->pathType = 127;
		cr->x = 0;
		cr->z = 0;
		cr++;
	}

	cr = &cp->ai.c.targetRoute[0];

	cr->pathType = 1;
	cr->x = cp->hd.where.t[0];
	cr->z = cp->hd.where.t[2];

	surfInd = cp->ai.c.currentRoad;

	if (IS_STRAIGHT_SURFACE(surfInd))
	{
		int theta; // $s0
		int laneDist; // $s1

		straight = GET_STRAIGHT(surfInd);

		dx = cp->hd.where.t[0] - straight->Midx;
		dz = cp->hd.where.t[2] - straight->Midz;

		theta = straight->angle - ratan2(dx, dz);
		cr->distAlongSegment = (straight->length / 2) + FIXEDH(RCOS(theta) * SquareRoot0(dx * dx + dz * dz));

		laneDist = ROAD_LANES_COUNT(straight) * 512 + FIXEDH(-dx * RCOS(straight->angle) + dz * RSIN(straight->angle));
		cp->ai.c.currentLane = laneDist / 512;

		// calc all dirs
		if (ROAD_LANE_DIR(straight, cp->ai.c.currentLane))
			cr->dir = straight->angle + 2048U & 0xfff;
		else
			cr->dir = straight->angle;
	}
	else if (IS_CURVED_SURFACE(surfInd))
	{
		if (extraData == NULL)
		{
			curve = GET_CURVE(surfInd);

			cr->distAlongSegment = (ratan2(cr->x - curve->Midx, cr->z - curve->Midz) & 0xfff) - curve->start;

			if (curve->inside < 10)
				cr->distAlongSegment &= 0xf80;
			else if (curve->inside < 20)
				cr->distAlongSegment &= 0xfc0;
			else
				cr->distAlongSegment &= 0xfe0;

			if (ROAD_LANE_DIR(curve, cp->ai.c.currentLane) == 0)
				cr->dir = (cr->distAlongSegment + curve->start) + 1024;
			else
				cr->dir = (cr->distAlongSegment + curve->start) - 1024;
		}
		else
		{
			cr->distAlongSegment = extraData->distAlongSegment;
			cr->dir = extraData->angle;
		}
	}

	if (extraData != NULL)
		cr->distAlongSegment = extraData->distAlongSegment;
}

// [D] [T]
int GetNodePos(DRIVER2_STRAIGHT* straight, DRIVER2_JUNCTION* junction, DRIVER2_CURVE* curve, int distAlongPath, CAR_DATA* cp, int* x, int* z, int laneNo)
{
	u_char oldLane, changeLaneCount;
	int angle;
	int distFromCentre;
	int sideShift;
	int radius;

	if (cp)
	{
		oldLane = cp->ai.c.oldLane;
		changeLaneCount = cp->ai.c.changeLaneCount;
	}
	else
	{
		oldLane = 0;
		changeLaneCount = 0;
	}

	if (straight)
	{
		angle = straight->angle;
		distFromCentre = distAlongPath - (straight->length / 2);

		if (angle < 2048)
		{
			const int laneShift = (laneNo <= oldLane ? -128 : 128) * changeLaneCount;

			sideShift = (ROAD_LANES_COUNT(straight) * 512 - (laneNo * 512 + 256)) + laneShift;

			*x = straight->Midx + FIXEDH(distFromCentre * RSIN(angle)) +
								  FIXEDH(sideShift * RCOS(angle));

			*z = straight->Midz + FIXEDH(distFromCentre * RCOS(angle)) -
								  FIXEDH(sideShift * RSIN(angle));
		}
		else if (cp)
		{
			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}
	}
	else if (curve)
	{
		angle = distAlongPath + curve->start;

		const int laneShift = (oldLane <= laneNo ? -128 : 128) * changeLaneCount;

		radius = curve->inside * 1024 + laneNo * 512 + 256 + laneShift;

		*x = curve->Midx + FIXEDH(radius * RSIN(angle));
		*z = curve->Midz + FIXEDH(radius * RCOS(angle));
	}
	else if (junction)
	{
		// do nothing really
	}
	else if (cp)
	{
		CIV_STATE_SET_CONFUSED(cp);
		return 0;
	}

	if (cp && changeLaneCount > 0)
		cp->ai.c.changeLaneCount--;

	return 0;
}

// [D] [T]
int CheckChangeLanes(DRIVER2_STRAIGHT* straight, DRIVER2_CURVE* curve, int distAlongSegment, CAR_DATA* cp, int tryToPark)
{
	int oldLane, newLane, currentLane;
	int trials;
	CAR_COSMETICS* car_cos;
	int dx, dz;
	u_int theta;
	int length;
	CAR_DATA* lcp;

	int oldLaneDir;
	VECTOR pos;
	u_char canProceed;
	u_char turnRight;
	CDATA2D cd[2];

	canProceed = 0;
	oldLane = cp->ai.c.currentLane;
	currentLane = oldLane;

	if (cp->ai.c.ctrlState != CIV_AI_CTRL_STOP_AT_NODE && cp->ai.c.changeLaneIndicateCount == 0)
	{
		int roadWidthInLanes;
		int segLen;

		if (straight == NULL)
		{
			roadWidthInLanes = ROAD_WIDTH_IN_LANES(curve);
			segLen = curve->end - curve->start & 0xfff;
		}
		else
		{
			roadWidthInLanes = ROAD_WIDTH_IN_LANES(straight);
			segLen = straight->length;
		}

		newLane = currentLane + (Random2(0) >> 7 & 2U) + 0xff & 0xff;
		
		if (tryToPark)
		{
			if (oldLane == 1)
				newLane = 0;
			else if (roadWidthInLanes - 2 == currentLane)
				newLane = roadWidthInLanes - 1;

			// [A] don't park near the road ends
			if(distAlongSegment < 1024 && distAlongSegment > segLen - 1024)
				return currentLane;
		}

		for (trials = 0; trials < 2; trials++)
		{
			if (trials == 1)
				newLane = currentLane * 2 - newLane & 0xff;

			if (newLane == 0xff || roadWidthInLanes <= newLane)
				continue;

			//travelAlongRoad = (currentLane ^ 1) & 1;
			
			if (gCurrentMissionNumber == 33 && makeLimoPullOver)
			{
				// bypass checks
			}
			else if (tryToPark)
			{
				int allowedToDrive;
				allowedToDrive = straight && ROAD_IS_AI_LANE(straight, newLane) || curve && ROAD_IS_AI_LANE(curve, newLane);

				if (!allowedToDrive)
					continue;
			}
			else
			{
				int allowedToPark;
				int allowedToDrive;

				// collect the lanes.
				allowedToPark = straight && ROAD_IS_PARKING_ALLOWED_AT(straight, newLane) || curve && ROAD_IS_PARKING_ALLOWED_AT(curve, newLane);
				allowedToDrive = straight && ROAD_IS_AI_LANE(straight, newLane) || curve && ROAD_IS_AI_LANE(curve, newLane);

				if (!allowedToDrive || allowedToPark)
					continue;
			}

			// don't allow to change lane which in wrong direction
			if (straight != NULL) 
			{
				oldLaneDir = ROAD_LANE_DIR(straight, oldLane);
				if (oldLaneDir != ROAD_LANE_DIR(straight, newLane))
					continue;
			}
			else if (curve != NULL) 
			{
				oldLaneDir = ROAD_LANE_DIR(curve, oldLane);
				if (oldLaneDir != ROAD_LANE_DIR(curve, newLane))
					continue;
			}

			if (cp->ai.c.ctrlNode == NULL && cp->ai.c.turnNode == -1) 
			{
				canProceed = true;
				turnRight = oldLaneDir == 0;

				if (currentLane < newLane)
					turnRight = !turnRight;

				if (turnRight)
					theta = cp->hd.direction + 1024;
				else
					theta = cp->hd.direction - 1024;

				cd[0].x.vx = cp->hd.oBox.location.vx + FIXEDH(RSIN(theta) * 512);
				cd[0].x.vz = cp->hd.oBox.location.vz + FIXEDH(RCOS(theta) * 512);
				cd[0].length[0] = cp->ap.carCos->colBox.vz + 93;
				cd[0].length[1] = cp->ap.carCos->colBox.vx;
				cd[0].theta = cp->hd.direction;

				lcp = &car_data[MAX_CARS-1];

				while (lcp >= car_data)
				{
					if (lcp != cp && lcp->controlType != CONTROL_TYPE_NONE)
					{
						car_cos = lcp->ap.carCos;

						cd[1].length[0] = car_cos->colBox.vz + 93;
						cd[1].length[1] = car_cos->colBox.vx;
						cd[1].x.vx = lcp->hd.oBox.location.vx;
						cd[1].x.vz = lcp->hd.oBox.location.vz;
						cd[1].theta = lcp->hd.direction;

						length = ((cd[0].length[0] + cd[1].length[0]) * 3) / 2;

						dx = cd[0].x.vx - cd[1].x.vx;
						dz = cd[0].x.vz - cd[1].x.vz;

						if (ABS(dx) < length && ABS(dz) < length) 
						{
							if (bcollided2d(cd))
							{
								canProceed = false;
								break;
							}
						}
					}
					lcp--;
				}

				if (canProceed)
					break;
			}
		}

		if (canProceed)
		{
			cp->ai.c.changeLaneIndicateCount = 161;
			cp->ai.c.oldLane = oldLane;
			cp->ai.c.changeLaneCount = 4;
			cp->ai.c.changeLane = turnRight;
			currentLane = newLane;
		}
	}

	return currentLane;
}

#ifdef REDRIVER2_ENHANCED
#define OVERTAKE_SLOWER_PCT		85		// a car ahead slower than this share of the own wanted speed is overtaken
#define LANE_GAP_AHEAD_STEPS	20		// free room ahead in the new lane: own travel in this many steps
#define LANE_GAP_BEHIND_STEPS	30		// free room behind: what a faster car there closes in this many steps
#define LANE_WIDTH				512

// start the lane change the way CheckChangeLanes does (indicator, gradual slide over the next nodes)
static void CivChangeLaneTo(CAR_DATA* cp, int newLane, int right)
{
	cp->ai.c.changeLaneIndicateCount = 161;
	cp->ai.c.oldLane = cp->ai.c.currentLane;
	cp->ai.c.changeLaneCount = 4;
	cp->ai.c.changeLane = right;
	cp->ai.c.currentLane = newLane;
}

// the neighbouring lane the same way on the given side, -1 if there is none the AI may drive in
static int CivSideLane(DRIVER2_ROAD_INFO* rd, int lane, int right)
{
	int dir = ROAD_LANE_DIR(rd, lane);
	int side = (dir == 0) == (right != 0) ? lane - 1 : lane + 1;

	if (side < 0 || side >= (int)ROAD_WIDTH_IN_LANES(rd) || !ROAD_IS_AI_LANE(rd, side) || ROAD_LANE_DIR(rd, side) != dir ||
		ROAD_IS_PARKING_ALLOWED_AT(rd, side) || (rd->straight && (rd->straight->blockedLanes >> side & 1)))
		return -1;

	return side;
}

// free room in the side lane ahead and behind; *aheadSpeed = speed of the nearest car ahead there (1000 when empty)
static int CivLaneGapFree(CAR_DATA* cp, int right, int* aheadSpeed)
{
	int fx = cp->hd.where.m[0][2], fz = cp->hd.where.m[2][2];
	int rx = cp->hd.where.m[0][0], rz = cp->hd.where.m[2][0];
	int v = FIXEDH(cp->hd.wheel_speed);
	int lbody = cp->ap.carCos->colBox.vz;
	int target = right ? LANE_WIDTH : -LANE_WIDTH;
	int range = CityLength(GameLevel, 8000);
	int nearest = INT_MAX;

	*aheadSpeed = 1000;

	for (CAR_DATA* other = car_data; other < &car_data[MAX_CARS]; other++)
	{
		int dx, dz, along, side, ov;

		if (other == cp || other->controlType == CONTROL_TYPE_NONE)
			continue;

		dx = other->hd.where.t[0] - cp->hd.where.t[0];
		dz = other->hd.where.t[2] - cp->hd.where.t[2];

		if (ABS(dx) > range || ABS(dz) > range)
			continue;

		along = FIXEDH(dx * fx + dz * fz);
		side = FIXEDH(dx * rx + dz * rz);

		if (ABS(side - target) > LANE_WIDTH * 3 / 4)
			continue;

		ov = FIXEDH(other->hd.wheel_speed);

		if (along >= 0)
		{
			if (along < lbody * 2 + v * LANE_GAP_AHEAD_STEPS)
				return 0;

			if (along < nearest)
			{
				nearest = along;
				*aheadSpeed = ov;
			}
		}
		else if (-along < lbody * 2 + MAX(0, ov - v) * LANE_GAP_BEHIND_STEPS + ov * 10)
			return 0;
	}

	return 1;
}

// two or more lanes the car's way: pass a slow car ahead, else move back right when that lane is free
static void CivSmartLaneChange(CAR_DATA* cp, DRIVER2_ROAD_INFO* rd)
{
	int lane = cp->ai.c.currentLane;
	int v = FIXEDH(cp->hd.wheel_speed);
	int right, aheadSpeed;

	if (cp->ai.c.ctrlState != CIV_AI_CTRL_DRIVE || cp->ai.c.changeLaneIndicateCount != 0 || cp->ai.c.ctrlNode != NULL ||
		cp->ai.c.turnNode != -1 || civSwerveLeft[cp->id] != 0 || v < 10)
		return;

	if (brakeLength[cp->id] != 0 && brakeLeadCar[cp->id] != 0 &&
		brakeLeadSpeed[cp->id] < cp->ai.c.maxSpeed * OVERTAKE_SLOWER_PCT / 100)
	{
		// overtake on the left, else on the right
		for (right = 0; right < 2; right++)
		{
			int side = CivSideLane(rd, lane, right);

			if (side >= 0 && CivLaneGapFree(cp, right, &aheadSpeed) && aheadSpeed > brakeLeadSpeed[cp->id] + 3)
			{
				CivChangeLaneTo(cp, side, right);
				return;
			}
		}

		return;
	}

	// keep right: nothing slow ahead, the right lane is free and nobody slow in it
	if (brakeLength[cp->id] == 0)
	{
		int side = CivSideLane(rd, lane, 1);

		if (side >= 0 && CivLaneGapFree(cp, 1, &aheadSpeed) && aheadSpeed >= cp->ai.c.maxSpeed * OVERTAKE_SLOWER_PCT / 100)
			CivChangeLaneTo(cp, side, 1);
	}
}
#endif

int makeNextNodeCtrlNode = -1;

// [D] [T]
int CreateNewNode(CAR_DATA * cp)
{
	CIV_ROUTE_ENTRY* start;
	CIV_ROUTE_ENTRY* newNode;
	CIV_ROUTE_ENTRY* retNode;
	int oldRoad;
	int cr;
	DRIVER2_ROAD_INFO roadInfo;
	CIV_ROUTE_ENTRY tempNode;
	int turnAngle;
	int startDist;
	int travelDir;
	int segmentEnd;
	int cornerAngle;

	start = cp->ai.c.pnode;
	turnAngle = 0;

	// validate two next nodes
	if (IS_NODE_VALID(cp, GET_NEXT_NODE(cp, start)) &&
		IS_NODE_VALID(cp, GET_NEXT_NODE(cp, start + 1)))
	{
		do {
			newNode = retNode = GET_NEXT_NODE(cp, start);

			if (retNode->pathType == 127)
			{
				oldRoad = cp->ai.c.currentRoad;

				if (cp->id == makeNextNodeCtrlNode)
				{
					cp->ai.c.ctrlNode = newNode;
					makeNextNodeCtrlNode = -1;
				}

				// stop, dammmm
				if (!GetSurfaceRoadInfo(&roadInfo, oldRoad))
					break;

				if (ROAD_LANE_DIR(&roadInfo, cp->ai.c.currentLane) == 0)
					travelDir = 1;
				else
					travelDir = -1;
				
				if (roadInfo.straight)
				{
					segmentEnd = roadInfo.straight->length;

					newNode->distAlongSegment = start->distAlongSegment + travelDir * 1024;
					newNode->dir = start->dir;
				}
				else
				{
					int dist;

					segmentEnd = roadInfo.curve->end - roadInfo.curve->start & 0xfff;

					if (roadInfo.curve->inside < 10)
						dist = travelDir << 7;
					else if (roadInfo.curve->inside < 20)
						dist = travelDir << 6;
					else
						dist = travelDir << 5;

					newNode->distAlongSegment = start->distAlongSegment + dist;
					newNode->dir = newNode->distAlongSegment + roadInfo.curve->start + travelDir * 1024 & 0xfff;
				}

				// check travelling direction and position on segment
				// advance road if needed
				if ((travelDir > 0 && segmentEnd < newNode->distAlongSegment) ||
					(travelDir < 0 && newNode->distAlongSegment < 0))
				{
					if ((travelDir > 0 && segmentEnd <= start->distAlongSegment) ||
						(travelDir < 0 && start->distAlongSegment < 1))
					{
						cp->ai.c.currentRoad = GetNextRoadInfo(cp, 1, &turnAngle, &startDist, start);
						
						newNode->dir = start->dir + turnAngle & 0xfff;
						newNode->distAlongSegment = startDist;

						if (cp->ai.c.currentRoad == -1)
							break;
					}
					else
					{
						if (travelDir < 1)
							newNode->distAlongSegment = 0;
						else
							newNode->distAlongSegment = segmentEnd;
					}
				}

				cr = cp->ai.c.currentRoad;
				
				if (GetSurfaceRoadInfo(&roadInfo, cr))
				{
					// this node is unused
					tempNode.dir = newNode->dir;
					tempNode.pathType = newNode->pathType;
					tempNode.distAlongSegment = newNode->distAlongSegment;
					tempNode.x = newNode->x;
					tempNode.z = newNode->z;

					if (oldRoad != cr && turnAngle == 0)
					{
						if (ROAD_LANE_DIR(&roadInfo, cp->ai.c.currentLane) == 0)
							travelDir = 1;
						else
							travelDir = -1;
						
						if (roadInfo.curve)
						{
							int dist;

							if (roadInfo.curve->inside < 10)
								dist = travelDir << 7;
							else if (roadInfo.curve->inside < 20)
								dist = travelDir << 6;
							else
								dist = travelDir << 5;

							newNode->distAlongSegment = newNode->distAlongSegment + dist;
						}
						else
						{
							newNode->distAlongSegment = newNode->distAlongSegment + travelDir * 1024;
						}
					}

					// Caine's Cash limo can be stopped by player in police car
					if (gCurrentMissionNumber == 33 && cp->ap.model == SPECIAL_CAR_SLOT)
					{
						int dx, dz;
						CAR_DATA* playerCar = &car_data[MainPlayer.playerCarId];

						dx = playerCar->hd.where.t[0] - cp->hd.where.t[0];
						dz = playerCar->hd.where.t[1] - cp->hd.where.t[1];

						// check if siren is on and we near the car
						if (CarHasSiren(playerCar->ap.model) && MainPlayer.horn.on &&
							dx * dx + dz * dz < 16000000)
						{
							makeLimoPullOver = 1;
						}
					}

#ifdef REDRIVER2_ENHANCED
					if (SmartCar(cp) && !makeLimoPullOver)
						CivSmartLaneChange(cp, &roadInfo);
#endif

					// try parking it
					if ((Random2(0) + cp->id * 32 & 0xf1) == 0xf1 || makeLimoPullOver)
					{
						int tryToPark;
						int newLane;

						tryToPark = 0;

						if (numParkedCars < maxParkedCars)
							tryToPark = (Random2(0) & 2U) != 0;

						// apply our Caine's Cash logic
						if (gCurrentMissionNumber == 33 && cp->ap.model == SPECIAL_CAR_SLOT && limoId == cp->id) // [A] limoId was skipped, bringing it back.
						{
							tryToPark = makeLimoPullOver;
						}

						newLane = CheckChangeLanes(roadInfo.straight, roadInfo.curve, newNode->distAlongSegment, cp, tryToPark);

						// try change lanes or park
						if (newLane != cp->ai.c.currentLane)
						{
							cp->ai.c.currentLane = newLane;

							if (tryToPark)
							{
								if (makeLimoPullOver || cp->ai.c.ctrlState == CIV_AI_CTRL_DRIVE && ROAD_IS_PARKING_ALLOWED_AT(&roadInfo, newLane))
								{
									makeNextNodeCtrlNode = cp->id;

									cp->ai.c.ctrlState = CIV_AI_CTRL_STOP_AT_NODE;
									cp->ai.c.ctrlNode = newNode; // [A]
									cp->ai.c.changeLaneCount = 0;
								}
							}
						}
					}		

					tempNode.x = newNode->x;
					tempNode.z = newNode->z;

					tempNode.dir = newNode->dir;
					tempNode.pathType = newNode->pathType;
					tempNode.distAlongSegment = newNode->distAlongSegment;

					GetNodePos(roadInfo.straight, NULL, roadInfo.curve, newNode->distAlongSegment, cp, &tempNode.x, &tempNode.z, cp->ai.c.currentLane);

					if (turnAngle == -1024)
					{
						int cornerAngle;
						int segLength;
						int tmp;
						int dx;
						int dz;

						dx = tempNode.x - start->x;
						dz = tempNode.z - start->z;

						segLength = (SquareRoot0(dx * dx + dz * dz) - (cp->hd.wheel_speed / 170));
						cornerAngle = DIFF_ANGLES(start->dir, ratan2(dx, dz)); //((ratan2(dx, dz) - start->dir) + 2048U & 0xfff) - 2048;

						tmp = FIXEDH(segLength * RCOS(cornerAngle));

						retNode = newNode;
						if (tmp > 0)
						{
							newNode->x = start->x + FIXEDH(tmp * RSIN(start->dir));
							newNode->z = start->z + FIXEDH(tmp * RCOS(start->dir));

							newNode->pathType = 1;
							newNode->dir = start->dir;

							retNode = GET_NEXT_NODE(cp, newNode);
						}

						tmp = FIXEDH(segLength * RSIN(cornerAngle));

						newNode = retNode;

						if (tmp < 0)
						{
							retNode->x = tempNode.x + FIXEDH(tmp * RSIN(tempNode.dir));
							retNode->z = tempNode.z + FIXEDH(tmp * RCOS(tempNode.dir));

							retNode->pathType = 1;
							retNode->dir = tempNode.dir;

							newNode = GET_NEXT_NODE(cp, retNode);
						}
					}

					// push into empty node
					if (newNode->pathType == 127)
					{
						newNode->x = tempNode.x;
						newNode->z = tempNode.z;

						newNode->dir = tempNode.dir;
						newNode->pathType = tempNode.pathType;
						newNode->distAlongSegment = tempNode.distAlongSegment;

						if (ABS(tempNode.x) < 600000)
						{
							if (turnAngle)
							{
								cp->ai.c.turnNode = GET_NODE_ID(cp, newNode);
								cp->ai.c.turnDir = (turnAngle == 1024);
							}

							newNode->pathType = 1;

							return 1;
						}
					}
				}
				
				break;
			}

			//if (newNode >= end) // [A] i don't think that's ever needed now, probably have done better macro than OG devs
			//	newNode = start - 12;

			start = newNode;

		} while (newNode != cp->ai.c.pnode);
	}

	CIV_STATE_SET_CONFUSED(cp);
	return 0;
}

// [D] [T]
int InitCivState(CAR_DATA * cp, EXTRA_CIV_DATA * extraData)
{
	CIV_STATE* cs = &cp->ai.c;

	cp->controlType = CONTROL_TYPE_CIV_AI;

	if (extraData == NULL)
		cp->ai.c.thrustState = CIV_AI_THRUST_ACCELERATE;
	else
		cp->ai.c.thrustState = extraData->thrustState;

	// not moving in that state
	if (cp->ai.c.thrustState == CIV_AI_THRUST_STOP)
	{
		if (extraData == NULL)
			cp->ai.c.ctrlState = CIV_AI_CTRL_DRIVE;
		else
			cp->ai.c.ctrlState = extraData->ctrlState;

		return 1;
	}

	if (extraData == NULL)
		cs->currentRoad = GetSurfaceIndex((VECTOR*)cp->hd.where.t);
	else
		cs->currentRoad = extraData->surfInd;

	// init road and nodes
	if (cs->currentRoad > -1)
	{
		DRIVER2_ROAD_INFO roadInfo;

		cp->ai.c.currentNode = 0;
		cp->ai.c.pnode = NULL;
		cp->ai.c.ctrlNode = NULL;
		cp->ai.c.turnNode = -1;

		if(GetSurfaceRoadInfo(&roadInfo, cs->currentRoad))
		{
#ifdef REDRIVER2_ENHANCED
			cp->ai.c.maxSpeed = CivRoadSpeed(cp, &roadInfo, cp->ai.c.currentLane);
#else
			cp->ai.c.maxSpeed = speedLimits[ROAD_SPEED_LIMIT(&roadInfo)];
#endif
			
			InitNodeList(cp, extraData);

			cp->ai.c.pnode = &cp->ai.c.targetRoute[0];
			cp->hd.where.t[0] = cp->ai.c.pnode->x;
			cp->hd.where.t[2] = cp->ai.c.pnode->z;

			return 1;
		}
	}

	CIV_STATE_SET_CONFUSED(cp);

	return 0;
}

// [D] [T]
int PingOutCar(CAR_DATA * cp)
{
	testNumPingedOut++;

	if (cp->controlType == CONTROL_TYPE_CIV_AI)
	{
		if (cp->controlFlags & CONTROL_FLAG_COP)
			numCopCars--;

		numCivCars--;

		if (cp->ai.c.thrustState == CIV_AI_THRUST_STOP && cp->ai.c.ctrlState == CIV_AI_CTRL_PARKED)
			numParkedCars--;
	}
	else if (PingOutCivsOnly != 0 && valid_region(cp->hd.where.t[0], cp->hd.where.t[2]))
	{
		return 0;
	}

#ifdef REDRIVER2_ENHANCED
	QuestForgetEventCar(cp);
#endif
	// inform target that car was pinged out
	if (cp->inform)
		*cp->inform ^= TARGET_FLAG_CAR_PINGED_IN;
	
	cp->inform = NULL;

#ifdef REDRIVER2_ENHANCED
	ResetImpactDents(cp->id);
#endif
	ClearMem((char*)cp, sizeof(CAR_DATA));

	cp->controlType = CONTROL_TYPE_NONE;

	return 1;
}

// [D] [T]
// used when secret car is requested
int PingOutAllSpecialCivCars(void)
{
	CAR_DATA* lcp;

	lcp = car_data;

	do
	{
		if (lcp->controlType == CONTROL_TYPE_CIV_AI && residentCarModels[lcp->ap.model] > 4)
			PingOutCar(lcp);

		lcp++;
	}
	while (lcp < &car_data[MAX_CARS]);

	return 1;
}

// [D] [T]
// used by cutscenes
int PingOutAllCivCarsAndCopCars(void)
{
	CAR_DATA* cp;

	cp = car_data;

	do {

		if (cp->controlType == CONTROL_TYPE_CIV_AI || cp->controlType == CONTROL_TYPE_PURSUER_AI)
			PingOutCar(cp);

		cp++;
	} while (cp < &car_data[MAX_CARS]);

	return 1;
}

// [D] [T]
// called by civ car.
// checks distance from player and removes car if too far
int CheckPingOut(CAR_DATA * cp)
{
#ifdef REDRIVER2_ENHANCED
	if (HasScriptedTrafficLifetime(cp->id)) return 1;
#endif
	const int64_t dx = MainPlayer.spoolXZ->vx - cp->hd.where.t[0];
	const int64_t dz = MainPlayer.spoolXZ->vz - cp->hd.where.t[2];
#ifdef REDRIVER2_ENHANCED
	const bool outside = !CarTrafficDistances(*cp).inCarRange(dx, dz);
#else
	const bool outside = dx * dx + dz * dz > 24000 * 24000;
#endif
	if (outside && PingOutCar(cp))
		return 1;

	if (requestStationaryCivCar == 1)
	{
		const int64_t dist = dx * dx + dz * dz;
		if (distFurthestCivCarSq < dist)
		{
			furthestCivID = cp->id;
			distFurthestCivCarSq = MIN(dist, INT_MAX);
		}
	}

	return 1;
}

// [D] [T]
void SetUpTrafficLightPhase(void)
{
	junctionLightsPhase[0] = TrafficLightCycle(0);
	junctionLightsPhase[1] = TrafficLightCycle(1);
}

// [D] [T]
int TrafficLightCycle(int exit)
{
	int timeCnt;

	timeCnt = CameraCnt - frameStart & 511;

	if (exit == 0 || exit == 2)
	{
		if (timeCnt < 256)
			return 1;

		timeCnt -= 256;
	}
	else if (timeCnt > 255)
		return 1;

	if (timeCnt < 150)
		return 3;
	else if (timeCnt >= 200)
		return 1;

	return 2;
}

// [D] [T]
void InitCivCars(void)
{
	PingBufferPos = 0;
	cookieCount = 0;
	requestRoadblock = 0;
	makeLimoPullOver = 0;
	frameStart = CameraCnt;
	roadblockDelay = roadblockDelayDiff[gCopDifficultyLevel] + (Random2(0) & 0xff);
	PingOutCivsOnly = 0;
	roadblockCount = roadblockDelay;

	// [A] clear out other values
	distFurthestCivCarSq = 0;
	furthestCivID = 0;
	makeLimoPullOver = 0;
	limoId = 0;
	playerNum = 0;
	roadSeg = 0;
	testNumPingedOut = 0;
	currentAngle = 0;
	closeEncounter = 3;
}

const int EVENT_CAR_SPEED = 60;
const int DistanceTriggerCarMoves = 5000;

// [D] [T] [A]
int CreateCivCarWotDrivesABitThenStops(int direction, LONGVECTOR4* startPos, LONGVECTOR4* stopPos, unsigned char internalModel, int palette)
{
	unsigned char* slot;
	CAR_DATA* carCnt;
	CAR_DATA* pNewCar;
	CIV_ROUTE_ENTRY* stopNode; // $a0
	CIV_ROUTE_ENTRY* spareNode; // $a1

	EXTRA_CIV_DATA civDat;
	ClearMem((char*)&civDat, sizeof(civDat));

	carCnt = car_data;
	slot = reservedSlots;
	pNewCar = NULL;

	// find free slot
	do {
		if (carCnt->controlType == CONTROL_TYPE_NONE && *slot == 0)
		{
			pNewCar = carCnt;
			break;
		}

		carCnt++;
		slot++;
	} while (carCnt < &car_data[MAX_CARS]);

	if (pNewCar == NULL)
		return -1;

	civDat.thrustState = CIV_AI_THRUST_STOP;
	civDat.ctrlState = CIV_AI_CTRL_STOP_AT_NODE;
	civDat.controlFlags = 0;
	civDat.palette = palette;
	civDat.angle = direction;

	InitCar(pNewCar, direction, startPos, CONTROL_TYPE_CIV_AI, internalModel, 0, (char*)&civDat);

	pNewCar->ai.c.ctrlState = CIV_AI_CTRL_STOP_AT_NODE;
	pNewCar->ai.c.maxSpeed = EVENT_CAR_SPEED;

	pNewCar->st.n.linearVelocity[1] = 0;
	pNewCar->st.n.linearVelocity[0] = EVENT_CAR_SPEED * RSIN(direction);
	pNewCar->st.n.linearVelocity[2] = EVENT_CAR_SPEED * RCOS(direction);

	pNewCar->ai.c.velRatio = (EVENT_CAR_SPEED * ONE) / (DistanceTriggerCarMoves - pNewCar->ap.carCos->colBox.vz * 3);
	pNewCar->ai.c.targetRoute[0].x = (*startPos)[0];
	pNewCar->ai.c.targetRoute[0].z = (*startPos)[2];

	stopNode = &pNewCar->ai.c.targetRoute[1];
	pNewCar->ai.c.ctrlNode = stopNode;

	stopNode->pathType = 1;
	stopNode->dir = direction;
	stopNode->distAlongSegment = 0;

	stopNode->x = (*startPos)[0] + FIXEDH(DistanceTriggerCarMoves * RSIN(direction));
	stopNode->z = (*startPos)[2] + FIXEDH(DistanceTriggerCarMoves * RCOS(direction));

	spareNode = &pNewCar->ai.c.targetRoute[2];
	spareNode->pathType = 1;
	spareNode->dir = direction;
	spareNode->distAlongSegment = 0;

	spareNode->x = (*startPos)[0] + FIXEDH(DistanceTriggerCarMoves * RSIN(direction) * 3);
	spareNode->z = (*startPos)[2] + FIXEDH(DistanceTriggerCarMoves * RCOS(direction) * 3);

	numCivCars++;

	return pNewCar->id;
}

// [D] [T]
int CreateStationaryCivCar(int direction, int orientX, int orientZ, LONGVECTOR4* startPos, int externalModel, int palette, int controlFlags, int residentSlot)
{
	unsigned char* slot;
	CAR_DATA* newCar;
	CAR_DATA* carCnt;
	int model, i;
	EXTRA_CIV_DATA civDat;
	LONGQUATERNION tmpQ;

	model = -1;
	for(i = 0; i < MAX_CAR_RESIDENT_MODELS; ++i)
	{
		if (residentCarModels[i] == externalModel && (residentSlot < 0 || residentSlot == i))
		{
			model = i;
			break;
		}
	}

	if (model != -1)
	{
		if (externalModel > 4 && specModelValid == 0 && !IsDriver1City(GameLevel))
		{
			return -1;
		}

		// pick free slot
		newCar = NULL;
		carCnt = car_data;
		slot = reservedSlots;

		do {
			if (carCnt->controlType == CONTROL_TYPE_NONE && *slot == 0)
			{
				newCar = carCnt;
				break;
			}

			carCnt++;
			slot++;
		} while (carCnt < &car_data[MAX_CARS]);

		if (newCar)
		{
			int dx, dz;
			
			civDat.thrustState = CIV_AI_THRUST_STOP;
			civDat.ctrlState = CIV_AI_CTRL_EMPTY;

			if (controlFlags & CONTROL_FLAG_COP)
			{
				requestCopCar = 0;
				numCopCars++;
				cop_respawn_timer = gCopRespawnTime;
			}

			civDat.controlFlags = controlFlags | CONTROL_FLAG_WAS_PARKED;

			if (gCurrentMissionNumber != 32 && externalModel == 0)
				civDat.controlFlags |= CONTROL_FLAG_COP_SLEEPING;

			civDat.palette = palette;
			civDat.angle = direction;

			InitCar(newCar, direction, startPos, CONTROL_TYPE_CIV_AI, model, 0, (char*)&civDat);
			
			dx = RSIN(orientZ / 2);
			dz = RCOS(orientZ / 2);

			tmpQ[0] = FIXEDH(newCar->st.n.orientation[1] * dx + newCar->st.n.orientation[0] * dz);
			tmpQ[1] = FIXEDH(newCar->st.n.orientation[1] * dz - newCar->st.n.orientation[0] * dx);
			tmpQ[2] = FIXEDH(newCar->st.n.orientation[3] * dx + newCar->st.n.orientation[2] * dz);
			tmpQ[3] = FIXEDH(newCar->st.n.orientation[3] * dz - newCar->st.n.orientation[2] * dx);

			dx = RSIN(orientX / 2);
			dz = RCOS(orientX / 2);

			newCar->st.n.orientation[0] = FIXEDH(tmpQ[3] * dx + tmpQ[0] * dz);
			newCar->st.n.orientation[1] = FIXEDH(tmpQ[2] * dx + tmpQ[1] * dz);
			newCar->st.n.orientation[2] = FIXEDH(tmpQ[2] * dz - tmpQ[1] * dx);
			newCar->st.n.orientation[3] = FIXEDH(tmpQ[3] * dz - tmpQ[0] * dx);

			numCivCars++;

			return newCar->id;
		}
	}

	return -1;
}

#define PINGIN_DIST_WANTED_MULT			(10)
#define PINGIN_DIST_MULT		(8)

// [D] [T] [A] - some register is not properly decompiled
int PingInCivCar(int minPingInDist)
{
	DRIVER2_ROAD_INFO roadInfo;
	EXTRA_CIV_DATA civDat;
	u_char possibleLanes[12];
	LONGVECTOR4 pos;
	VECTOR baseLoc, randomLoc;
	int dx, dy, dz;
	CAR_DATA* carCnt;
	CAR_DATA* newCar;
	int model;
	int distSq;
	int dir;
	int curveLength;
	int tryPingInParkedCars;
	int count;
	int lbody;
	int lane;
	int i;
	u_char cookieCountStart;
	u_int retDistSq;
	unsigned char* slot;

	civDat.distAlongSegment = -5;
	lane = -1;
	dir = 0xffffff;

	tryPingInParkedCars = 0;

	PingOutCivsOnly = 1;

	_CutRec_HandleCarRequest();
	
	if (requestCopCar == 0 && numParkedCars < maxParkedCars && (gCurrentMissionNumber != 33 || numCivCars != 0))
	{
		tryPingInParkedCars = 1;
	}

	if (NumPlayers == 2)
		playerNum = CameraCnt & 1;
	else
		playerNum = 0;

	if (MissionHeader->type & 0x4)
	{
		PingOutCivsOnly = 1;
		return 0;
	}

	if (gInGameCutsceneActive != 0)
	{
		PingOutCivsOnly = 1;
		return 0;
	}

	if (numCivCars >= maxCivCars - 1 && gInGameChaseActive == 0)
	{
		PingOutCivsOnly = 1;
		return 0;
	}

	/*if (NumPlayers > 1)		// [A] allow pinging in cars in multiplayer game such as Cops and Robbers
	{
		PingOutCivsOnly = 1;
		return 0;
	}*/

	newCar = NULL;

	baseLoc.vx = player[playerNum].spoolXZ->vx;
	baseLoc.vz = player[playerNum].spoolXZ->vz;

	// allow to use ping buffer sometimes
	const bool recordedPing = IsPingInfoAvailable();
#ifdef REDRIVER2_ENHANCED
	const bool normalTraffic = !recordedPing && !requestCopCar && minPingInDist != 666 && !_CutRec_IsRecording();
	const auto distances = CurrentTrafficDistances();
#endif
	if (recordedPing)
	{
		// rely on pings provided by cutscenes/chases
		int angle;
		int dx, dz;
		int newCarId;
		newCarId = GetPingInfo(&cookieCount);

		if (newCarId == -1)
			return 0;

		//if (newCarId > MAX_CARS - 1)
		//	return 0;

		newCar = &car_data[newCarId];

		// ping out old car
		if (newCar->controlType != CONTROL_TYPE_NONE)
		{
			if (PingOutCar(newCar) == 0)
				return 0;
		}

		if (requestCopCar != 0)
		{
			angle = (cookieCount * ONE) / 56;
			dx = RSIN(angle) * PINGIN_DIST_WANTED_MULT;
			dz = RCOS(angle) * PINGIN_DIST_WANTED_MULT;
		}
		else
		{
			angle = (cookieCount * ONE) / 44;
			dx = RSIN(angle) * PINGIN_DIST_MULT;
			dz = RCOS(angle) * PINGIN_DIST_MULT;
		}

		randomLoc.vx = baseLoc.vx + FIXEDH(dx) * 2048;
		randomLoc.vz = baseLoc.vz + FIXEDH(dz) * 2048;

		roadSeg = RoadInCell(&randomLoc);
	}
	else
	{
		// randomized pings
		int angle;
		
		const int maxCookies = requestCopCar ? 55 : 43;

		if (requestCopCar == 0 && cookieCount > 43)
			cookieCount -= 25;

		cookieCountStart = cookieCount;

		// find a free slot
		carCnt = car_data;
		slot = reservedSlots;

		do {
			if (carCnt->controlType == CONTROL_TYPE_NONE && *slot == 0)
			{
				newCar = carCnt;
				break;
			}

			carCnt++;
			slot++;
		} while (carCnt < &car_data[MAX_CARS]);

		if (newCar == NULL)
		{
			PingOutCivsOnly = 1;
			return 0;
		}

		do {
			if (cookieCount < maxCookies)
				cookieCount++;
			else
				cookieCount = 0;

			if (cookieCount == cookieCountStart)
			{
				break;
			}

#ifdef REDRIVER2_ENHANCED
			if (normalTraffic)
			{
				angle = (cookieCount * ONE) / 44;
				randomLoc.vx = baseLoc.vx + distances.carOffset(RSIN(angle));
				randomLoc.vz = baseLoc.vz + distances.carOffset(RCOS(angle));
			}
			else
#endif
			{
				const int mult = requestCopCar ? PINGIN_DIST_WANTED_MULT : PINGIN_DIST_MULT;
				const int step = minPingInDist == 666 ? 1024 : 2048;
				angle = (cookieCount * ONE) / (requestCopCar ? 56 : 44);
				randomLoc.vx = baseLoc.vx + FIXEDH(RSIN(angle) * mult) * step;
				randomLoc.vz = baseLoc.vz + FIXEDH(RCOS(angle) * mult) * step;
			}
			
			roadSeg = RoadInCell(&randomLoc);

		} while (!IS_STRAIGHT_SURFACE(roadSeg) && !IS_CURVED_SURFACE(roadSeg));
	}
	
	// wtf there were before? car wasn't set to 'confused' state
	if (!GetSurfaceRoadInfo(&roadInfo, roadSeg))
	{
#ifdef DEBUG
		civPingTest.OffRoad++;
#endif // DEBUG

		//CIV_STATE_SET_CONFUSED(newCar);
		return 0;
	}

	{
		volatile int numPossibleLanes;
		volatile int numLanes;
		volatile int allowedToPark;
		
		if (ROAD_LANES_COUNT(&roadInfo) == 0) // BAD ROAD
		{
			//CIV_STATE_SET_CONFUSED(newCar);
			return 0;
		}

		numLanes = ROAD_WIDTH_IN_LANES(&roadInfo);

		numPossibleLanes = 0;

		// Caine's Cash limo spawned always on lane 1. Don't allow it parked!
		if (minPingInDist == 666)
		{
			lane = 1;
		}
		else
		{
			
			for (i = 0; i < numLanes; i++)
			{
				// collect the lanes.
				allowedToPark = ROAD_IS_PARKING_ALLOWED_AT(&roadInfo, i);

				// this is closest to OG decompiled. Works different!
				//if ((
				//	((tryPingInParkedCars && allowedToPark))) ||
				//	((ROAD_IS_AI_LANE(&roadInfo, i) && (((i != 0 || ((roadInfo.NumLanes & 0x40U) == 0)) && (((roadInfo.NumLanes & 0xffffff0f) * 2 - 1 != i || ((roadInfo.NumLanes & 0x80U) == 0))))))))

				// pick only non-parkable driveable lanes if parked cars not requested
				if (tryPingInParkedCars && allowedToPark || ROAD_IS_AI_LANE(&roadInfo, i) && !allowedToPark)
					possibleLanes[numPossibleLanes++] = i;
			}

			if (numPossibleLanes == 0)
				return 0;

			lane = possibleLanes[(Random2(0) >> 8) % numPossibleLanes];
		}

		ClearMem((char*)&civDat, sizeof(civDat));

		// check if need to make a parked car
		if (ROAD_IS_PARKING_ALLOWED_AT(&roadInfo, lane))
		{
			civDat.thrustState = CIV_AI_THRUST_STOP;
			civDat.ctrlState = CIV_AI_CTRL_EMPTY;

			// set to drive off
			if (ROAD_IS_AI_LANE(&roadInfo, lane))
				civDat.ctrlState = CIV_AI_CTRL_PARKED;
		}
		else
		{
			// Car is not active. Permanently parked
			if (ROAD_IS_AI_LANE(&roadInfo, lane) == 0)
			{
#ifdef DEBUG
				civPingTest.NotDrivable++;
#endif
				return 0;
			}

			civDat.thrustState = CIV_AI_THRUST_ACCELERATE;
			civDat.ctrlState = CIV_AI_CTRL_DRIVE;
		}
	}

	// [A] what's model is this?
	if (gInGameCutsceneActive == 0 && gInGameChaseActive == 0 && (Random2(0) & 0x40) == 0)
	{
		modelRandomList[12] = 3;
	}

	// seems like this mission check (Get a cop car) is a bug fix
	// choose to spawn parked cops
	if (gCurrentMissionNumber == 32 || civDat.thrustState != CIV_AI_THRUST_STOP)
	{
		modelRandomList[12] = 0;
	}
#ifdef REDRIVER2_ENHANCED
	// Parked police cars also appear in the ordinary civilian traffic pool.
	if (!QuestRidePoliceEnabled())
		modelRandomList[12] = 0;
#endif

	// check if special car is loaded and add it to random list
	if ((specModelValid == 0 || allowSpecSpooling == 0 || residentCarModels[SPECIAL_CAR_SLOT] == 12) && residentCarModels[SPECIAL_CAR_SLOT] != 13)
	{
#if MAX_CAR_RESIDENT_MODELS == 6
		modelRandomList[15] = 4;
#else
		modelRandomList[15] = 0;
#endif
		modelRandomList[14] = 1;
	}
	else
	{
		modelRandomList[15] = 4;

#if MAX_CAR_RESIDENT_MODELS == 6
		modelRandomList[14] = 4;
#else
		modelRandomList[14] = 1;
#endif

		if ((Random2(0) & 0x100) != 0)
			modelRandomList[14] = SPECIAL_CAR_SLOT;
	}

	// another change for Caine's compound
	if (gCurrentMissionNumber == 7 || gCurrentMissionNumber == 33)
	{
		modelRandomList[9] = 0;
		modelRandomList[8] = 0;
		modelRandomList[11] = 1;
		modelRandomList[10] = 1;
	}
	else
	{
		modelRandomList[11] = 2;
		modelRandomList[10] = 2;
		modelRandomList[9] = 2;
		modelRandomList[8] = 2;
	}

	civDat.controlFlags = 0;

	if (requestCopCar)
	{
		model = 3;
#ifdef REDRIVER2_ENHANCED
        if (Driver1Story::mission(gCurrentMissionNumber)) model = Driver1Story::policeModelSlot();
#endif
		civDat.controlFlags = CONTROL_FLAG_COP;
	}
	else
	{
		model = modelRandomList[Random2(0) & 15];
#ifdef REDRIVER2_ENHANCED
        if (Driver1Story::blackPursuerSlot(gCurrentMissionNumber, model)) model = 2;
#endif
		if (IsDriver1City(GameLevel) && residentCarModels[model] >= 8)
			model = 2; // The mission's special body is reserved for its scripted driver.
	}

	// force spawn limo nearby in Caine's Cash
	if (minPingInDist == 666)
		model = SPECIAL_CAR_SLOT;

#if MAX_CAR_RESIDENT_MODELS == 6
	// [A] fix crashes on missing models
	if(!gCarCleanModelPtr[model])
	{
		return 0;
	}
#endif

	// select car color palette
	if (residentCarModels[model] == 0 || residentCarModels[model] > 4
#ifdef REDRIVER2_ENHANCED
        || (requestCopCar && Driver1Story::blackPursuerSlot(gCurrentMissionNumber, model))
#endif
    )
	{
		civDat.palette = 0;
	}
	else if (MainPlayer.playerType == PLAYER_TYPE_CAR && car_data[MainPlayer.playerCarId].ap.model == model)
	{
		civDat.palette = Random2(0) % 5; // [A] was % 4; use previously unused palette slot

		// if player got the same color we better select other
		if (car_data[MainPlayer.playerCarId].ap.palette <= civDat.palette)
			civDat.palette++;
	}
	else
	{
		civDat.palette = Random2(0) % 6; // [A] was % 5; use previously unused palette slot
	}

	lbody = car_cosmetics[model].colBox.vz;

	// check bounds
	if (IS_STRAIGHT_SURFACE(roadSeg))
	{
		int theta;
		int minDistAlong;
		int scDist;

		if (requestCopCar == 0)
		{
			scDist = lbody * 2;
			minDistAlong = lbody * 3;
		}
		else
		{
			scDist = lbody * 2;
			minDistAlong = 0;
		}

		if (roadInfo.straight->length <= (scDist + lbody) * 2) // don't spawn outside straight
			return 0;

		dx = randomLoc.vx - roadInfo.straight->Midx;
		dz = randomLoc.vz - roadInfo.straight->Midz;

		theta = roadInfo.straight->angle - ratan2(dx, dz);

		civDat.distAlongSegment = (roadInfo.straight->length / 2) + FIXEDH(RCOS(theta) * SquareRoot0(dx * dx + dz * dz));

		if (requestCopCar == 0)
		{
			if (civDat.distAlongSegment < minDistAlong)
				civDat.distAlongSegment = minDistAlong;

			if (roadInfo.straight->length - civDat.distAlongSegment < minDistAlong)
				civDat.distAlongSegment = roadInfo.straight->length - minDistAlong;
		}

		if (ROAD_LANE_DIR(roadInfo.straight, lane) == 0)
			dir = roadInfo.straight->angle;
		else
			dir = roadInfo.straight->angle + 2048U & 0xfff;
	}
	else if (IS_CURVED_SURFACE(roadSeg))
	{
		int minDistAlong;
		int segmentLen;

		currentAngle = ratan2(randomLoc.vx - roadInfo.curve->Midx, randomLoc.vz - roadInfo.curve->Midz);
		minDistAlong = 0;

		if (requestCopCar == 0)
		{
			if (roadInfo.curve->inside < 10)
				minDistAlong = 128;
			else if (roadInfo.curve->inside < 20)
				minDistAlong = 64;
			else
				minDistAlong = 32;
		}

		segmentLen = (roadInfo.curve->end - roadInfo.curve->start) - minDistAlong & 0xfff;

		if (roadInfo.curve->inside < 10)
			civDat.distAlongSegment = (currentAngle & 0xfffU) - roadInfo.curve->start & 0xf80;
		else if (roadInfo.curve->inside < 20)
			civDat.distAlongSegment = (currentAngle & 0xfffU) - roadInfo.curve->start & 0xfc0;
		else
			civDat.distAlongSegment = (currentAngle & 0xfffU) - roadInfo.curve->start & 0xfe0;
		
		if (civDat.distAlongSegment <= minDistAlong)
			civDat.distAlongSegment = minDistAlong;

		if (civDat.distAlongSegment >= segmentLen)
			civDat.distAlongSegment = segmentLen;

		if (ROAD_LANE_DIR(roadInfo.curve, lane) == 0)
			dir = civDat.distAlongSegment + roadInfo.curve->start + 1024;
		else
			dir = civDat.distAlongSegment + roadInfo.curve->start - 1024;

		curveLength = ((roadInfo.curve->end - roadInfo.curve->start & 0xfffU) * roadInfo.curve->inside * 11) / 7;

		if (lbody * 6 > curveLength) // don't spawn outside curve
			return 0;
	}

	// too many parked cars?
	if (civDat.thrustState == CIV_AI_THRUST_STOP && civDat.ctrlState == CIV_AI_CTRL_PARKED && numParkedCars >= maxParkedCars)
	{
		return 0;
	}

	if (dir == 0xffffff || lane < 0 || civDat.distAlongSegment < 0)
	{
		//CIV_STATE_SET_CONFUSED(newCar);
		return 0;
	}

	GetNodePos(roadInfo.straight, NULL, roadInfo.curve, civDat.distAlongSegment, NULL, &newCar->ai.c.targetRoute[0].x, &newCar->ai.c.targetRoute[0].z, lane);

	retDistSq = INT_MAX;
	pos[0] = newCar->ai.c.targetRoute[0].x;
	pos[2] = newCar->ai.c.targetRoute[0].z;
	pos[1] = randomLoc.vy;

#ifdef REDRIVER2_ENHANCED
	// On wide roads and bends the lane can be well beyond the sampled point.
	// Reject the placement before it consumes a slot for just one tick.
	if (normalTraffic && (distances.busy || IsDriver1City(GameLevel)) &&
		!distances.inCarRange(pos[0] - baseLoc.vx, pos[2] - baseLoc.vz))
		return 0;
#endif

	count = 0;

	for (carCnt = car_data; carCnt < &car_data[MAX_CARS]; ++carCnt)
	{
		if (carCnt->controlType != CONTROL_TYPE_NONE)
		{
			int dx, dy, dz;
			u_int sqDist;

			dy = randomLoc.vy - carCnt->hd.where.t[1];
			dy = ABS(dy);

			if (dy < 800)
			{
				dx = pos[0] - carCnt->hd.where.t[0];
				dz = pos[2] - carCnt->hd.where.t[2];

				// Both proximity tests fit inside this box. Squaring the full
				// distance between opposite sides of the ring can overflow.
				if (ABS(dx) >= 4096 || ABS(dz) >= 4096)
					continue;
				sqDist = dx * dx + dz * dz;

				if (sqDist < retDistSq)
					retDistSq = sqDist;

				// check if this car's route is too close to others
				if (sqDist < 9000000)
				{
					count++;

					if (count > closeEncounter)
						return 0;
				}
			}
		}
	}

	//if (retDistSq != 56)	// [A] This was decompiled wrong. Can't get the meaning for it
		distSq = retDistSq;

	if (distSq < (lbody * lbody * 8 * 8))
		return 0;

	civDat.surfInd = roadSeg;

	if (roadSeg < 0)
	{
		//CIV_STATE_SET_CONFUSED(newCar); // [A] not needed really before InitCar happens
		return 0;
	}

	civDat.angle = dir;
	InitCar(newCar, dir, &pos, CONTROL_TYPE_CIV_AI, model, 0, (char*)&civDat);

	// set the lane
	newCar->ai.c.currentLane = lane;

	if (minPingInDist == 666)
		limoId = newCar->id;

	if (newCar->ai.c.ctrlState == CIV_AI_CTRL_PARKED)
	{
		numParkedCars++;

		// parked car is going to unpark
		if (newCar->ai.c.thrustState == CIV_AI_THRUST_STOP)
			newCar->controlFlags |= CONTROL_FLAG_WAS_PARKED;
	}

	// cop car request done
	if (newCar->controlFlags & CONTROL_FLAG_COP)
	{
		requestCopCar = 0;
		numCopCars++;
	}

	numCivCars++;

	// init Cop
	if (newCar->controlFlags & CONTROL_FLAG_COP)
		PassiveCopTasks(newCar);

	PingOutCivsOnly = 0;

	// [A] REDRIVER2 always stores pings
	_CutRec_StorePingInfo(cookieCount, newCar->id);

	return newCar->id + 1;
}


// [D] [T]
void AttemptUnPark(CAR_DATA * cp)
{
	unsigned char oldLane;
	DRIVER2_ROAD_INFO roadInfo;

	InitCivState(cp, NULL);

	oldLane = cp->ai.c.currentLane;
	
	if(GetSurfaceRoadInfo(&roadInfo, cp->ai.c.currentRoad))
	{
		cp->ai.c.currentLane = CheckChangeLanes(roadInfo.straight, roadInfo.curve, cp->ai.c.targetRoute[0].distAlongSegment, cp, 0);

		if (oldLane == cp->ai.c.currentLane || ROAD_IS_AI_LANE(&roadInfo, cp->ai.c.currentLane) == 0)
		{
			// shut off. Unknown intention
			CIV_STATE_SET_CONFUSED(cp);
		}
	}
}

int sideMul = 10;
int collDat = 0;
int carnum = 0;
const int newAccel = 2000;

#ifdef REDRIVER2_ENHANCED
#define CORNER_LOOKAHEAD	9		// route nodes looked at
#define CORNER_SEGMENTS		3		// segments the heading change of a bend is measured over
#define CORNER_FULL_TURN	1024	// heading change (4096 = full turn) that needs the lowest speed
#define CORNER_SLOPE		30		// speed gained per 1000 units of distance before the bend: how late the car may brake

// the speed the car may carry now, so it can still take the sharpest bend of its route ahead: top on a straight,
// falling to the slowest road limit for a quarter turn; the allowed speed grows with the distance to the bend
static int CivCornerSpeed(CAR_DATA* cp, int top)
{
	CIV_ROUTE_ENTRY* n = cp->ai.c.pnode;
	int low = speedLimits[0], cap = top;
	int heading[CORNER_LOOKAHEAD + 1], dist = 0, i;

	if (n == NULL || !IS_NODE_VALID(cp, n))
		return top;

	heading[0] = cp->hd.direction;

	for (i = 1; i <= CORNER_LOOKAHEAD; i++)
	{
		CIV_ROUTE_ENTRY* next = GET_NEXT_NODE(cp, n);
		int dx = next->x - n->x, dz = next->z - n->z;
		int turn, speed, from = i > CORNER_SEGMENTS ? i - CORNER_SEGMENTS : 0;

		if (n->pathType == 127 || next->pathType == 127 || (dx == 0 && dz == 0))
			break;

		if (i == 1)
		{
			int cx = next->x - cp->hd.where.t[0], cz = next->z - cp->hd.where.t[2];
			dist = SquareRoot0(cx * cx + cz * cz);
		}
		else
			dist += SquareRoot0(dx * dx + dz * dz);

		heading[i] = ratan2(dx, dz);
		turn = ABS(((heading[i] - heading[from] + 2048) & 4095) - 2048);
		turn = MIN(turn, CORNER_FULL_TURN);
		speed = top - (top - low) * turn / CORNER_FULL_TURN + dist * CORNER_SLOPE / 1000;
		cap = MIN(cap, speed);
		n = next;
	}

	return MAX(cap, low);
}
#endif

// [D] [T]
int CivAccelTrafficRules(CAR_DATA * cp, int* distToNode)
{
	CAR_COSMETICS* car_cos;
	CAR_DATA* lcp;
	int tangent;
	int normal;
	int lbody;
	int wbody;

	car_cos = cp->ap.carCos;
	lbody = car_cos->colBox.vz;
	wbody = car_cos->colBox.vx;

	// why only first car must die?
	// P.S. it's the only one with the music
	if (cp->id == 1 && cp->ai.c.carMustDie == 1)
	{
		cp->ai.c.thrustState = CIV_AI_THRUST_STOP;
		cp->ai.c.ctrlState = CIV_AI_CTRL_DIED_WITH_MUSIC;
		cp->ai.c.carMustDie = 0;
	}

	switch (cp->ai.c.thrustState)
	{
		case CIV_AI_THRUST_ACCELERATE:
		{
			cp->ai.c.brakeLight = 0;

			if (cp->ai.c.ctrlNode)
			{
				int properVel;
				int brakeDist;

				if (!IS_NODE_VALID(cp, cp->ai.c.ctrlNode))
				{
					CIV_STATE_SET_CONFUSED(cp);
					return 0;
				}

				properVel = cp->hd.wheel_speed;
				brakeDist = (properVel * FIXEDH(properVel)) / (newAccel * 2);

				if (ABS(brakeDist) > *distToNode)
				{
					properVel -= 120000;
					brakeDist = *distToNode - lbody * 3;

					if (brakeDist < 0)
					{
						if (lbody * 3 - *distToNode > 2)
						{
							properVel /= *distToNode - lbody * 3;
						}
					}
					else if (brakeDist > 2)
					{
						properVel /= *distToNode - lbody * 3;
					}

					cp->ai.c.velRatio = properVel;
					cp->ai.c.thrustState = CIV_AI_THRUST_STOP_AT_NODE;
				}
			}


#ifdef REDRIVER2_ENHANCED
			// brake before bends, full push up to the driver's own speed
			if (SmartCar(cp))
			{
				int limit = MIN(cp->ai.c.maxSpeed, CivCornerSpeed(cp, cp->ai.c.maxSpeed));
				int v = FIXEDH(cp->hd.wheel_speed);

				if (v > limit + limit / 10)
					return -newAccel;

				if (v >= limit || limit <= 0)
					return newAccel >> 2;

				return newAccel * civDriverFactor[cp->id] / 100;
			}
#endif

			if (FIXEDH(cp->hd.wheel_speed) > cp->ai.c.maxSpeed)
				return newAccel >> 2;

			return newAccel;
		}
		case CIV_AI_THRUST_STOP_AT_NODE:
		{
			int properVel;
			int distToEnd;
			int accelRatio;

			if (cp->ai.c.ctrlState == CIV_AI_CTRL_PARKED || cp->ai.c.ctrlState == CIV_AI_CTRL_STOP_AT_NODE)
				distToEnd = 100;
			else
				distToEnd = lbody * 3;

			cp->ai.c.brakeLight = 1;

			if (cp->ai.c.ctrlNode != NULL && cp->ai.c.ctrlNode->pathType != 127)
			{
				if (cp->ai.c.ctrlState == CIV_AI_CTRL_WAIT_TRAFFIC_LIGHT && junctionLightsPhase[cp->ai.c.trafficLightPhaseId] == 3)
				{
					cp->ai.c.thrustState = CIV_AI_THRUST_ACCELERATE;
					cp->ai.c.ctrlNode = NULL;

					return newAccel;
				}

				if (*distToNode < distToEnd + 32) // [A] add some number to make Havana cops not getting stuck while yielding
				{
					if (cp->ai.c.ctrlState == CIV_AI_CTRL_YIELD_STRAIGHT)
					{
						cp->ai.c.thrustState = CIV_AI_THRUST_ACCELERATE;
						cp->ai.c.ctrlNode = NULL;

						return newAccel;
					}

					accelRatio = (-cp->hd.wheel_speed) / 4;

					cp->ai.c.thrustState = CIV_AI_THRUST_STOP;
				}
				else
				{
					if (cp->ai.c.ctrlState == CIV_AI_CTRL_YIELD_STRAIGHT)
					{
						properVel = (*distToNode - distToEnd) * cp->ai.c.velRatio + 70000;
					}
					else if (distToEnd < *distToNode)
					{
						properVel = cp->ai.c.velRatio * ((*distToNode - distToEnd) + 100);
					}
					else
					{
						properVel = 0;
					}

					accelRatio = ((properVel - cp->hd.wheel_speed) * newAccel) / 15;
				}

				if (IS_NODE_VALID(cp, cp->ai.c.ctrlNode))
				{
					if (accelRatio <= newAccel)
					{
						if (accelRatio < newAccel * -2)
							return newAccel * -2;
						else
							return accelRatio;
					}

					return newAccel;
				}
			}

			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}
		case CIV_AI_THRUST_STOP:
		{
			break;
		}
		case 5:	// unused state
		case CIV_AI_THRUST_YIELD:
		{
			int distToObstacle;
			int checkObstDist;
			int carDir;
			int dx, dz;

			cp->ai.c.brakeLight = 1;

			if (cp->ai.c.ctrlState == CIV_AI_CTRL_YIELD_TURN)
				checkObstDist = 2048;
			else
				checkObstDist = 512;

			carDir = cp->hd.direction;
			distToObstacle = 0x7fffff;
#ifdef REDRIVER2_ENHANCED
			civYieldCar[cp->id] = 0;
#endif

			lcp = &car_data[MAX_CARS-1];
			while (lcp >= car_data)
			{
				if (lcp->ai.c.thrustState != CIV_AI_THRUST_STOP &&
					lcp->ai.c.ctrlState != CIV_AI_CTRL_YIELD_TURN &&		// [A] don't check cars that are yielding
					lcp != cp && 
					lcp->controlType != CONTROL_TYPE_NONE)
				{
					dx = lcp->hd.where.t[0] - cp->hd.where.t[0];
					dz = lcp->hd.where.t[2] - cp->hd.where.t[2];

					tangent = FIXEDH(dx * RSIN(carDir) + dz * RCOS(carDir));
					normal  = FIXEDH(dx * RCOS(carDir) - dz * RSIN(carDir));

					if (tangent > 0)
					{
						// keep it 6. Does work alright
						if (ABS(normal) < wbody * sideMul * 6 && tangent < distToObstacle)
						{
							distToObstacle = tangent;
						}
#ifdef REDRIVER2_ENHANCED
						// is everything it gives way to standing still? -1 once a moving car is in the way
						if (ABS(normal) < wbody * sideMul * 6 && tangent <= checkObstDist && civYieldCar[cp->id] >= 0)
							civYieldCar[cp->id] = ABS(FIXEDH(lcp->hd.wheel_speed)) < 3 ? 1 : -1;
#endif
					}
				}
				lcp--;
			}

			if (distToObstacle <= checkObstDist)
			{
				int speed;
				speed = (-cp->hd.wheel_speed) / 4; // is that a brake dist?

				if (speed <= newAccel)
				{
					if (speed < newAccel * -2)
						return newAccel * -2;
					else
						return speed;
				}

				return newAccel;
			}

			cp->ai.c.ctrlState = CIV_AI_CTRL_DRIVE;
			cp->ai.c.thrustState = CIV_AI_THRUST_ACCELERATE;
			cp->ai.c.ctrlNode = 0;

			return newAccel;
		}
		default:
		{
			CIV_STATE_SET_CONFUSED(cp);
			return 0;
		}
	}

	// switch lights
	switch (cp->ai.c.ctrlState)
	{
		case CIV_AI_CTRL_WAIT_TRAFFIC_LIGHT:
			if (junctionLightsPhase[cp->ai.c.trafficLightPhaseId] == 3)
				cp->ai.c.thrustState = CIV_AI_THRUST_ACCELERATE;
		case 2:	// unused state
			cp->ai.c.brakeLight = 1;
			return 0;
		case 3:	// unused state
			cp->ai.c.thrustState = 5;
			cp->ai.c.brakeLight = 1;
			break;
		case CIV_AI_CTRL_YIELD_TURN:
			cp->ai.c.thrustState = CIV_AI_THRUST_YIELD;
			cp->ai.c.brakeLight = 1;
			break;
		default:
			cp->ai.c.brakeLight = 0;
			break;
	}

	return 0;
}

int brakeLength[MAX_CARS];

int CAR_PAUSE_START = 100;
static CAR_DATA(*horncarflag[2]) = { 0 };
static u_char hornchanflag[2] = { 0 };

// [D] [T]
void SetUpCivCollFlags(void)
{
	CAR_DATA* cp0;
	CAR_DATA* cp1;
	CAR_COSMETICS* car0_cos;
	CAR_COSMETICS* car1_cos;
	SVECTOR boxDisp;
	int cp0Length;
	int cp0Computed;
	int i;

	CDATA2D cd[2];

	ClearMem((char*)brakeLength, sizeof(brakeLength));
#ifdef REDRIVER2_ENHANCED
	ClearMem((char*)brakeLeadSpeed, sizeof(brakeLeadSpeed));
	ClearMem((char*)brakeLeadCar, sizeof(brakeLeadCar));
#endif

	for (cp0 = &car_data[MAX_CARS - 1]; cp0 >= car_data; cp0--)
	{
		int extraLength;
		int cp0BrakeLength;

		if (cp0->controlType != CONTROL_TYPE_CIV_AI)
		{
			continue;
		}

		extraLength = FIXEDH(cp0->hd.wheel_speed);

		if (cp0->wheel_angle < 61)
		{
#ifdef REDRIVER2_ENHANCED
			// a smart car looks farther ahead (20 steps of travel) so it can keep its time gap
			extraLength *= SmartCar(cp0) ? 20 : 13;
#else
			extraLength *= 13;
#endif
		}
		else
			extraLength *= 4;

		extraLength = ABS(extraLength);

		car0_cos = cp0->ap.carCos;
		cp0Length = car0_cos->colBox.vz;

		cd[0].length[0] = cp0Length + extraLength + 93;
		cd[0].x.vx = cp0->hd.where.t[0];
		cd[0].x.vy = cp0->hd.where.t[1];
		cd[0].x.vz = cp0->hd.where.t[2];

		cp0Computed = 0;
		cp0BrakeLength = brakeLength[cp0->id];

		for (cp1 = &car_data[MAX_CARS];  cp1 >= car_data; cp1--)
		{
			int dist, isTanner;
			int brake, boxOverlap;

			if (cp1->controlType == CONTROL_TYPE_NONE || cp1 == cp0)
			{
				continue;
			}

			car1_cos = cp1->ap.carCos;

			isTanner = 0;
			if (CAR_INDEX(cp1) == TANNER_COLLIDER_CARID)
			{
				if (MainPlayer.playerType != PLAYER_TYPE_PEDESTRIAN)
				{
					continue;
				}
						
				cd[1].length[0] = 60;
				cd[1].length[1] = 60;
				cd[1].x.vx = MainPlayer.pos[0];
				cd[1].x.vy = MainPlayer.pos[1];
				cd[1].x.vz = MainPlayer.pos[2];
				cd[1].theta = MainPlayer.dir;

				isTanner = 1;
			}
			else
			{
				cd[1].length[0] = car1_cos->colBox.vz;
				cd[1].length[1] = car1_cos->colBox.vx;
				cd[1].x.vx = cp1->hd.oBox.location.vx;
				cd[1].x.vy = cp1->hd.oBox.location.vy;
				cd[1].x.vz = cp1->hd.oBox.location.vz;
				cd[1].theta = cp1->hd.direction;
			}

			dist = ((cd[0].length[0] + cd[1].length[0]) * 3) / 2;

			if (ABS(cd[0].x.vx - cd[1].x.vx) >= dist ||
				ABS(cd[0].x.vz - cd[1].x.vz) >= dist ||
				ABS(cd[0].x.vy - cd[1].x.vy) >= 500)
			{
				continue;
			}

			if (cp0Computed == 0)
			{
				cd[0].length[1] = car0_cos->colBox.vx;
				cd[0].theta = cp0->hd.direction;

				gte_SetRotMatrix(&cp0->hd.where.m);
				gte_SetTransMatrix(&cp0->hd.where.m);

				boxDisp.vx = -car0_cos->cog.vx;
				boxDisp.vy = -car0_cos->cog.vy;
				boxDisp.vz = (extraLength - car0_cos->cog.vz) + 93;

				gte_ldv0(&boxDisp);
				gte_rtv0tr();
				gte_stlvnl(&cd[0].x);
				cp0Computed = 1;
			}

			// do overlap test between boxes
			if (!bcollided2d(cd, &boxOverlap))
			{
				continue;
			}

			brake = MAX(1, (cd[0].length[0] - cp0Length) - boxOverlap);

			if (cp0BrakeLength == 0 || brake < cp0BrakeLength)
			{
				cp0BrakeLength = brake;
				brakeLength[cp0->id] = cp0BrakeLength;
#ifdef REDRIVER2_ENHANCED
				// the car ahead only counts as moving when it drives the same way (crossing or oncoming cars are obstacles)
				brakeLeadSpeed[cp0->id] = (!isTanner && ABS(DIFF_ANGLES(cp0->hd.direction, cp1->hd.direction)) < 512) ? FIXEDH(cp1->hd.wheel_speed) : 0;
				brakeLeadCar[cp0->id] = isTanner ? 0 : CAR_INDEX(cp1) + 1;
#endif
			}

			// don't do anything further when it tries to park
			if (cp0->ai.c.thrustState == CIV_AI_THRUST_STOP)
			{
				continue;
			}

			// wait for Tanner to get into car
			if (isTanner)
			{
				cp0->ai.c.carPauseCnt = CAR_PAUSE_START;
			}

			// do horns
			// horn to player and chased cars (except Steal the Ambulance)
			if (cp0->ai.c.thrustState != CIV_AI_THRUST_STOP &&
				(isTanner || cp1->controlType == CONTROL_TYPE_PLAYER || cp1->controlType == CONTROL_TYPE_CUTSCENE && gCurrentMissionNumber != 26 && ProxyBar.active == 0))
			{
				int dont;
				int rnd;
				rnd = Random2(0);

				dont = 0;

				for (i = 0; i < 2; i++)
				{
					if (horncarflag[i] == cp0)
					{
						dont = 1;
						break;
					}
				}

				if (dont)
				{
					continue;
				}

				for (i = 0; i < 2; i++) 
				{
					if (hornchanflag[i] == 0)
					{
						int sample;

						hornchanflag[i] = GetFreeChannel();
						SpuSetVoiceAR(hornchanflag[i], 27);

						sample = GetCarBankSample(cp0->ap.model);

						// [A] use tracking sound
						Start3DTrackingSound(hornchanflag[i], SOUND_BANK_CARS, sample * 3 + 2, 
							(VECTOR*)cp0->hd.where.t,
							(LONGVECTOR3*)cp0->st.n.linearVelocity);
								
						SetChannelVolume(hornchanflag[i], -2000, 0);

						horncarflag[i] = cp0;

						channels[hornchanflag[i]].time += rnd - (rnd / 30) * 30;
						break;
					}
				}
			}
		} // for cp1
	} // for cp0

	// clear on timeout
	for (i = 0; i < 2; i++)
	{
		if (hornchanflag[i] != 0 && channels[hornchanflag[i]].time == 0)
		{
			horncarflag[i] = NULL;
			hornchanflag[i] = 0;

			SpuSetVoiceAR(0, 35);
		}
	}
}

// [D] [T]
int CivAccel(CAR_DATA * cp)
{
	CIV_ROUTE_ENTRY* node;
	int distToNode;
	int ret;

	node = cp->ai.c.ctrlNode;
	carnum = CAR_INDEX(cp);

	if (node == NULL || cp->ai.c.thrustState == CIV_AI_THRUST_STOP)
	{
		distToNode = -1;
	}
	else
	{
		int dx, dz;
		dx = cp->hd.where.t[0] - node->x;
		dz = cp->hd.where.t[2] - node->z;

		distToNode = SquareRoot0(dx * dx + dz * dz);
	}

	if (cp->ai.c.thrustState != CIV_AI_THRUST_STOP && node && node->pathType == 127)
	{
		distToNode = -distToNode;
	}

	ret = CivAccelTrafficRules(cp, &distToNode);

	if (cp->ai.c.thrustState != CIV_AI_THRUST_STOP)
	{
		int lbd2;
		int lbody;
		int tmpret;
		int brakeDist;

		collDat = brakeLength[cp->id];

#ifdef REDRIVER2_ENHANCED
		// a jammed car barging through, or one going round a standing car: that car does not stop it, other cars still do
		if (civBargeLeft[cp->id] > 0 || (civSwerveLeft[cp->id] > 0 && brakeLeadCar[cp->id] == civSwerveCar[cp->id] + 1))
			collDat = 0;
#endif

		lbody = cp->ap.carCos->colBox.vz;

		// brake in front of obstacles
		if (collDat != 0)
		{
			int sf, c1, c2;
			sf = lbody / 2;

			if (collDat < lbody * 2)
			{
				if (/*lbody * 2 < collDat &&*/ sf <= collDat)	// [A] ancient bug fix
				{
					sf = sf - lbody * 2;
					tmpret = ((collDat + lbody * -2) * -100) / sf + 100;
				}
				else if (sf < collDat && (lbody / 4) <= collDat)
				{
					c2 = (lbody / 4) - sf;
					tmpret = ((collDat - sf) * -300) / c2 + 400;
				}
				else
				{
					tmpret = 100;
				}
			}
			else
			{
				tmpret = 0;
			}

			tmpret = (newAccel * tmpret) / 100;
			brakeDist = (-cp->hd.wheel_speed) / 4;

			if (tmpret >= brakeDist)
			{
				if (brakeDist < tmpret * -2)
					tmpret *= -2;
				else
					tmpret = brakeDist;
			}

			if (ret > tmpret)
				ret = tmpret;

#ifdef REDRIVER2_ENHANCED
			// car following (Intelligent Driver Model): the wanted gap grows with the own speed and with the speed difference
			// to the car ahead, brake from the ratio of wanted to real gap (1.8 = 2 * sqrt(a * b) in units per step^2)
			if (SmartCar(cp))
			{
				int v = FIXEDH(cp->hd.wheel_speed);
				int closing = v - brakeLeadSpeed[cp->id];

				if (v > 0 && closing > 0)
				{
					int headway = civHasty[cp->id] ? 18 * 7 / 10 : 18;		// wanted time gap: 0.6 s, a hasty driver 0.4 s
					long long wanted = lbody / 4 + (long long)v * headway + (long long)v * closing * 10 / 18;
					float ratio = (float)wanted / MAX(collDat, 1);

					if (ratio > 1.0f)
						tmpret = ratio * ratio >= 3.0f ? newAccel * -2 : (int)(newAccel * (1.0f - ratio * ratio));
					else
						tmpret = newAccel;

					if (ret > tmpret)
						ret = tmpret;
				}
			}
#endif
		}

		// stop car if interrupted by pedestrian Tanner
		if (cp->ai.c.carPauseCnt > 0 && collDat == 0)
		{
			int spd;
			spd = cp->hd.wheel_speed;

			if (ABS(FIXEDH(spd)) < 3)
			{
				ret = (-spd) / 4;
				cp->ai.c.carPauseCnt -= 1;
			}
		}

#ifdef REDRIVER2_ENHANCED
		// creep past the standing car
		if (civSwerveLeft[cp->id] > 0 && FIXEDH(cp->hd.wheel_speed) > speedLimits[0] / 2 && ret > -cp->hd.wheel_speed / 8)
			ret = -cp->hd.wheel_speed / 8;
#endif
	}

	return ret;
}

// [D] [T]
int CivFindStation(CAR_DATA * cp)
{

	int loop;
	int square;
	CIV_ROUTE_ENTRY* currentNode;
	CIV_ROUTE_ENTRY* retNode;
	CIV_ROUTE_ENTRY* rep;
	int dz;
	int dx;

	int sz;
	int sx;

	int cx;
	int cz;
	int stepsize;
	int i;

	cx = cp->hd.where.t[0];
	cz = cp->hd.where.t[2];

	loop = cp->ai.c.currentNode - 1;

	currentNode = cp->ai.c.targetRoute;
	rep = currentNode;
	while (loop >= 0)
	{
		currentNode = rep = GET_NEXT_NODE(cp, rep);
		loop--;
	}

	do {
		retNode = GET_NEXT_NODE(cp, currentNode);

		if (retNode == NULL)
			break;

		sx = currentNode->x;
		sz = currentNode->z;

		dx = retNode->x - sx;
		dz = retNode->z - sz;

		square = dx * dx + dz * dz;

		if (square < 0)
			break;

		square = SquareRoot0(square);
		if (square > 0)
		{
			stepsize = ((cx - sx) * dx + (cz - sz) * dz) / square;

			if (stepsize < square)
			{
				cp->ai.c.pnode = currentNode;
				return stepsize;
			}
		}

		currentNode = retNode;
		cp->ai.c.currentNode = GET_NODE_ID(cp, currentNode);

		i = 1;
		do
		{
			if (GET_NEXT_NODE(cp, retNode + i)->pathType == 127)
				CreateNewNode(cp);

			i++;
		} while (i < 4);
	} while (true);

	CIV_STATE_SET_CONFUSED(cp);

	return 0;
}

// [D] [T]
int CivFindPointOnPath(CAR_DATA * cp, int station, VECTOR * ppoint)
{
	int stepSize;
	CIV_ROUTE_ENTRY* start;
	CIV_ROUTE_ENTRY* currentNode;
	CIV_ROUTE_ENTRY* retNode;
	int dx, dz;
	int sx, sz;

	start = cp->ai.c.pnode;

	if (start)
	{
		currentNode = start;

		do {
			retNode = currentNode + 1;

			if (cp->ai.c.targetRoute + 13 <= retNode)	// [A] there was reflections bug?
				retNode = currentNode - 12;

			if (retNode == NULL || retNode && retNode->pathType == 127)
			{
				ppoint->vx = currentNode->x;
				ppoint->vz = currentNode->z;

				return 1;
			}

			sx = currentNode->x;
			sz = currentNode->z;

			dx = retNode->x - sx;
			dz = retNode->z - sz;
			stepSize = SquareRoot0(dx * dx + dz * dz);

			// advance
			if (station < stepSize)
			{
				if (station < 0)
					station = 0;

				if (stepSize < 4096)
				{
					ppoint->vx = sx + (dx * station) / stepSize;
					ppoint->vz = sz + (dz * station) / stepSize;
				}
				else
				{
					stepSize /= 16;

					ppoint->vx = sx + FIXEDH(((dx * 256) / stepSize) * station);
					ppoint->vz = sz + FIXEDH(((dz * 256) / stepSize) * station);
				}

				return 1;
			}

			station -= stepSize;
			currentNode = retNode;

		} while (retNode != start);
	}

	CIV_STATE_SET_CONFUSED(cp);

	return 0;
}

const int checkFrames = 20;
const int maxSteer = 512;

// [D] [T] [A] - removed copying of car. Still works okay
int CivSteerAngle(CAR_DATA* cp)
{
	CIV_ROUTE_ENTRY* startNode;
	short lbody;
	CIV_ROUTE_ENTRY* retNode;
	CIV_ROUTE_ENTRY* crLoc;
	VECTOR locPath;
	VECTOR pathPoint;
	int i;

	pathPoint.vx = 0;
	pathPoint.vy = 0;
	pathPoint.vz = 0;

	startNode = cp->ai.c.pnode;

	lbody = cp->ap.carCos->colBox.vz;

	// we need 3 nodes, try making them in each different frame
	i = 0;
	do
	{
		if (GET_NEXT_NODE(cp, startNode + i)->pathType == 127)
		{
			if (CreateNewNode(cp) == 0)
			{
				CIV_STATE_SET_CONFUSED(cp);
				return 0;
			}
		}
		i++;
	} while (i < 4);

	if (startNode->pathType != 127)
	{
		retNode = GET_NEXT_NODE(cp, cp->ai.c.pnode);

		if (retNode->pathType != 127)
		{
			int station;
			station = CivFindStation(cp);

			crLoc = cp->ai.c.pnode;

			if (crLoc->pathType != 127)
			{
				retNode = GET_NEXT_NODE(cp, cp->ai.c.pnode);

				if (retNode->pathType != 127)
				{
					CIV_ROUTE_ENTRY* cr;

					int ret;
					int dx, dz;
					CivFindPointOnPath(cp, station + FIXEDH(cp->hd.wheel_speed) * checkFrames + lbody, &pathPoint);

#ifdef REDRIVER2_ENHANCED
					// going round a standing car: aim beside the lane, back to the lane over the last steps
					if (civSwerveLeft[cp->id] > 0)
					{
						int fade = MIN(civSwerveLeft[cp->id], CIV_SWERVE_FADE);
						pathPoint.vx += civSwerveX[cp->id] * fade / CIV_SWERVE_FADE;
						pathPoint.vz += civSwerveZ[cp->id] * fade / CIV_SWERVE_FADE;
					}
#endif

					dx = pathPoint.vx - cp->hd.where.t[0];
					dz = pathPoint.vz - cp->hd.where.t[2];

					ret = DIFF_ANGLES(cp->hd.direction, ratan2(dx, dz)); // ((ratan2(dx, dz) - cp->hd.direction) + 2048U & 0xfff) - 2048;

					if (ret < -maxSteer)
						ret = -maxSteer;
					else if (ret > maxSteer)
						ret = maxSteer;

					// invalidate old nodes
					cr = startNode;
					while (cr != cp->ai.c.pnode)
					{
						cr->pathType = 127;

						// invalidate current turn node
						if (cp->ai.c.turnNode == GET_NODE_ID(cp, cr))
							cp->ai.c.turnNode = -1;

						cr = GET_NEXT_NODE(cp, cr);
					}

					return ret;
				}
			}
		}
	}

	CIV_STATE_SET_CONFUSED(cp);
	return 0;
}

static void FinishRoadblock()
{
	requestRoadblock = 0;
	roadblockDelay = roadblockDelayDiff[gCopDifficultyLevel] + (Random2(0) & 0xff);
	roadblockCount = roadblockDelay;
	PlaceRoadBlockCops();
}

static void ClearRoadblockSpot(CAR_DATA& cruiser, const VECTOR& position)
{
	const auto& box = cruiser.ap.carCos->colBox;
	if (QuickBuildingCollisionCheck((VECTOR*)cruiser.hd.where.t, cruiser.hd.direction, box.vz, box.vx, 0x14))
		PingOutCar(&cruiser);

	for (int i = MAX_CARS - 1; i >= 0; --i)
	{
		CAR_DATA* car = &car_data[i];
		if (car->controlType == CONTROL_TYPE_NONE || IS_ROADBLOCK_CAR(car))
			continue;
		const int64_t dx = int64_t(car->hd.where.t[0]) - position.vx;
		const int64_t dz = int64_t(car->hd.where.t[2]) - position.vz;
		if (dx * dx + dz * dz < 600 * 600)
			PingOutCar(car);
	}
}

void CreateRoadblock(void)
{
	VECTOR startPos, endPos, currentPos;
	VECTOR baseLoc, randomLoc;
	DRIVER2_CURVE* crv;
	DRIVER2_STRAIGHT* str;

	int dx, dz;
	int laneNo;
	int distAlongSegment;
	int numLanes;
	int externalCopModel;
	int noMoreCars;
	int angle;
	int dir;
	int lbody;
	int delta;
	int dir2NextRow;

	int newSlot;

	crv = NULL;
	str = NULL;

	noMoreCars = 0;
	distAlongSegment = -5;
	lbody = car_cosmetics[3].colBox.vz;
	externalCopModel = residentCarModels[3];

	// [A] use player instead of car
	dir = MainPlayer.dir;
	
	baseLoc.vx = MainPlayer.pos[0];
	baseLoc.vy = MainPlayer.pos[1];
	baseLoc.vz = MainPlayer.pos[2];
	currentPos.vy = baseLoc.vy;

	angle = 0;

	// scan for roads
	do {
		int dx, dz;
		
		if (requestCopCar != 0)
		{
			dx = RSIN(dir + angle) * PINGIN_DIST_WANTED_MULT;
			dz = RCOS(dir + angle) * PINGIN_DIST_WANTED_MULT;
		}
		else
		{
			dx = RSIN(dir + angle) * PINGIN_DIST_MULT;
			dz = RCOS(dir + angle) * PINGIN_DIST_MULT;
		}

		roadblockLoc.vx = baseLoc.vx + FIXEDH(dx) * 2048;
		roadblockLoc.vz = baseLoc.vz + FIXEDH(dz) * 2048;

		roadSeg = RoadInCell(&roadblockLoc);

#ifdef REDRIVER2_ENHANCED
		if (Driver1Story::nearRoadblockDestination(roadblockLoc.vx, roadblockLoc.vz, 0))
			roadSeg = -1;
#endif
		if (IS_STRAIGHT_SURFACE(roadSeg) || IS_CURVED_SURFACE(roadSeg))
			break;

		if (requestCopCar != 0)
		{
			dx = RSIN(dir - angle) * PINGIN_DIST_WANTED_MULT;
			dz = RCOS(dir - angle) * PINGIN_DIST_WANTED_MULT;
		}
		else
		{
			dx = RSIN(dir - angle) * PINGIN_DIST_MULT;
			dz = RCOS(dir - angle) * PINGIN_DIST_MULT;
		}

		roadblockLoc.vx = baseLoc.vx + FIXEDH(dx) * 2048;
		roadblockLoc.vz = baseLoc.vz + FIXEDH(dz) * 2048;

		roadSeg = RoadInCell(&roadblockLoc);

#ifdef REDRIVER2_ENHANCED
		if (Driver1Story::nearRoadblockDestination(roadblockLoc.vx, roadblockLoc.vz, 0))
			roadSeg = -1;
#endif
		if (IS_STRAIGHT_SURFACE(roadSeg) || IS_CURVED_SURFACE(roadSeg))
			break;

		// FIXME: there must be some computed constant
		if (requestCopCar != 0)
			angle += 73;
		else
			angle += 93;

	} while (angle < 2048);

	// no suitable road found
	if (!IS_STRAIGHT_SURFACE(roadSeg) && !IS_CURVED_SURFACE(roadSeg))
		return;

	if (IS_STRAIGHT_SURFACE(roadSeg))
	{
		int segmentLen;
		str = GET_STRAIGHT(roadSeg);

		dx = roadblockLoc.vx - str->Midx;
		dz = roadblockLoc.vz - str->Midz;

		segmentLen = str->length;
		distAlongSegment = (str->length / 2) + FIXEDH(RCOS(str->angle - ratan2(dx, dz)) * SquareRoot0(dx * dx + dz * dz));

		if (segmentLen < lbody * 6)
			return;

		if (distAlongSegment < lbody * 3)
			distAlongSegment = lbody * 3;

		if ((segmentLen - distAlongSegment) < lbody * 3)
			distAlongSegment = segmentLen - lbody * 3;

		numLanes = ROAD_WIDTH_IN_LANES(str);
	}
	else if(IS_CURVED_SURFACE(roadSeg))
	{
		int theta;
		int segmentLen;
		int minDistAlong;
		crv = GET_CURVE(roadSeg);

		// check if not outside the curve
		if (((crv->end - crv->start & 0xfffU) * crv->inside * 11) / 7 < lbody * 6)
			return;

		currentAngle = ratan2(roadblockLoc.vx - crv->Midx, roadblockLoc.vz - crv->Midz);
		
		if(crv->inside < 10)
			minDistAlong = 128;
		else if (crv->inside < 20)
			minDistAlong = 64;
		else
			minDistAlong = 32;

		theta = (currentAngle & 0xfffU) - crv->start;
		
		if(crv->inside < 10)
			distAlongSegment = theta & 0xf80;
		else if (crv->inside < 20)
			distAlongSegment = theta & 0xfc0;
		else
			distAlongSegment = theta & 0xfe0;
		
		segmentLen = (crv->end - crv->start) - minDistAlong & 0xfff;

		if (distAlongSegment >= segmentLen)
			distAlongSegment = segmentLen;

		numLanes = ROAD_WIDTH_IN_LANES(crv);
	}

	GetNodePos(str, NULL, crv, distAlongSegment, NULL, (int*)&startPos.vx, (int*)&startPos.vz, 0);

	GetNodePos(str, NULL, crv, distAlongSegment, NULL, (int*)&endPos, (int*)&endPos.vz, numLanes - 1);

	dir2NextRow = ratan2(endPos.vx - startPos.vx, endPos.vz - startPos.vz);
#ifdef REDRIVER2_ENHANCED
	if (IsDriver1City(GameLevel))
	{
		const VECTOR centre{(startPos.vx + endPos.vx) / 2, baseLoc.vy, (startPos.vz + endPos.vz) / 2};
		if (Driver1::placeRoadblock(centre, dir2NextRow, numLanes / 2, externalCopModel))
			FinishRoadblock();
		else
		{
			// Keep civilian spawning active while waiting for traffic to clear.
			requestRoadblock = 0;
			roadblockCount = 30;
		}
		return;
	}
#endif

	delta = 256;
	while (delta < numLanes * 512)
	{
		laneNo = (delta >> 9);
		
		currentPos.vx = startPos.vx + FIXEDH(delta * RSIN(dir2NextRow));
		currentPos.vz = startPos.vz + FIXEDH(delta * RCOS(dir2NextRow));

		if((str && ROAD_IS_AI_LANE(str, laneNo) || crv && ROAD_IS_AI_LANE(crv, laneNo)) && 
			CellEmpty(&currentPos, lbody))
		{
			newSlot = CreateStationaryCivCar(dir2NextRow + (Random2(0) * 0x10001 >> (laneNo) & 0x3ffU) - 512, 0, 0, (LONGVECTOR4 *)&currentPos, externalCopModel, 0, 2);

			if (newSlot == -1)
			{
				noMoreCars = 1;
				break;
			}

			ClearRoadblockSpot(car_data[newSlot], currentPos);
		}

		delta += 1024;
	}

	// try making additional cars
	if (!noMoreCars && gCopDifficultyLevel != 0)
	{
		int faceDir;
		int deltaAngle;
		int theta;
		int numSpareCars;
		int numSpots;
		int count;
		int numCarsToAdd;
		int px, pz;
		
		if (ratan2(baseLoc.vx - startPos.vx, baseLoc.vz - startPos.vz) - dir2NextRow & 0xfff < 2048)
			deltaAngle = -1024;
		else
			deltaAngle = 1024;

		if (gCopDifficultyLevel == 1)
			faceDir = dir2NextRow - deltaAngle;
		else
			faceDir = dir2NextRow;

		theta = dir2NextRow + deltaAngle;
		px = startPos.vx + FIXEDH(RSIN(theta) * 1500);
		pz = startPos.vz + FIXEDH(RCOS(theta) * 1500);
	
		numSpareCars = (maxCivCars - numCivCars) + 2;
		numSpots = numLanes / 2 - 1;

		numCarsToAdd = numSpots;

		if (numCarsToAdd > numSpareCars)
			numCarsToAdd = numSpareCars;

		count = 0;
		while (count < numCarsToAdd)
		{
			delta = ((numSpots * (count * 2 + 1)) / (numCarsToAdd * 2)) * 1024 + 768;

			currentPos.vx = px + FIXEDH(delta * RSIN(dir2NextRow));
			currentPos.vz = pz + FIXEDH(delta * RCOS(dir2NextRow));

			newSlot = CreateStationaryCivCar(faceDir + (Random2(0) * 0x10001 >> (delta >> 9 & 0x1fU) & 0x3ffU) - 512, 0, 0, (LONGVECTOR4 *)&currentPos, externalCopModel, 0, 2);

			if (newSlot == -1)
				break;

			ClearRoadblockSpot(car_data[newSlot], currentPos);

			count++;
		}
	}

	FinishRoadblock();
}


#ifdef REDRIVER2_ENHANCED
#define CIV_REVERSE_STEPS		60		// 2 s standing still although the car wants to drive: go round or back up
#define CIV_REVERSE_LENGTH		30		// steps a stuck car backs up
#define CIV_SWERVE_STEPS		150		// 5 s at most to get past a standing car
#define CIV_SWERVE_MAX_WIDTHS	6		// no detour wider than this many own half widths beside the lane
#define CIV_SWERVE_PLAYER_WAIT	300		// a standing player car may wait at a light: 10 s before going round it
#define CIV_SWERVE_RETRY		15		// steps between tries to find a way round
#define CIV_SWERVE_GIVE_UP		45		// steps without moving while going round: give up, the next rung backs up
#define CIV_SWERVE_OBJECT_STEPS	60		// going round a lamp post or a wall corner takes this long
#define JAM_BARGE_STEPS			900		// 30 s: a car stuck in a gridlock yields no more and ignores the cars in front for a moment
#define JAM_BARGE_LENGTH		90
#define JAM_PLAYER_RANGE		2000	// no barging next to the player, it would ram the player car

// nothing close behind the car, so it can back up
static int CivClearBehind(CAR_DATA* cp)
{
	int sx = RSIN(cp->hd.direction), cx = RCOS(cp->hd.direction);
	int reach = cp->ap.carCos->colBox.vz * 4;

	for (CAR_DATA* other = car_data; other < &car_data[MAX_CARS]; other++)
	{
		int dx, dz, along, side;

		if (other == cp || other->controlType == CONTROL_TYPE_NONE)
			continue;

		dx = other->hd.where.t[0] - cp->hd.where.t[0];
		dz = other->hd.where.t[2] - cp->hd.where.t[2];
		along = -FIXEDH(dx * sx + dz * cx);		// distance behind the car
		side = FIXEDH(dx * cx - dz * sx);

		if (along > 0 && along < reach && ABS(side) < cp->ap.carCos->colBox.vx * 2)
			return 0;
	}

	return 1;
}

// nothing at (x, z) a car could hit: no building or object and no other car (except the one it goes round) close by
static int CivSpotFree(CAR_DATA* cp, CAR_DATA* ignore, int x, int z, int radius)
{
	VECTOR pos;

	pos.vx = x;
	pos.vy = cp->hd.where.t[1];
	pos.vz = z;

	if (!CellAtPositionEmpty(&pos, radius))
		return 0;

	for (CAR_DATA* other = car_data; other < &car_data[MAX_CARS]; other++)
	{
		int dx, dz;

		if (other == cp || other == ignore || other->controlType == CONTROL_TYPE_NONE)
			continue;

		dx = other->hd.where.t[0] - x;
		dz = other->hd.where.t[2] - z;

		if (ABS(dx) < radius * 3 && ABS(dz) < radius * 3 && dx * dx + dz * dz < radius * radius * 9)
			return 0;
	}

	return 1;
}

// the wait state is set long before the stop line, as soon as the route reaches a junction with lights
static int CivWaitsForLight(CAR_DATA* cp)
{
	return cp->ai.c.ctrlState == CIV_AI_CTRL_WAIT_TRAFFIC_LIGHT && cp->ai.c.ctrlNode != NULL && cp->ai.c.ctrlNode->pathType != 127 &&
		junctionLightsPhase[cp->ai.c.trafficLightPhaseId] != 3;
}

// a standing car in front that is not queuing or waiting at a light; face to face only the lower index acts,
// else both would swerve into each other
static CAR_DATA* CivStandingBlocker(CAR_DATA* cp)
{
	CAR_DATA* lead;

	if (brakeLeadCar[cp->id] == 0 || brakeLeadCar[cp->id] > MAX_CARS)
		return NULL;

	lead = &car_data[brakeLeadCar[cp->id] - 1];

	if (ABS(FIXEDH(lead->hd.wheel_speed)) >= 3 || lead->controlType == CONTROL_TYPE_NONE)
		return NULL;

	if (lead->controlType != CONTROL_TYPE_CIV_AI)
		return lead;

	if (ABS(DIFF_ANGLES(cp->hd.direction, lead->hd.direction)) > 1536)
		return lead->id > cp->id ? lead : NULL;

	if (brakeLength[lead->id] != 0 || lead->ai.c.carPauseCnt > 0 ||
		CivWaitsForLight(lead) || lead->ai.c.ctrlState == CIV_AI_CTRL_STOP_AT_NODE ||
		lead->ai.c.ctrlState == CIV_AI_CTRL_YIELD_TURN || lead->ai.c.ctrlState == CIV_AI_CTRL_YIELD_STRAIGHT)
		return NULL;

	return lead;
}

// smaller detour side first; oncoming cars both keep right so they pass each other instead of meeting again
static int CivTrySwerve(CAR_DATA* cp, CAR_DATA* obstacle, int ox, int oz, int halfAcross, int halfAlong, int oncoming, int steps)
{
	int id = cp->id;
	int fx = cp->hd.where.m[0][2], fz = cp->hd.where.m[2][2];
	int rx = cp->hd.where.m[0][0], rz = cp->hd.where.m[2][0];
	int dx = ox - cp->hd.where.t[0], dz = oz - cp->hd.where.t[2];
	int along = FIXEDH(dx * fx + dz * fz);
	int side = FIXEDH(dx * rx + dz * rz);
	int ow = cp->ap.carCos->colBox.vx;
	int past = along + halfAlong + cp->ap.carCos->colBox.vz;
	int rightFirst = oncoming || side < 0;
	int i;

	for (i = 0; i < 2; i++)
	{
		int dir = ((i == 0) == rightFirst) ? 1 : -1;
		int ofs = side + dir * (halfAcross + ow + CityLength(GameLevel, CIV_SWERVE_MARGIN));
		int bx = cp->hd.where.t[0] + FIXEDH(rx * ofs), bz = cp->hd.where.t[2] + FIXEDH(rz * ofs);

		if (ABS(ofs) > ow * CIV_SWERVE_MAX_WIDTHS ||
			!CivSpotFree(cp, obstacle, bx + FIXEDH(fx * along), bz + FIXEDH(fz * along), ow) ||
			!CivSpotFree(cp, obstacle, bx + FIXEDH(fx * past), bz + FIXEDH(fz * past), ow))
			continue;

		civSwerveX[id] = FIXEDH(rx * ofs);
		civSwerveZ[id] = FIXEDH(rz * ofs);
		civSwerveCar[id] = obstacle ? CAR_INDEX(obstacle) : -1;
		civSwerveLeft[id] = steps;
		civSwerveStart[id] = civStuckSteps[id];
		return 1;
	}

	return 0;
}

// while going round a car: once it is behind, the aim point slides back to the lane
static void CivSwerveStep(CAR_DATA* cp)
{
	int id = cp->id;
	CAR_DATA* ob;
	int dx, dz;

	if (civSwerveLeft[id] <= 0)
		return;

	civSwerveLeft[id]--;

	if (civSwerveCar[id] < 0 || civSwerveLeft[id] <= CIV_SWERVE_FADE)
		return;

	ob = &car_data[civSwerveCar[id]];
	dx = ob->hd.where.t[0] - cp->hd.where.t[0];
	dz = ob->hd.where.t[2] - cp->hd.where.t[2];

	if (ob->controlType == CONTROL_TYPE_NONE ||
		FIXEDH(dx * cp->hd.where.m[0][2] + dz * cp->hd.where.m[2][2]) < -(ob->ap.carCos->colBox.vz + cp->ap.carCos->colBox.vz))
		civSwerveLeft[id] = CIV_SWERVE_FADE;
}

// escalation for a stuck car: go round a standing car, else back off; the player's car gets 10 s since it may wait at a light
static void CivJamLadder(CAR_DATA* cp)
{
	int id = cp->id;
	int steps = civStuckSteps[id];
	CAR_DATA* blocker = CivStandingBlocker(cp);

	if (blocker)
	{
		CAR_COSMETICS* bc = blocker->ap.carCos;
		int rel = DIFF_ANGLES(cp->hd.direction, blocker->hd.direction);
		int oncoming = ABS(rel) > 1536;
		int patience = blocker->controlType == CONTROL_TYPE_PLAYER ? CIV_SWERVE_PLAYER_WAIT : CIV_REVERSE_STEPS;
		int across = FIXEDH(ABS(RCOS(rel)) * bc->colBox.vx + ABS(RSIN(rel)) * bc->colBox.vz);
		int along = FIXEDH(ABS(RSIN(rel)) * bc->colBox.vx + ABS(RCOS(rel)) * bc->colBox.vz);

		if (steps < patience || steps % CIV_SWERVE_RETRY != 0)
			return;

		if (CivTrySwerve(cp, blocker, blocker->hd.where.t[0], blocker->hd.where.t[2], across, along, oncoming, CIV_SWERVE_STEPS))
			return;

		if (oncoming && steps >= CIV_REVERSE_STEPS * 2 && CivClearBehind(cp))
			civReverseLeft[id] = CIV_REVERSE_LENGTH;

		return;
	}

	// no car in front: it ran into a wall or an object; back up with the wheel turned towards the lane, then go round it
	if (brakeLength[id] != 0 || (steps != CIV_REVERSE_STEPS && steps != CIV_REVERSE_STEPS * 5 / 2 && steps != CIV_REVERSE_STEPS * 4) ||
		!CivClearBehind(cp))
		return;

	{
		int half = CityLength(GameLevel, CIV_OBJECT_HALF);
		int reach = cp->ap.carCos->colBox.vz + CityLength(GameLevel, CIV_SWERVE_MARGIN);
		int ox = cp->hd.where.t[0] + FIXEDH(cp->hd.where.m[0][2] * reach);
		int oz = cp->hd.where.t[2] + FIXEDH(cp->hd.where.m[2][2] * reach);

		// a negative count waits: going round starts when the car has backed off (CivControl)
		if (CivTrySwerve(cp, NULL, ox, oz, half, half, 0, CIV_SWERVE_OBJECT_STEPS))
			civSwerveLeft[id] = -civSwerveLeft[id];
	}

	civReverseLeft[id] = CIV_REVERSE_LENGTH;
}

// a car that stands still for no good reason (not a red light, not parked) climbs the jam ladder; after 30 s in a gridlock
// away from the player it yields no more and ignores the cars in front for a moment. Decisions use positions only, never the
// camera, so a replay plays back the same traffic.
static void CivJamBreaker(CAR_DATA* cp)
{
	int id = cp->id;
	int dx, dz;

	if (cp->ai.c.ctrlState == CIV_AI_CTRL_PARKED || CivWaitsForLight(cp) ||
		cp->ai.c.ctrlState == CIV_AI_CTRL_STOP_AT_NODE || cp->ai.c.ctrlState == CIV_AI_CTRL_DIED_WITH_MUSIC ||
		cp->ai.c.thrustState == CIV_AI_THRUST_STOP || cp->ai.c.carPauseCnt > 0 || ABS(FIXEDH(cp->hd.wheel_speed)) >= 3)
	{
		civStuckSteps[id] = 0;
		civSwerveStart[id] = 0;
		return;
	}

	civStuckSteps[id]++;

	if (civSwerveLeft[id] > 0 && civStuckSteps[id] - civSwerveStart[id] >= CIV_SWERVE_GIVE_UP)
		civSwerveLeft[id] = 0;

	if (cp->ai.c.thrustState == CIV_AI_THRUST_ACCELERATE && civSwerveLeft[id] == 0 && civReverseLeft[id] == 0)
		CivJamLadder(cp);

	// a car that yields at a junction for 2 s to a car standing still (the player, a car parking or queuing) waits no more:
	// it drives on, and the gap rule and the jam ladder take care of the standing car. Moving traffic is still given way to.
	if (cp->ai.c.thrustState == CIV_AI_THRUST_YIELD && civStuckSteps[id] >= CIV_REVERSE_STEPS && civYieldCar[id] > 0)
	{
		cp->ai.c.ctrlState = CIV_AI_CTRL_DRIVE;
		cp->ai.c.thrustState = CIV_AI_THRUST_ACCELERATE;
		cp->ai.c.ctrlNode = NULL;
		civYieldCar[id] = 0;
		civStuckSteps[id] = 0;
		return;
	}

	if (civStuckSteps[id] < JAM_BARGE_STEPS)
		return;

	dx = MainPlayer.spoolXZ ? MainPlayer.spoolXZ->vx - cp->hd.where.t[0] : 0;
	dz = MainPlayer.spoolXZ ? MainPlayer.spoolXZ->vz - cp->hd.where.t[2] : 0;

	if (ABS(dx) < JAM_PLAYER_RANGE && ABS(dz) < JAM_PLAYER_RANGE)
		return;

	if (cp->ai.c.ctrlState == CIV_AI_CTRL_YIELD_TURN || cp->ai.c.ctrlState == CIV_AI_CTRL_YIELD_STRAIGHT)
	{
		cp->ai.c.ctrlState = CIV_AI_CTRL_DRIVE;
		cp->ai.c.thrustState = CIV_AI_THRUST_ACCELERATE;
		cp->ai.c.ctrlNode = NULL;
	}

	civBargeLeft[id] = JAM_BARGE_LENGTH;
	civStuckSteps[id] = JAM_BARGE_STEPS - JAM_BARGE_LENGTH;	// not again at once: gives the car time to pull away
}
#endif

// [D] [T]
int CivControl(CAR_DATA* cp)
{
	int thrust;
	int steer;
	CheckPingOut(cp);
#ifdef REDRIVER2_ENHANCED
	if (QuestDriveEventCar(cp)) return 1;

	if (SmartCar(cp))
	{
		CivJamBreaker(cp);
		CivSwerveStep(cp);
	}
	else
		ClearSmartManoeuvres(cp->id);
#endif

	if (cp->controlType == CONTROL_TYPE_CIV_AI)
	{
		if (cp->ai.c.changeLaneIndicateCount != 0)
			cp->ai.c.changeLaneIndicateCount--;

		if (cp->ai.c.ctrlState == CIV_AI_CTRL_PARKED && cp->ai.c.thrustState == CIV_AI_THRUST_STOP &&
			cp->totalDamage < 4 && (cp->ap.model != 3 && (Random2(0) + (25 - cp->id) * 16 & 0xff8) == 0xf00))
		{
			AttemptUnPark(cp);
		}

		steer = cp->wheel_angle;

		if (cp->ai.c.thrustState != CIV_AI_THRUST_STOP)
			steer = CivSteerAngle(cp);

		thrust = CivAccel(cp);
		if (thrust != 0) // [A] reduce acceleration when steering is applied
			thrust = CivAccel(cp) - MAX(ABS(steer), 4) * 3;
		
		// [A] fix backwards crawl
		if (thrust < 0 && cp->hd.wheel_speed < 100)
			thrust = 0;

#ifdef REDRIVER2_ENHANCED
		if (civBargeLeft[cp->id] > 0)
			civBargeLeft[cp->id]--;

		// a stuck car backs up for a moment (CivJamLadder), the wheel against the wanted steer so the nose swings back to the lane
		if (civReverseLeft[cp->id] > 0)
		{
			civReverseLeft[cp->id]--;
			steer = -steer;
			thrust = -1000;

			if (civReverseLeft[cp->id] == 0 && civSwerveLeft[cp->id] < 0)
				civSwerveLeft[cp->id] = -civSwerveLeft[cp->id];
		}

		QuestEventDriving(cp, steer, thrust, brakeLength[cp->id] != 0 || cp->ai.c.carPauseCnt > 0);
#endif
		cp->wheel_angle = steer;
		cp->thrust = thrust;

	}

	// watch for the player
	if (cp->controlFlags & CONTROL_FLAG_COP)
		PassiveCopTasks(cp);

	return 1;
}
