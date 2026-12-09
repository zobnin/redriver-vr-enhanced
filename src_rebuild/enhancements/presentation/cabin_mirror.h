#pragma once

#include "light_gpu.h"

namespace CabinMirror {
// A single wide rear view supplies the reflected rays for both eyes.
inline constexpr QuestLightView lens{-.95f,.95f,-.57f,.57f,640,384};
extern bool capturing;
unsigned texture();
bool begin();
void end();
void release();
void bindTarget();
}
