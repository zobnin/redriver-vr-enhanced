#include "driver2.h"
#ifdef REDRIVER2_ENHANCED
#include "driver1/runtime/driving_games.h"
#include "driver1/runtime/story.h"
#endif
#include "replays.h"
#include "map.h"
#include "spool.h"
#include "system.h"
#include "cutscene.h"
#include "players.h"
#include "glaunch.h"
#include "mission.h"
#include "director.h"
#include "camera.h"
#include "civ_ai.h"
#include "cutrecorder.h"
#ifdef REDRIVER2_ENHANCED
#include "foot_controls.h"
#include "street_events.h"
#include "pedals.h"
#include "pad.h"
#endif

char AnalogueUnpack[16] = { 
	0, -51, -63, -75, -87, -99, -111, -123,
	0,  51,  63,  75,  87,  99,  111,  123
};

int gOutOfTape = 0;

REPLAY_PARAMETER_BLOCK *ReplayParameterPtr = NULL;

REPLAY_STREAM ReplayStreams[MAX_REPLAY_STREAMS];
int NumReplayStreams = 1;

char *ReplayStart;
char *replayptr = NULL;
int ReplaySize = 0;

int PingBufferPos = 0;
PING_PACKET *PingBuffer = NULL;

SXYPAIR *PlayerWayRecordPtr = NULL;
PLAYBACKCAMERA *PlaybackCamera = NULL;

int TimeToWay = 0;
short PlayerWaypoints = 0;
int way_distance = 0;
int gUseStoredPings = 1;
char ReplayMode = 0;

#define REPLAY_IDENT (('D' << 24) | ('2' << 16) | ('R' << 8) | 'P' )

// [D] [T]
void InitPadRecording(void)
{
	int remain, cutsSize;
	int i;

	// initialize chases
	cutsSize = CalcInGameCutsceneSize();

	gOutOfTape = 0;

	if (gLoadedReplay == 0 && 
		CurrentGameMode != GAMEMODE_REPLAY &&
		CurrentGameMode != GAMEMODE_DIRECTOR)
	{
		NumReplayStreams = 0;

		ReplayStart = (char*)_replay_buffer;
		ReplayParameterPtr = (REPLAY_PARAMETER_BLOCK *)ReplayStart;
		*ReplayParameterPtr = {};

		PlayerWayRecordPtr = (SXYPAIR *)(ReplayParameterPtr + 1);

		PlaybackCamera = (PLAYBACKCAMERA *)(PlayerWayRecordPtr + MAX_REPLAY_WAYPOINTS);

		PingBuffer = (PING_PACKET *)(PlaybackCamera + MAX_REPLAY_CAMERAS);
		setMem8((u_char*)PingBuffer, -1, sizeof(PING_PACKET) * MAX_REPLAY_PINGS);

		replayptr = (char*)(PingBuffer + MAX_REPLAY_PINGS);

#ifdef REDRIVER2_ENHANCED
		// The native workspace is 320 KiB. Leave 128 KiB for temporary chase streams.
		const int tapeBytes = 192 * 1024;
#else
		const int tapeBytes = 13380;
#endif
		remain = tapeBytes - (int)(replayptr - ReplayStart) - cutsSize;

		for (i = 0; i < NumPlayers; i++)
		{
			AllocateReplayStream(&ReplayStreams[i], remain / sizeof(PADRECORD) / NumPlayers);
			NumReplayStreams++;
		}

		ReplaySize = (replayptr - ReplayStart);
	}
	else
	{
		// reset stream count as cutscene/chase can increase it
		NumReplayStreams = NumPlayers;
#ifdef REDRIVER2_ENHANCED
		// Discard temporary chase streams before loading the same sequence again.
		replayptr = ReplayStart + ReplaySize;
#endif
		
		for (i = 0; i < NumReplayStreams; i++)
		{
			ReplayStreams[i].playbackrun = 0;
			ReplayStreams[i].PadRecordBuffer = ReplayStreams[i].InitialPadRecordBuffer;
		}
	}

	TimeToWay = 150;
	PlayerWaypoints = 0;
	way_distance = 100;

	InitDirectorVariables();
	InitInGameCutsceneVariables();
}


