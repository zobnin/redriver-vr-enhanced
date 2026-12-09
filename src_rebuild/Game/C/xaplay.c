#include "driver2.h"
#include "xaplay.h"


#include "camera.h"
#include "fmvplay.h"
#include "pause.h"
#include "platform.h"
#include "sound.h"
#include "pres.h"
#include "system.h"
#include "spool.h"

#include <strings.h>

#include "../utils/riff.h"
#include "../utils/audio_source/snd_al_source.h"
#include "../utils/audio_source/snd_wav_cache.h"

#include "AL/al.h"
#ifdef REDRIVER2_ENHANCED
#include "disc_media.h"
static ALuint questDiscVoice;
#endif

#include "AL/alext.h"

const char* XANameFormat = "%sXA\\XABNK0%d.XA[%d].wav";
ALuint g_XASource = AL_NONE;
CSoundSource_WaveCache* g_wavData = NULL;
CSoundSource_OpenALCache* g_XAWave = NULL;


struct XA_TRACK
{
	int start;
	int end;
};

XA_TRACK XAMissionMessages[4];

static unsigned int finished_count = 0;
static int gPlaying = 0;
unsigned short gChannel = 0;
static int xa_prepared = 0;

static unsigned short CurrentChannel;
static unsigned short ID;
static int StartPos;
static CdlLOC pause_loc;
static u_int buffer[8];


struct XA_SUBTITLE
{
	char text[48];
	int startframe;
	int endframe;
};

void StoreXASubtitles()
{
	int i, j;
	char fileName[250];

	for (i = 0; i < 4; i++)
	{
		for (j = 0; j < 8; j++)
		{
			sprintf(fileName, XANameFormat, gDataFolder, i+1, j);
			FS_FixPathSlashes(fileName);

			CSoundSource_WaveCache tmpWav;
			if (tmpWav.Load(fileName))
			{
				// Save subtitles file
				sprintf(fileName, "%sXA\\XABNK0%d.XA[%d].SBN", gDataFolder, i+1, j);
				FS_FixPathSlashes(fileName);

				FILE* fp = fopen(fileName, "wb");

				if (fp)
				{
					int numSubtitles = tmpWav.m_numSubtitles;
					XA_SUBTITLE subtitles[30];

					// save subtitle count
					fwrite(&numSubtitles, sizeof(int), 1, fp);

					for (int i = 0; i < numSubtitles; i++)
					{
						CUESubtitle_t* sub = &tmpWav.m_subtitles[i];
						
						strcpy(subtitles[i].text, sub->text);
						subtitles[i].startframe = sub->sampleStart;
						subtitles[i].endframe = sub->sampleStart + sub->sampleLength;
					}

					// write all subtitles
					fwrite(subtitles, sizeof(XA_SUBTITLE), numSubtitles, fp);
					fclose(fp);
				}
			}
		}
	}
}

XA_SUBTITLE gXASubtitles[30];
int gNumXASubtitles = 0;

int gXASubtitleTime = 0;
int gXASubtitlePauseTime = 0;

void PrintXASubtitles(int yPos)
{
	if (gSubtitles == 0 || pauseflag)
		return;
	
	if (gPlaying == 0)
		return;

	int curTime = (VSync(-1) - gXASubtitleTime) * 17;

	// find subtitles
	for(int i = 0; i < gNumXASubtitles; i++)
	{
		XA_SUBTITLE* sub = &gXASubtitles[i];

		int subStartFrame = sub->startframe;
		int subEndFrame = sub->endframe;

		if(curTime >= subStartFrame && curTime <= subEndFrame)
		{
			SetTextColour(120, 120, 120);
			PrintStringCentred(sub->text, yPos);
		}
	}
}

// [D] [T]
void GetMissionXAData(int number)
{
}

// [D] [T]
void GetXAData(int number)
{
	int i;

	if (number < 0)
	{
		i = 0;
		do {
			GetMissionXAData(i++);
		} while (i < 4);
	}
	else 
	{
		GetMissionXAData(number);
	}
}

// [D] [T]
void SetXAVolume(int volume)
{
	short vol;

	vol = volume / 78 + 127;
	if (vol == -1)
		vol = 0;

}


CdlCB oldreadycallback;
void* olddatacallback;

void cbready(int intr, unsigned char *result);

// [D] [T]
void PrepareXA(void)
{
	finished_count = 0;
	gPlaying = 0;

	if (xa_prepared == 0)
	{
		alGenSources(1, &g_XASource);
		alSourcei(g_XASource, AL_LOOPING, 0);
		alSourcei(g_XASource, AL_SOURCE_RESAMPLER_SOFT, 2);	// Use cubic resampler
		alSourcei(g_XASource, AL_SOURCE_RELATIVE, AL_TRUE);

		if (g_XAWave)
		{
			delete g_XAWave;
			g_XAWave = NULL;
		}

		xa_prepared = 1;
	}
}

