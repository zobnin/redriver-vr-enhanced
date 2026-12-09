#ifndef PLATFORM_H
#define PLATFORM_H


#include "psyx_compat.h"

#include "../utils/fs.h"

#ifdef __GNUC__
#define _stricmp(s1, s2) strcasecmp(s1, s2)
#endif

#endif // PLATFORM_H