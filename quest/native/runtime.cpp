#include "port_log.h"
#include <android/log.h>
#include <cstdarg>
#include "platform_runtime.h"
#include <SDL.h>
#include <unistd.h>

void PortLog(PortLogLevel level, const char* tag, const char* format, ...) {
    va_list args;
    va_start(args, format);
    __android_log_vprint(level == PortLogLevel::error ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, tag, format, args);
    va_end(args);
}

bool PrepareGameDirectory() {
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
    const char* directory = SDL_AndroidGetInternalStoragePath();
    if (directory && chdir(directory) == 0 && access("config.ini", R_OK) == 0) return true;
    directory = SDL_AndroidGetExternalStoragePath();
    return directory && chdir(directory) == 0;
}

const char* GameProfileParent() { return "."; }
const char* GetEnhancementSaveDirectory() { return "."; }

const char* EnhancementAssetRoot() { return ""; }
