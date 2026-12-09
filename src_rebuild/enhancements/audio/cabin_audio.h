#pragma once

namespace CabinAudio {
enum class Source { unfiltered, playerCar, outside, gunshot };

// A sound keeps its route until the source is reused or the audio device closes.
void route(unsigned source, Source sound);
void step(bool inside);
void reset();
void close();
}