// [D] [T]
int SaveReplayToBuffer(char *buffer)
{
	REPLAY_STREAM_HEADER *sheader;
	REPLAY_SAVE_HEADER *header;

	if (buffer == NULL)
		return 0x3644;

	char* pt = buffer;
	header = (REPLAY_SAVE_HEADER*)pt;
	memset(header, 0, sizeof(*header));
	pt += sizeof(REPLAY_SAVE_HEADER);

	header->magic = DRIVER2_REPLAY_MAGIC;
	header->GameLevel = GameLevel;
	header->GameType = GameType;
	header->MissionNumber = gCurrentMissionNumber;

	header->NumReplayStreams = NumPlayers; // Only player input streams are serialized below.
	header->NumPlayers = NumPlayers;
	header->CutsceneEvent = -1;
	header->RandomChase = gRandomChase;
	
	header->gCopDifficultyLevel = gCopDifficultyLevel;
	header->ActiveCheats = ActiveCheats;

	header->wantedCar[0] = wantedCar[0];
	header->wantedCar[1] = wantedCar[1];

#ifdef REDRIVER2_ENHANCED
	QuestSaveStreetEvents(*header);
	header->reserved1 = (gSmartTraffic ? 1 : 0) | (gBusyStreets ? 2 : 0);	// the traffic of a replay drives and spawns as it did in the game
#endif
	header->SavedData = MissionEndData;

	// write each stream data
	for (int i = 0; i < NumPlayers; i++)
	{
		sheader = (REPLAY_STREAM_HEADER *)pt;
		pt += sizeof(REPLAY_STREAM_HEADER);

		REPLAY_STREAM* srcStream = &ReplayStreams[i];

		// copy source type
		sheader->SourceType = srcStream->SourceType;
		// Put keeps the index of the last run, including a run that lasts many frames.
		int capacity = ((char*)srcStream->PadRecordBufferEnd - (char*)srcStream->InitialPadRecordBuffer) / sizeof(PADRECORD);
		sheader->Size = MIN(srcStream->padCount + 1, capacity) * sizeof(PADRECORD);
		sheader->Length = srcStream->length;

		int size = (sheader->Size + sizeof(PADRECORD)) & -4;

		// copy pad data to write buffer
		memcpy(pt, srcStream->InitialPadRecordBuffer, sheader->Size);
		memset(pt + sheader->Size, 0, size - sheader->Size);

		pt += size;
	}

	memcpy((u_char*)pt, (u_char*)ReplayParameterPtr, sizeof(REPLAY_PARAMETER_BLOCK));
	pt += sizeof(REPLAY_PARAMETER_BLOCK);

	memcpy((u_char*)pt, (u_char*)PlayerWayRecordPtr, sizeof(SXYPAIR) * MAX_REPLAY_WAYPOINTS);
	pt += sizeof(SXYPAIR) * MAX_REPLAY_WAYPOINTS;

	memcpy((u_char*)pt, (u_char*)PlaybackCamera, sizeof(PLAYBACKCAMERA) * MAX_REPLAY_CAMERAS);
	pt += sizeof(PLAYBACKCAMERA) * MAX_REPLAY_CAMERAS;

	memcpy((u_char*)pt, (u_char*)PingBuffer, sizeof(PING_PACKET) * MAX_REPLAY_PINGS);
	pt += sizeof(PING_PACKET) * MAX_REPLAY_PINGS;

	// [A] is that ever valid?
	if (gHaveStoredData)
	{
		header->HaveStoredData = 0x91827364;	// -0x6e7d8c9c
		memcpy((u_char*)pt, (u_char*)&MissionStartData, sizeof(MISSION_DATA));
		pt += sizeof(MISSION_DATA);
	}

	return pt - buffer;
}

