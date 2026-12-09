#pragma once

struct PAD;

namespace Driver1::Credits {
bool launch();
bool active();
void applySpawn(int& x, int& z, int& heading);
void step(PAD& pad);
bool applyRecordedFrame();
void drawTraffic(float fraction);
void draw();
void finish();
void clear();
}
