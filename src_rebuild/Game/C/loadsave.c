#ifdef REDRIVER2_ENHANCED
#include <filesystem>
#endif
#include "driver2.h"
#ifdef REDRIVER2_ENHANCED
#include "driver1/runtime/story.h"
#endif
#include "loadsave.h"
#ifdef REDRIVER2_ENHANCED
#include "performance_mode.h"
#endif
#include "replays.h"
#include "system.h"
#include "glaunch.h"
#include "fmvplay.h"
#include "sound.h"
#include "pad.h"
#include "mission.h"
#include "scores.h"
#include "E3stuff.h"
#include "pres.h"
#include "pause.h"
#include "platform.h"

#include <stdlib.h>		// getenv
#include <errno.h>

struct GAME_SAVE_HEADER
{
	u_int magic;
	u_char gMissionLadderPos;
	u_char pad1;
	u_char pad2;
	u_char pad3;
	MISSION_DATA SavedData;
	int reserved[8];
};

struct CONFIG_SAVE_HEADER
{
	u_int magic;
	int gMasterVolume;
	int gMusicVolume;
	int gSoundMode;
	int gVibration;
	int gCopDifficultyLevel;
	int gFurthestMission;
	MAPPING PadMapping[2];
	SCORE_TABLES ScoreTables;
	int PALAdjustX;
	int PALAdjustY;
	int NTSCAdjustX;
	int NTSCAdjustY;
	int gSubtitles;
	ACTIVE_CHEATS AvailableCheats;
	int reserved[6];
};

// [A]
void ShowSavingWaitMessage(char *message, int height)
{
	char *filename;
	DISPENV disp;
	DRAWENV draw;

	DrawSync(0);
	VSync(0);
	SetDispMask(0);
	SetupDefDrawEnv(&draw, 0, 0, 320, 256);
	SetupDefDispEnv(&disp, 0, 0, 320, 256);

	draw.dfe = 1;

	PutDrawEnv(&draw);
	PutDispEnv(&disp);

	LoadFont(NULL);

	PsyX_BeginScene();
	SetDispMask(1);

	gShowMap = 1;
	PrintStringCentred(message, 128 + height);
	gShowMap = 0;

	VSync(0);

	PsyX_EndScene();
	PsyX_WaitForTimestep(40);
}

void GetGameProfilePath(char* str)
{
#ifdef REDRIVER2_ENHANCED
	const char* homepath = GameProfileParent();
#else
	const char* homepath = getenv(HOME_ENV);
#endif

	if (homepath && *homepath && strlen(homepath) + sizeof("/.driver2/progress.dat") <= 2048)
	{
		strcpy(str, homepath);
		strcat(str, "/.driver2");

		// create Driver 2 home dir
		_mkdir(str);
	}
	else
	{
		strcpy(str, ".");
	}
}

// [A] loads current game config
void LoadCurrentProfile(int init)
{
	int error;

	if(init)
	{
		RECT16 rect;

		SetupDrawBuffers();

		rect.x = 0;
		rect.y = 0;
		rect.w = 320;
		rect.h = 512;

		ClearImage(&rect, 0, 0, 0);
		DrawSync(0);
	}

	SetTextColour(128, 128, 64);

	error = 1;


	char filePath[2048];
	int fileSize;
	
	GetGameProfilePath(filePath);
	strcat(filePath, "/config.dat");
	
	// load config
	FILE* fp = fopen(filePath, "rb");
	if (fp)
	{
		fseek(fp, 0, SEEK_END);
		fileSize = ftell(fp);
		fseek(fp, 0, SEEK_SET);

		fread((char*)_other_buffer, 1, fileSize, fp);

		fclose(fp);

		if (fileSize <= CalcConfigDataSize())
		{
			ShowSavingWaitMessage(G_LTXT(GTXT_LoadingConfiguration), 0);
			LoadConfigData((char*)_other_buffer);
			error = 0;
		}
	}
	else
	{
		ShowSavingWaitMessage(G_LTXT(GTXT_NoSavedData), 0);
		return;
	}

	if (error)
	{
		SetTextColour(128, 0, 0);
		ShowSavingWaitMessage(G_LTXT(GTXT_LoadingError), 0);
	}

	SetMasterVolume(gMasterVolume);
}

