#ifndef DRIVER2_H
#define DRIVER2_H

#include <types.h>
#include <libcd.h>
#include <libgte.h>
#include <libgpu.h>
#include <libspu.h>
#include <libmcrd.h>
#include <libmath.h>
#include <libetc.h>
#include <libapi.h>

#include <inline_c.h>

#include <gtemac.h>

#ifdef REDRIVER2_ENHANCED
#include <string.h>
#include <ctype.h>
#endif
#include <strings.h>
#include <rand.h>
#include <stdio.h>
#include <limits.h>

#include "platform.h"

#define USE_PC_FILESYSTEM			1   // PC filesystem is prioritized over CD
#define USE_CRT_MALLOC				0

#define USE_CD_FILESYSTEM			1	// use always
#define ENABLE_MISSION_FIXES		1
#define ENABLE_GAME_FIXES			1
#define ENABLE_GAME_ENCHANCEMENTS	1
#define ENABLE_BONUS_CONTENT		1


#include <stdbool.h>
#include <stdio.h>

#define printMsg				PsyX_Log
#define printInfo				PsyX_Log_Info
#define printWarning			PsyX_Log_Warning
#define printError				PsyX_Log_Error

#if   _MSC_VER >= 1400
#define trap(ode) {printError("EXCEPTION code: %x\n", ode); __debugbreak();}
#elif defined(__aarch64__)
#define trap(ode) __builtin_trap()
#elif defined(__GNUC__)
#define trap(ode) {__asm__("int3");}
#else
#define trap(ode) {_asm int 0x03}
#endif

#define LOAD_OVERLAY(filename, addr) 1


#define D_CHECK_ERROR(expr, message) if(expr){ printError("%s - %s\n", FUNCNAME, message); while (FrameCnt != 0x78654321) trap(0x400); }

#include "reversing.h"

#include "version.h"
#include "dr2math.h"
#include "dr2limits.h"
#include "dr2types.h"
#include "dr2locale.h"

#endif // DRIVER2_H