#ifdef REDRIVER2_ENHANCED
static bool replayCityMatchesMission(const REPLAY_SAVE_HEADER& replay)
{
	const int city = replay.GameLevel;
	const int mission = replay.MissionNumber;
	if (city >= CITY_COUNT) return false;
	if (!IsDriver1City(city))
		return !IsDriver1RideMission(mission) && !Driver1::drivingGame(mission) && !Driver1Story::mission(mission);
	if (replay.NumPlayers != 1) return false;
	const int dayRide = Driver1RideMission(city);
	const bool ride = replay.GameType == GAME_TAKEADRIVE && (mission == dayRide || mission == dayRide + 1);
	return (ride || Driver1GameRoute(replay.GameType, city, mission) >= 0) && FileExists(CityLevelFile(city));
}
#endif

// [D] [T]
int LoadReplayFromBuffer(char *buffer, int bytes)
{
	REPLAY_SAVE_HEADER *header;
	REPLAY_STREAM_HEADER *sheader;

	char* pt = buffer;

	header = (REPLAY_SAVE_HEADER*)pt;

	if ((bytes >= 0 && (size_t)bytes < sizeof(*header)) ||
		header->magic != DRIVER2_REPLAY_MAGIC ||
#ifdef REDRIVER2_ENHANCED
		!replayCityMatchesMission(*header) ||
#else
		header->GameLevel > 3 ||
#endif
		header->NumPlayers < 1 || header->NumPlayers > 2 ||
		header->NumReplayStreams < header->NumPlayers || header->NumReplayStreams > MAX_REPLAY_STREAMS)
		return 0;

	bool hasStartData = header->HaveStoredData == 0x91827364;
	if (bytes >= 0)
	{
		size_t remaining = bytes - sizeof(*header);
		const char* next = buffer + sizeof(*header);
		for (int i = 0; i < header->NumReplayStreams; ++i)
		{
			if (remaining < sizeof(*sheader)) return 0;
			const int length = ((const REPLAY_STREAM_HEADER*)next)->Size;
			if (length < 0) return 0;
			size_t record = sizeof(*sheader) + ((size_t(length) + sizeof(PADRECORD)) & ~size_t(3));
			if (record > remaining) return 0;
			next += record;
			remaining -= record;
		}
		const size_t tables = sizeof(REPLAY_PARAMETER_BLOCK) + sizeof(SXYPAIR) * MAX_REPLAY_WAYPOINTS +
			sizeof(PLAYBACKCAMERA) * MAX_REPLAY_CAMERAS + sizeof(PING_PACKET) * MAX_REPLAY_PINGS;
		if (remaining < tables) return 0;
		// Earlier PC writers marked the optional block but omitted it from the file length.
		if (remaining == tables) hasStartData = false;
		if (hasStartData && remaining - tables < sizeof(MISSION_DATA)) return 0;
	}

	ReplayStart = replayptr = (char*)_replay_buffer;

#ifdef REDRIVER2_ENHANCED
	QuestLoadStreetEvents(*header);
	gSmartTraffic = header->reserved1 & 1;		// replays from before the option: original traffic
	gBusyStreets = (header->reserved1 >> 1) & 1;	// and the original traffic radius and count
#endif
	GameLevel = header->GameLevel;
	GameType = (GAMETYPE)header->GameType;

	gCurrentMissionNumber = header->MissionNumber;

	NumReplayStreams = header->NumReplayStreams;
	NumPlayers = header->NumPlayers;
	gRandomChase = header->RandomChase;
	CutsceneEventTrigger = header->CutsceneEvent;
	gCopDifficultyLevel = header->gCopDifficultyLevel;
	ActiveCheats = header->ActiveCheats; // TODO: restore old value

	wantedCar[0] = header->wantedCar[0];
	wantedCar[1] = header->wantedCar[1];

	MissionEndData = header->SavedData;

	pt = (char*)(header+1);

	int maxLength = 0;
	for (int i = 0; i < NumReplayStreams; i++)
	{
		sheader = (REPLAY_STREAM_HEADER *)pt;
		pt += sizeof(REPLAY_STREAM_HEADER);

		REPLAY_STREAM* destStream = &ReplayStreams[i];
		
		// copy source type
		destStream->SourceType = sheader->SourceType;

		int size = (sheader->Size + sizeof(PADRECORD)) & -4;
		
		// init buffers
		destStream->InitialPadRecordBuffer = (PADRECORD*)replayptr;
		destStream->PadRecordBuffer = (PADRECORD*)replayptr;
		// Older writers sometimes placed the last complete run in the alignment bytes.
		destStream->PadRecordBufferEnd = (PADRECORD*)(replayptr + size);
		destStream->playbackrun = 0;
		destStream->padCount = MAX(0, int(sheader->Size / sizeof(PADRECORD)) - 1);

		// copy pad data and advance buffer
		memcpy((u_char*)replayptr, (u_char*)pt, size);
		replayptr += size;

		pt += size;

		destStream->length = sheader->Length;

		if (sheader->Length > maxLength)
			maxLength = sheader->Length;
	}

	ReplayParameterPtr = (REPLAY_PARAMETER_BLOCK *)replayptr;
	memcpy((u_char*)ReplayParameterPtr, (u_char*)pt, sizeof(REPLAY_PARAMETER_BLOCK));
	pt += sizeof(REPLAY_PARAMETER_BLOCK);

	PlayerWayRecordPtr = (SXYPAIR *)(ReplayParameterPtr + 1);
	memcpy((u_char*)PlayerWayRecordPtr, (u_char*)pt, sizeof(SXYPAIR) * MAX_REPLAY_WAYPOINTS);
	pt += sizeof(SXYPAIR) * MAX_REPLAY_WAYPOINTS;
		
	PlaybackCamera = (PLAYBACKCAMERA *)(PlayerWayRecordPtr + MAX_REPLAY_WAYPOINTS);
	memcpy((u_char*)PlaybackCamera, (u_char*)pt, sizeof(PLAYBACKCAMERA) * MAX_REPLAY_CAMERAS);
	pt += sizeof(PLAYBACKCAMERA) * MAX_REPLAY_CAMERAS;

	PingBufferPos = 0;
	PingBuffer = (PING_PACKET *)(PlaybackCamera + MAX_REPLAY_CAMERAS);
	memcpy((u_char*)PingBuffer, (u_char*)pt, sizeof(PING_PACKET) * MAX_REPLAY_PINGS);
	pt += sizeof(PING_PACKET) * MAX_REPLAY_PINGS;

	replayptr = (char*)(PingBuffer + MAX_REPLAY_PINGS);
	ReplaySize = replayptr - ReplayStart;

	gHaveStoredData = hasStartData;
	if (hasStartData)
	{
		memcpy((u_char*)&MissionStartData, (u_char*)pt, sizeof(MISSION_DATA));
	}

	return 1;
}

