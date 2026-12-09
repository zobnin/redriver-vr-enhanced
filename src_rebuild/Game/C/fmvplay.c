#include "driver2.h"
#include "fmvplay.h"
#ifdef REDRIVER2_ENHANCED
#include "ride_menu.h"
#include "disc_media.h"
#include "state.h"
#endif

#include "system.h"
#include "pad.h"
#include "sound.h"
#include "E3stuff.h"
#include "main.h"


// FMV
int gSubtitles = 1;
int gNoFMV = 0;

// [D] [T]
void ReInitSystem(void)
{
	StopCallback();
	ResetCallback();
	ResetGraph(1);
	SetVideoMode(video_mode);
	InitGeom();
	SetGeomOffset(160, 128);
	scr_z = 256;
	SetGeomScreen(256);
	MemCardInit(1);
	InitControllers();
	CdInit();
	InitSound();
	SetMasterVolume(gMasterVolume);
	SetXMVolume(gMusicVolume);
}

extern int FMV_main(RENDER_ARGS* args);

volatile char* _fmv_memory = (char*)0x800ff800; // there was no 0x800

// [D] [T]
bool PlayRender(RENDER_ARGS *args)
{
	static unsigned long oldsp;

	StopAllChannels();

	FreeXM();
#ifdef REDRIVER2_ENHANCED
	args->subtitle = gSubtitles;
	return gNoFMV || QuestPlayMovies(*args);
#else
	SpuQuit();

	args->screenx = draw_mode_pal.framex;
	args->screeny = draw_mode_pal.framey;
	args->subtitle = gSubtitles;

	if (gNoFMV == 0)
		FMV_main(args);

	ReInitSystem();
	return true;
#endif

}

// [D] [T]
bool PlayFMV(unsigned char render)
{
	RENDER_ARGS args;
#ifdef REDRIVER2_ENHANCED
	if (render >= 1 && render <= 28 && !QuestSelectStoryDisc(render >= 16))
	{
		QuestStoryError("Movie unavailable on the installed disc");
		SetState(STATE_INITFRONTEND, (void*)1);
		return false;
	}
#endif

	if (render - 16U < 13 || render == 97)
	{
		CheckForCorrectDisc(1);
	}
	else if ((render - 1U & 0xff) < 15 || render == 98)
	{
		CheckForCorrectDisc(0);
	}

	args.nRenders = 1;
	args.Args[0].credits = render == 28;
	args.Args[0].recap = 0;
	args.Args[0].render = render;

	if (!PlayRender(&args)) return false;

	if ((render - 1 & 0xff) < 98)
		SetPleaseWait(NULL);
	return true;
}