// [D] [T]
void PlayXA(int num, int index)
{
	short vol;

	if (xa_prepared && gPlaying != 1)
	{
		char fileName[250];
		sprintf(fileName, XANameFormat, gDataFolder, num+1, index);
		FS_FixPathSlashes(fileName);

		g_wavData = new CSoundSource_WaveCache();

		ALuint voiceBuffer = AL_NONE;
		if (g_wavData->Load(fileName))
		{
			// make OpenAL buffer
			g_XAWave = new CSoundSource_OpenALCache(g_wavData);

			voiceBuffer = g_XAWave->m_alBuffer;
		}
		else
		{
			delete g_wavData;
			g_wavData = NULL;
#ifdef REDRIVER2_ENHANCED
			voiceBuffer = questDiscVoice = QuestLoadDiscVoice(num, index);
#endif
		}

#ifdef REDRIVER2_ENHANCED
        if (voiceBuffer == AL_NONE) {
            UnprepareXA();
            return;
        }
#endif
		if (voiceBuffer != AL_NONE)
		{
			alSourcei(g_XASource, AL_BUFFER, voiceBuffer);
			vol = (10000 + gMasterVolume) / 79;
			alSourcef(g_XASource, AL_GAIN, float(vol) / 128.0f);

			alSourcePlay(g_XASource);
		}

		// Load subtitles for XA
		sprintf(fileName, "%sXA\\XABNK0%d.XA[%d].SBN", gDataFolder, num + 1, index);
		FS_FixPathSlashes(fileName);

		FILE* fp = fopen(fileName, "rb");

		gNumXASubtitles = 0;
		if (fp)
		{
			int count;
			if (fread(&count, sizeof(int), 1, fp) == 1 && count > 0 && count <= 30)
				gNumXASubtitles = fread(gXASubtitles, sizeof(XA_SUBTITLE), count, fp);
			fclose(fp);
		}

		gPlaying = 1;
		xa_prepared = 2;

		gXASubtitleTime = VSync(-1);
	}
}

// [D] [T]
int XAPrepared(void)
{
	if (g_XASource == AL_NONE)
		return xa_prepared;

	ALint sourceState;
	alGetSourcei(g_XASource, AL_SOURCE_STATE, &sourceState);

	if (sourceState == AL_STOPPED)
		UnprepareXA();

	return xa_prepared;
}

// [D] [T]
void UnprepareXA(void)
{
	if (xa_prepared)
	{
		alSourceStop(g_XASource);
		alDeleteSources(1, &g_XASource);
#ifdef REDRIVER2_ENHANCED
		if (questDiscVoice) alDeleteBuffers(1, &questDiscVoice);
		questDiscVoice = 0;
#endif

		if (g_XAWave)
		{
			delete g_wavData;
			g_wavData = NULL;
			
			delete g_XAWave;
			g_XAWave = NULL;
		}

		gPlaying = 0;
		xa_prepared = 0;
		g_XASource = AL_NONE;
	}
}

// [D] [T]
void StopXA(void)
{
	if (gPlaying && xa_prepared)
	{
		alSourcePause(g_XASource);
		gPlaying = 0;
	}
}

// [D]
void cbready(int intr, unsigned char *result)
{
	UNIMPLEMENTED();
#if 0
	if (intr == 1) 
	{
		CdGetSector(buffer, 8);
		ID = buffer[3];

		CurrentChannel = ((u_int)buffer[3] & 0x7c00) >> 10; // there is buffer[3]+2 bytes

		if (buffer[3] == 0x160) 
		{
			finished_count = finished_count | 1 << (CurrentChannel + 1 & 0x1f);

			if (CurrentChannel == gChannel || finished_count == 0xff)
			{
				SsSetSerialVol(0, 0, 0);
				CdControlF(CdlPause, 0);
				gPlaying = 0;
				finished_count = 0;
			}
		}
	}
#endif
}

// [D] [T]
void ResumeXA(void)
{
	short vol;

	if (xa_prepared && gPlaying)
	{
		vol = (10000 + gMasterVolume) / 79;
		alSourcef(g_XASource, AL_GAIN, float(vol) / 128.0f);

		alSourcePlay(g_XASource);

		gXASubtitleTime += VSync(-1) - gXASubtitlePauseTime;
	}
}

// [D] [T]
void PauseXA(void)
{
	if (xa_prepared && gPlaying)
	{
		alSourcePause(g_XASource);
		gXASubtitlePauseTime = VSync(-1);
	}
}