// [A] saves config to file
void SaveCurrentProfile(int showMessage)
{
#ifdef REDRIVER2_ENHANCED
	if (QuestBenchmarkActive()) return;
#endif
	int dataSize;
	char filePath[2048];
	int error;

	GetGameProfilePath(filePath);

	strcat(filePath, "/config.dat");

	if (showMessage)
	{
		SetTextColour(128, 128, 64);
		ShowSavingWaitMessage(G_LTXT(GTXT_SavingConfiguration), 0);
	}

	dataSize = 0;
	if (SaveConfigData((char*)_other_buffer))
		dataSize = CalcConfigDataSize();

	error = 1;

	// load config
	FILE* fp = fopen(filePath, "wb");
	if (fp)
	{
		fwrite((char*)_other_buffer, 1, dataSize, fp);
		fclose(fp);

		error = 0;
	}

	if (error && showMessage)
	{
		SetTextColour(128, 0, 0);
		ShowSavingWaitMessage(G_LTXT(GTXT_SavingError), 0);
	}
}

#ifdef REDRIVER2_ENHANCED
bool StorySaveExists(bool driver1)
{
	char folder[2048];
	GetGameProfilePath(folder);
	std::error_code error;
	const auto file = std::filesystem::path(folder) / (driver1 ? "driver1-story.dat" : "progress.dat");
	const bool exists = std::filesystem::exists(file, error);
	return exists || bool(error);
}
#endif

// [A] loads current game progress
int LoadCurrentGame()
{
	char filePath[2048];
	GetGameProfilePath(filePath);
	strcat(filePath, "/progress.dat");

	GAME_SAVE_HEADER data;
	FILE* fp = fopen(filePath, "rb");
	if (fp)
	{
		bool valid = fread(&data, sizeof(data), 1, fp) == 1 && fgetc(fp) == EOF && !ferror(fp);
		fclose(fp);
		if (valid && LoadGameData((char*)&data))
		{
#ifndef REDRIVER2_ENHANCED
			ShowSavingWaitMessage(G_LTXT(GTXT_LoadingProgress), 0);
#endif
			return 1;
		}
	}
#ifndef REDRIVER2_ENHANCED
	else
		ShowSavingWaitMessage(G_LTXT(GTXT_NoSavedData), 0);
#endif
	return 0;
}

bool SaveCurrentGame()
{
#ifdef REDRIVER2_ENHANCED
	if (GameType==GAME_MISSION && Driver1Story::mission(gCurrentMissionNumber)) return Driver1Story::save();
	if (GameType == GAME_MISSION && !QuestAutosaveMission()) return true;
#endif
	char filePath[2048];
	GetGameProfilePath(filePath);
	strcat(filePath, "/progress.dat");
#ifndef REDRIVER2_ENHANCED
	SetTextColour(128, 128, 64);
	ShowSavingWaitMessage(G_LTXT(GTXT_SavingProgress), 0);
#endif
	GAME_SAVE_HEADER data;
	SaveGameData((char*)&data);
#ifdef REDRIVER2_ENHANCED
	char temp[2100];
	snprintf(temp, sizeof(temp), "%s.tmp", filePath);
	FILE* fp = fopen(temp, "wb");
#else
	FILE* fp = fopen(filePath, "wb");
#endif
	if (!fp) return false;
	bool written = fwrite(&data, sizeof(data), 1, fp) == 1;
	written = fclose(fp) == 0 && written;
#ifdef REDRIVER2_ENHANCED
	if (written && rename(temp, filePath) == 0) return true;
	remove(temp);
	return false;
#else
	return written;
#endif
}


char gCurrentReplayFilename[64] = { 0 };

int LoadReplayFromFile(char* fileName)
{
	FILE* fp = fopen(fileName, "rb");
	if (fp)
	{
		fseek(fp, 0, SEEK_END);
		const long replay_size = ftell(fp);
		fseek(fp, 0, SEEK_SET);

		const bool read = replay_size > 0 && replay_size <= 0x50000 &&
			fread((char*)_other_buffer, replay_size, 1, fp) == 1;
		fclose(fp);

		if (read && LoadReplayFromBuffer((char*)_other_buffer, replay_size))
		{
			char* sub, *tmp;

			// only filename
			sub = fileName;
			do
			{
				tmp = strchr(sub+1, '/');
				if (tmp)
					sub = tmp+1;
			}while(tmp);

			snprintf(gCurrentReplayFilename, sizeof(gCurrentReplayFilename), "%s", sub);

			sub = strchr(gCurrentReplayFilename, '.');
			if (sub)
				*sub = 0;

			return 1;
		}
		else
		{
			printError("Error loading replay file '%s'!\n", fileName);
		}
	}
	else
	{
		printError("Cannot open replay '%s'!\n", fileName);
		return 0;
	}

	return 0;
}

