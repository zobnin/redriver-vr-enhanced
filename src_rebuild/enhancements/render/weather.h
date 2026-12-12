#pragma once

namespace CityWeather {
void reset();
void strike(float brightness);
float skyFlash();
// viewerTravel: trail the drops against the camera's motion (player camera only).
void step(int rainIntensity, bool viewerTravel);
void drawRain(float tickFraction, bool fromCabin);
}
