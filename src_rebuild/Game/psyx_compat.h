#ifndef PSYX_COMPAT_H
#define PSYX_COMPAT_H

// Psy-Cross compatibility header

// Necessary includes
#include "PsyX/PsyX_public.h"
#include "PsyX/PsyX_globals.h"
#include "psx/libgte.h"
#include "psx/libgpu.h"

// Necessary types
// It's size should match P_LEN*4

#if UINTPTR_MAX == UINT64_MAX
typedef OT_TAG OTTYPE;
#else
typedef unsigned long long OTTYPE;
#endif

// for portability, mainly 64 bit platforms
typedef intptr_t	intptr;
typedef uintptr_t	u_intptr;


#endif // PSYX_COMPAT_H