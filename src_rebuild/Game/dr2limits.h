#ifndef DRLIMITS_H
#define DRLIMITS_H

#include "city.h"

#ifdef REDRIVER2_ENHANCED
#define TEXTURE_PALETTES_PER_PAGE 128
#else
#define TEXTURE_PALETTES_PER_PAGE 32
#endif
// DRIVER 2 game engine limits
// please populate this file only with engine limits during refactoring


#define DYNAMIC_LIGHTING
#define MAX_DLIGHTS				32

#define MAX_PLAYERS				16			// used for replay streams mostly

#define MAX_MODEL_SLOTS			1536		// DO NOT CHANGE. No effect in upping it - limited by cell types
#define MAX_CARS				26		// [A] was 20; the 6 extra slots hold the busy streets traffic (civ_ai.c)

#define MAX_CAR_RESIDENT_MODELS	6			// use all permanently loaded car models available

#define SPECIAL_CAR_SLOT        (MAX_CAR_RESIDENT_MODELS-1)

#ifdef REDRIVER2_ENHANCED
// Busy streets (civ_ai.c) admits more pedestrians; replays without it keep the original budget.
extern int gBusyStreets;
#define MAX_PEDESTRIANS			70
#define MAX_SEATED_PEDS			40
#define MAX_PLACED_PEDS			(gBusyStreets ? 40 : 30)
#else
#define MAX_PEDESTRIANS			28
#define MAX_SEATED_PEDS			20
#define MAX_PLACED_PEDS			15
#endif
#define MAX_EXPLOSION_OBJECTS	5
#define MAX_THROWN_BOMBS		5
#define MAX_MOTION_CAPTURE		24

// denting
#define MAX_DAMAGE_ZONE_VERTS	50
#define MAX_DAMAGE_ZONE_POLYS	70
#define MAX_DAMAGE_LEVELS		256

#define MAX_DENTING_VERTS		256
#define MAX_DENTING_UVS			256
#define MAX_DENTING_LOD_UVS		256

// Tyre track visuals
#define MAX_TYRE_PLAYERS		4
#define MAX_TYRE_TRACK_WHEELS	4
#define MAX_TYRE_TRACK_PLAYERS	4

// Mission limits
// DO NOT EDIT, breaks compatibility!
#define MAX_MISSION_THREADS		16
#define MAX_MISSION_TARGETS		16

// replay definitions.
// DO NOT EDIT, breaks compatibility!
#define MAX_REPLAY_STREAMS		MAX_PLAYERS
#define MAX_REPLAY_CAMERAS		60
#define MAX_REPLAY_WAYPOINTS	150
#define MAX_REPLAY_PINGS		400

// debris limits
#define MAX_SMOKE				80
#define MAX_LEAVES				50
#define MAX_BIRDS				7
#define MAX_DEBRIS				60
#define MAX_GROUND_DEBRIS		16
#define MAX_DAMAGED_LAMPS		5
#define MAX_SMASHED_OBJECTS		8
#define MAX_LAMP_STREAKS		21
#define MAX_RAIN_DROPS			180

// driving games limit
#define MAX_SMASHED_CONES		6

// sound limits
#define MAX_SFX_CHANNELS		16		// DON'T CHANGE unless you have more than 24 channels (no PSX code)
#define MAX_LEVEL_ENVSOUNDS		32
#define MAX_SIREN_NOISES		2
#define MAX_CAR_NOISES			4


#endif // DRLIMITS_H
