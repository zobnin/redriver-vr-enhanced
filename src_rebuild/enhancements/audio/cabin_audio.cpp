#include "cabin_audio.h"
#include <algorithm>
#include <array>
#include <vector>
#define AL_ALEXT_PROTOTYPES
#include <AL/al.h>
#include <AL/alc.h>
#include <AL/efx.h>

namespace CabinAudio {
namespace {
struct Voice {
    ALuint id;
    Source sound;
};
std::vector<Voice> voices;
struct FilterGain { float level, treble; };
// In a closed cabin the report loses level, but its sharp onset is still audible.
constexpr FilterGain cabinGain[] = {{.88f, .55f}, {.57f, .22f}, {.76f, .64f}};
static_assert(std::size(cabinGain) == size_t(Source::gunshot));
std::array<ALuint, std::size(cabinGain)> filters{};
constexpr int transitionTicks = 6; // 200 ms at the simulation rate.
int blend;
bool checkedDevice;

ALuint filterFor(Source sound) {
    if (!blend || sound == Source::unfiltered) return AL_FILTER_NULL;
    return filters[size_t(sound) - 1];
}

void updateFilters() {
    if (blend && !checkedDevice) {
        auto* context = alcGetCurrentContext();
        if (!context) return;
        checkedDevice = true;
        if (alcIsExtensionPresent(alcGetContextsDevice(context), ALC_EXT_EFX_NAME)) {
            alGenFilters(filters.size(), filters.data());
            for (ALuint filter : filters)
                if (filter) alFilteri(filter, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
        }
    }
    if (!filters[0]) return;
    if (blend) {
        const float t = float(blend) / transitionTicks;
        for (size_t i = 0; i < filters.size(); ++i) {
            alFilterf(filters[i], AL_LOWPASS_GAIN, 1.f + t * (cabinGain[i].level - 1.f));
            alFilterf(filters[i], AL_LOWPASS_GAINHF, 1.f + t * (cabinGain[i].treble - 1.f));
        }
    }
    // OpenAL copies filter properties when the filter is attached to a source.
    for (const auto& voice : voices)
        alSourcei(voice.id, AL_DIRECT_FILTER, filterFor(voice.sound));
}
}

void route(unsigned source, Source sound) {
    if (!source) return;
    auto voice = std::find_if(voices.begin(), voices.end(), [source](const Voice& v) { return v.id == source; });
    if (voice == voices.end()) {
        if (sound == Source::unfiltered) return;
        voices.push_back({source, sound});
    } else if (sound == voice->sound) {
        return;
    } else if (sound == Source::unfiltered) {
        voices.erase(voice);
    } else {
        voice->sound = sound;
    }
    if (blend && filters[0]) alSourcei(source, AL_DIRECT_FILTER, filterFor(sound));
}

void step(bool inside) {
    const int next = std::clamp(blend + (inside ? 1 : -1), 0, transitionTicks);
    if (next == blend) return;
    blend = next;
    updateFilters();
}

void reset() {
    if (!blend) return;
    blend = 0;
    updateFilters();
}

void close() {
    reset();
    voices.clear();
    if (filters[0]) alDeleteFilters(filters.size(), filters.data());
    filters = {};
    checkedDevice = false;
}
}
