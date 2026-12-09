#include "cabin_audio.h"
#include <array>
#include <cmath>
#include <cstdio>
#define AL_ALEXT_PROTOTYPES
#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alext.h>
#include <AL/efx.h>

int main() {
    // Render an actual mix without depending on the system playback device.
    if (!alcIsExtensionPresent(nullptr, "ALC_SOFT_loopback")) return 77;
    auto* device = alcLoopbackOpenDeviceSOFT(nullptr);
    if (!device) return 77;
    const ALCint format[] = {ALC_FREQUENCY, 48000, ALC_FORMAT_CHANNELS_SOFT, ALC_MONO_SOFT,
                             ALC_FORMAT_TYPE_SOFT, ALC_FLOAT_SOFT, 0};
    auto* context = alcCreateContext(device, format);
    if (!context || !alcIsExtensionPresent(device, ALC_EXT_EFX_NAME)) {
        if (context) alcDestroyContext(context);
        alcCloseDevice(device);
        return 77;
    }
    alcMakeContextCurrent(context);
    ALuint source, buffer;
    alGenSources(1, &source);
    alGenBuffers(1, &buffer);
    std::array<short, 4800> tone;
    constexpr double tau = 6.283185307179586;
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = short(5000 * (std::sin(tau * 200 * i / 48000) + std::sin(tau * 6000 * i / 48000)));
    alBufferData(buffer, AL_FORMAT_MONO16, tone.data(), tone.size() * sizeof(short), 48000);
    alSourcei(source, AL_BUFFER, buffer);
    alSourcei(source, AL_LOOPING, AL_TRUE);
    alSourcePlay(source);

    auto levels = [&]() {
        std::array<float, 4800> samples;
        alcRenderSamplesSOFT(device, samples.data(), samples.size());
        alcRenderSamplesSOFT(device, samples.data(), samples.size());
        std::array<double, 2> gain;
        for (int band = 0; band < 2; ++band) {
            double re = 0, im = 0;
            for (size_t i = 0; i < samples.size(); ++i) {
                const double angle = tau * (band ? 6000 : 200) * i / 48000;
                re += samples[i] * std::cos(angle);
                im += samples[i] * std::sin(angle);
            }
            gain[band] = std::hypot(re, im);
        }
        return gain;
    };
    using CabinAudio::Source;
    CabinAudio::route(source, Source::outside);
    const auto open = levels();
    for (int i = 0; i < 3; ++i) CabinAudio::step(true);
    const auto halfway = levels();
    for (int i = 0; i < 3; ++i) CabinAudio::step(true);
    const auto street = levels();
    CabinAudio::route(source, Source::playerCar);
    const auto engine = levels();
    CabinAudio::route(source, Source::gunshot);
    const auto shot = levels();
    CabinAudio::route(source, Source::unfiltered); // Speech or menu takes over the same voice.
    const auto speech = levels();
    CabinAudio::route(source, Source::outside);
    for (int i = 0; i < 6; ++i) CabinAudio::step(false);
    const auto restored = levels();
    bool ok = true;
    for (int band = 0; band < 2; ++band) {
        ok &= open[band] > 0 && street[band] < halfway[band] && halfway[band] < open[band];
        ok &= street[band] < engine[band] && engine[band] < open[band];
        ok &= street[band] < shot[band] && shot[band] < open[band];
        ok &= std::abs(speech[band] / open[band] - 1) < .002;
        ok &= std::abs(restored[band] / open[band] - 1) < .002;
        std::printf("%d Hz: street %.2f dB, car %.2f dB, speech %.2f dB\n", band ? 6000 : 200,
                    20 * std::log10(street[band] / open[band]), 20 * std::log10(engine[band] / open[band]),
                    20 * std::log10(speech[band] / open[band]));
    }
    ok &= street[1] / open[1] < .5 * street[0] / open[0];
    ok &= shot[1] / open[1] > .5 * shot[0] / open[0];
    CabinAudio::close();
    alDeleteSources(1, &source);
    alDeleteBuffers(1, &buffer);
    ok &= alGetError() == AL_NO_ERROR;
    alcMakeContextCurrent(nullptr);
    alcDestroyContext(context);
    alcCloseDevice(device);
    return ok ? 0 : 1;
}