// [D] [T]
int LoadAttractReplay(int mission)
{
	char filename[32];

	sprintf(filename, "REPLAYS\\ATTRACT.%d", mission);

	if (!FileExists(filename))
		return 0;

	if (!Loadfile(filename, (char*)_other_buffer))
		return 0;

	return LoadReplayFromBuffer((char*)_other_buffer);
}

// [D] [T]
char GetPingInfo(char *cookieCount)
{
	char retCarId;
	PING_PACKET *pp;

	retCarId = -1;

	if (PingBuffer && PingBufferPos < MAX_REPLAY_PINGS)
	{
		pp = &PingBuffer[PingBufferPos];
		
		// accept only valid car pings
		if (pp->frame != 0xFFFF)
		{
			if (CameraCnt - frameStart < pp->frame) 
				return -1;

			retCarId = pp->carId;
			*cookieCount = pp->cookieCount;
		}

		PingBufferPos++;
	}

	return retCarId;
}

// [A] returns 1 if can use ping buffer
int IsPingInfoAvailable()
{
	if (!_CutRec_IsPlaying() && (gUseStoredPings == 0 || gInGameChaseActive == 0))// && gLoadedReplay == 0)
		return 0;
	
	return PingBuffer != NULL && PingBufferPos < MAX_REPLAY_PINGS;
}

// [D] [T]
int valid_region(int x, int z)
{
	XYPAIR region_coords;

	int region;

	region_coords.x = (x >> 16) + regions_across / 2;
	region_coords.y = (z >> 16) + regions_down / 2;

	if (region_coords.x >= 0 && region_coords.x <= regions_across && 
		region_coords.y >= 0 && region_coords.y <= regions_down) 
	{
		region = region_coords.x + region_coords.y * regions_across;

		if (region != regions_unpacked[0])
		{
			if (region == regions_unpacked[1])
				return region + 1;

			if (region == regions_unpacked[2])
				return region + 1;

			if (region != regions_unpacked[3])
				return 0;
		}

		return region + 1;
	}

	return 0;
}

