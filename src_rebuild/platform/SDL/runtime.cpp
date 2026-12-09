#include "port_log.h"
#include <cstdarg>
#include <cstdio>
#include "platform_runtime.h"
#include "C/loadsave.h"
#include <cstdlib>

void PortLog(PortLogLevel level, const char* tag, const char* format, ...) {
    std::fprintf(stderr, "[%s%s] ", tag, level == PortLogLevel::error ? " error" : "");
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fputc('\n', stderr);
}

bool PrepareGameDirectory() { return true; }
const char* GameProfileParent() { return std::getenv("HOME"); }

const char* GetEnhancementSaveDirectory() {
    static char folder[2048];
    if (!folder[0]) GetGameProfilePath(folder);
    return folder;
}

const char* EnhancementAssetRoot() { return "assets/"; }