int SaveReplayToFile(const char* filename, bool newFile)
{
	FILE* fp = fopen(filename, newFile ? "wbx" : "wb");
	if (!fp) return 0;
	const int size = SaveReplayToBuffer((char*)_other_buffer);
	const bool written = size > 0 && fwrite((const char*)_other_buffer, 1, size, fp) == (size_t)size;
	if (fclose(fp) == 0 && written) return 1;
	if (newFile) remove(filename);
	errno = EIO;
	return 0;
}


// [D] [T]
int CalcReplayDataSize(void)
{
	return SaveReplayToBuffer(NULL);
}

// [D] [T]
int SaveReplayData(char* buffer)
{
	return SaveReplayToBuffer(buffer);
}


// [D] [T]
int LoadReplayData(char* buffer)
{
	return LoadReplayFromBuffer(buffer);
}

// [D] [T]
int CalcGameDataSize(void)
{
	return sizeof(GAME_SAVE_HEADER);
}

// [D] [T]
int SaveGameData(char* buffer)
{
	GAME_SAVE_HEADER* saveHeader;

	saveHeader = (GAME_SAVE_HEADER*)buffer;

	ClearMem((char*)saveHeader, sizeof(GAME_SAVE_HEADER));

	saveHeader->magic = 0x54876421;
	saveHeader->gMissionLadderPos = gMissionLadderPos;
	
	saveHeader->SavedData = MissionEndData;

	return sizeof(GAME_SAVE_HEADER);
}

// [D] [T]
int LoadGameData(char* buffer)
{
	GAME_SAVE_HEADER* header;
	
	header = (GAME_SAVE_HEADER*)buffer;

	if (header->magic != 0x54876421 || !FindPrevMissionFromLadderPos(header->gMissionLadderPos))
		return 0;

	gMissionLadderPos = header->gMissionLadderPos;
	gHaveStoredData = 1;

	MissionStartData = header->SavedData;


	return 1;
}

// [D] [T]
int CalcConfigDataSize(void)
{
	return sizeof(CONFIG_SAVE_HEADER);
}

// [D] [T]
int SaveConfigData(char* buffer)
{
	CONFIG_SAVE_HEADER* header;
	
	header = (CONFIG_SAVE_HEADER*)buffer;

	ClearMem((char*)buffer, sizeof(CONFIG_SAVE_HEADER));

	header->magic = 0x36132479;
	header->gMasterVolume = gMasterVolume;
	header->gMusicVolume = gMusicVolume;
	header->gSoundMode = gSoundMode;
	header->gVibration = gVibration;
	header->gCopDifficultyLevel = gCopDifficultyLevel;
	header->gFurthestMission = gFurthestMission;
	
	header->PALAdjustX = draw_mode_pal.framex;
	header->PALAdjustY = draw_mode_pal.framey;
	header->NTSCAdjustX = draw_mode_ntsc.framex;
	header->NTSCAdjustY = draw_mode_ntsc.framey;
	header->gSubtitles = gSubtitles;

	header->AvailableCheats = AvailableCheats;

	header->PadMapping[0] = Pads[0].mappings;
	header->PadMapping[1] = Pads[1].mappings;

	header->ScoreTables = ScoreTables;

	return sizeof(CONFIG_SAVE_HEADER);
}

// [D] [T]
int LoadConfigData(char* buffer)
{
	CONFIG_SAVE_HEADER* header;

	header = (CONFIG_SAVE_HEADER*)buffer;

	if (header->magic != 0x36132479)
		return 0;

	gMasterVolume = header->gMasterVolume;
	gMusicVolume = header->gMusicVolume;
	gSoundMode = header->gSoundMode;
	gVibration = header->gVibration;
	gCopDifficultyLevel = header->gCopDifficultyLevel;
	gFurthestMission = header->gFurthestMission;
	draw_mode_pal.framex = header->PALAdjustX;
	draw_mode_pal.framey = header->PALAdjustY;
	draw_mode_ntsc.framex = header->NTSCAdjustX;
	draw_mode_ntsc.framey = header->NTSCAdjustY;
	gSubtitles = header->gSubtitles;
	AvailableCheats = header->AvailableCheats;

	Pads[0].mappings = header->PadMapping[0];
	Pads[1].mappings = header->PadMapping[1];

	ScoreTables = header->ScoreTables;

	return 1;
}





