#pragma once

#include "performance_mode.h"
#include "drive.h"
#include <cstdint>

enum class DriveCamera : char;

bool QuestBenchmarkConfigure(int argc, char** argv);
DriveCamera QuestBenchmarkCamera();
void QuestBenchmarkStartRide();
void QuestBenchmarkStop();
void QuestBenchmarkSpawn(int& x, int& z, int& heading);
DriveInput QuestBenchmarkInput();
void QuestBenchmarkPose(DriveView& view, float offset);
void QuestBenchmarkBeginFrame();
void QuestBenchmarkAfterFrame(int64_t displayTime, bool focusedStereo, int width, int height);
