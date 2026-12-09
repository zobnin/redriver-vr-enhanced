#pragma once

enum class PortLogLevel { info, error };
void PortLog(PortLogLevel level, const char* tag, const char* format, ...);