// [D] [T]
int Get(int stream, u_int *pt0)
{
	REPLAY_STREAM* rstream;

	if (stream < NumReplayStreams)
	{
		rstream = &ReplayStreams[stream];

		if (rstream->PadRecordBuffer + 1 <= rstream->PadRecordBufferEnd)
		{
			u_int t0 = (rstream->PadRecordBuffer->pad << 8) | rstream->PadRecordBuffer->analogue;
			*pt0 = t0;

			if (rstream->playbackrun < rstream->PadRecordBuffer->run)
			{
				rstream->playbackrun++;
			}
			else
			{
				rstream->PadRecordBuffer++;
				rstream->playbackrun = 0;
			}

			return 1;
		}
	}

	*pt0 = 0x10;

	return 0;
}

// [D] [T]
int Put(int stream, u_int*pt0)
{
	REPLAY_STREAM *rstream;
	u_int t0;
	PADRECORD *padbuf;

	rstream = &ReplayStreams[stream];

	if (rstream->PadRecordBuffer + 1 >= rstream->PadRecordBufferEnd)
		return 0;

	padbuf = rstream->PadRecordBuffer;
	t0 = *pt0;

	if (CameraCnt != 0 && padbuf->run != 0xEE)
	{
		if (padbuf->pad == ((t0 >> 8) & 0xff) &&
			padbuf->analogue == (t0 & 0xff) &&
			padbuf->run != 143)
		{
			padbuf->run++;
			return 1;
		}

		padbuf++;

		padbuf->pad = (t0 >> 8) & 0xFF;
		padbuf->analogue = t0 & 0xFF;
		padbuf->run = 0;

		rstream->PadRecordBuffer = padbuf;
		rstream->padCount++;

		return 1;
	}

	padbuf->pad = (t0 >> 8) & 0xFF;
	padbuf->analogue = t0 & 0xFF;
	padbuf->run = 0;

	return 1;
}

// [D] [T]
static void DecodeReplayPad(u_int word, u_int *pad, char *steer, char *type, bool onFoot)
{
	int angle = (word >> 8) & 15;
	*pad = word & 0xF0FC;
#ifdef REDRIVER2_ENHANCED
	const unsigned tag = word & 3;
	if (onFoot && tag == QuestFoot::tag)
	{
		*pad = QuestFoot::live | word;
		*steer = *type = 0;
		return;
	}
	if (!onFoot && (tag == 1 || tag == 2))
	{
		*pad = QuestPedals::withPressure(tag == 1 ? CAR_PAD_ACCEL : CAR_PAD_BRAKE, (word >> 2) & 127);
		if (word & (1u << 13)) *pad |= MPAD_R1;
		if (word & (1u << 14)) *pad |= CAR_PAD_HANDBRAKE;
		if (word & (1u << 15)) *pad |= (*pad & CAR_PAD_HANDBRAKE) ? CAR_PAD_UP : CAR_PAD_WHEELSPIN;
		angle = (word >> 9) & 15;
	}
#endif
	*steer = AnalogueUnpack[angle];
	*type = angle ? 4 : 0;
}

static int ReadReplayPad(int stream, u_int *ppad, char *psteer, char *ptype, bool onFoot)
{
#ifdef CUTSCENE_RECORDER
	if (stream < 0)
		stream = -stream;
#endif
	u_int word;
	const int ret = Get(stream, &word);
#ifdef REDRIVER2_ENHANCED
	// Mission chase and cutscene streams from the disc always use the original pad layout.
	if (stream >= NumPlayers && !onFoot) word &= ~3u;
#endif
	DecodeReplayPad(word, ppad, psteer, ptype, onFoot);
	return ret;
}

int cjpPlay(int stream, u_int *pad, char *steer, char *type)
{
	return ReadReplayPad(stream, pad, steer, type, false);
}

