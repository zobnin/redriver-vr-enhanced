#pragma once

namespace CityWeather {
void reset();
void strike(float brightness);
float skyFlash();
void step(int rainIntensity);
void drawRain(float tickFraction, bool fromCabin);
}