#ifdef REDRIVER2_ENHANCED
int QuestPlayTannerPad(int stream, u_int *pad, char *steer, char *type)
{
	return ReadReplayPad(stream, pad, steer, type, true);
}
#endif

// [D] [T]
void cjpRecord(int stream, u_int *ppad, char *psteer, char *ptype)
{
	int t1;
	u_int t0;

	if (stream > -1 && stream < NumReplayStreams) 
	{
		RecordWaypoint();

		// Both PS1 games feed this quantized sample back into live driving
		// (US Driver 0x5c0ec, Driver 2 0x1abd0). Code 8 is analogue centre.
		if ((*ptype & 4U) == 0)
			t1 = 0;
		else if (*psteer < -45)
			t1 = 1 + (-45 - *psteer) / 12;
		else if (*psteer > 45)
			t1 = 9 + (*psteer - 45) / 12;
		else
			t1 = 8;

		t0 = (t1 & 0xF) << 8 | *ppad & 0xF0FC;
#ifdef REDRIVER2_ENHANCED
		if (*ppad & QuestFoot::live)
			t0 = *ppad & 0xffff;
		else if (const int pressure = QuestPedals::partial(*ppad))
		{
			// Low tags 1/2 identify partial gas/brake. Digital tapes use 0 and Tanner uses 3.
			t0 = ((*ppad & CAR_PAD_BRAKE) ? 2u : 1u) | (pressure << 2) | ((t1 & 15) << 9);
			if (*ppad & MPAD_R1) t0 |= 1u << 13;
			// Up only occurs with the handbrake (exit car). Otherwise bit 15 is free for wheelspin.
			const bool handbrake = (*ppad & CAR_PAD_HANDBRAKE) != 0;
			if (handbrake) t0 |= 1u << 14;
			if (*ppad & (handbrake ? CAR_PAD_UP : CAR_PAD_WHEELSPIN)) t0 |= 1u << 15;
		}
#endif

		if (Put(stream, &t0) == 0)
		{
			gOutOfTape = 1;
		}
		else if(NoPlayerControl == 0)
		{
			ClearCameras = 1;

			if (ReplayMode != 3 && ReplayMode != 8)
			{
				ReplayStreams[stream].length = CameraCnt;
				ReplayParameterPtr->RecordingEnd = CameraCnt;
			}
		}

#ifdef REDRIVER2_ENHANCED
		if (*ppad & QuestFoot::live)
			return;
		// Partial-pedal samples use the L1 bit for pressure. Keep the held
		// Fast Steer button on the live pad even when a trigger is partway down.
		const unsigned fastSteer = *ppad & CAR_PAD_FASTSTEER;
#endif
		DecodeReplayPad(t0, ppad, psteer, ptype, false);
#ifdef REDRIVER2_ENHANCED
		*ppad |= fastSteer;
#endif
	}
}

// [D] [T]
void AllocateReplayStream(REPLAY_STREAM *stream, int maxpad)
{
	stream->playbackrun = 0;
	stream->length = 0;
	stream->padCount = 0;

	stream->InitialPadRecordBuffer = (PADRECORD*)replayptr;
	stream->PadRecordBuffer = (PADRECORD*)replayptr;

	stream->PadRecordBufferEnd = (PADRECORD *)(replayptr + maxpad * sizeof(PADRECORD));

	if (NoPlayerControl == 0)
	{
		*replayptr = 0;

		stream->InitialPadRecordBuffer->analogue = 0;
		stream->InitialPadRecordBuffer->run = 238;
	}

	replayptr = (char *)(((intptr)replayptr + (maxpad+1) * sizeof(PADRECORD)) & -4);
}

// [D] [T]
void RecordWaypoint(void)
{
	if (TimeToWay > 0)
	{
		TimeToWay--;
		return;
	}

	if (PlayerWaypoints < MAX_REPLAY_WAYPOINTS)
	{
		TimeToWay = way_distance;

		PlayerWayRecordPtr->x = (MainPlayer.pos[0] >> 10);
		PlayerWayRecordPtr->y = (MainPlayer.pos[2] >> 10);

		PlayerWayRecordPtr++;
		PlayerWaypoints++;
	}
}
