#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <AL/al.h>
#include <AL/alc.h>
#include <SDL_audio.h>
extern "C" {
#include <libavcodec/avcodec.h>
}
#include "driver2.h"
#include "C/sound.h"
#include "C/camera.h"
#include "C/mission.h"
#include "C/gamesnd.h"
#include "C/system.h"
#include "streets.h"
#include "street_audio.h"
#include "cabin_audio.h"
#include "enhancements/settings.h"
#include "platform_runtime.h"
#include <string>

namespace {
struct Voice {
    ALuint buffer{}, source{};
    float x{}, y{}, z{}, gain{}, range{};
    bool attempted{}, ready{};
};
std::array<Voice, int(StreetSound::count)> voices;
constexpr int rate = 16000, seconds = 6;
constexpr float tau = 6.2831853f;

// Mission 40 plays the first sample in this bank while tracking Lenny's helicopter.
// Read it at city load without reserving a mission SPU channel or replacing its bank.
bool loadRotorRecording(ALuint buffer) {
    char path[] = "SOUND\\VOICES2.BLK";
    int offsets[2]{};
    if (!FileExists(path) ||
        LoadfileSeg(path, reinterpret_cast<char*>(offsets), SBK_ID_MISSION_40 * 4, sizeof(offsets)) != sizeof(offsets))
        return false;
    struct Header {
        uint32_t count, address, bytes, loop, hz;
    } header{};
    if (offsets[0] < 73 * 4 || offsets[1] <= offsets[0] || offsets[1] > 64 * 1024 * 1024)
        return false;
    const unsigned bankSize = offsets[1] - offsets[0];
    if (bankSize < sizeof(header) || bankSize > 256 * 1024 ||
        LoadfileSeg(path, reinterpret_cast<char*>(&header), offsets[0], sizeof(header)) != sizeof(header) ||
        !header.count || header.count > 35 || !header.loop || header.hz < 4000 || header.hz > 48000 ||
        !header.bytes || header.bytes % 16)
        return false;
    const unsigned table = 4 + 16 * header.count;
    if (table > bankSize || header.address > bankSize - table || header.bytes > bankSize - table - header.address)
        return false;

    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_ADPCM_PSX);
    if (!codec) return false;
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    bool loaded = false;
    if (ctx && packet && frame && av_new_packet(packet, header.bytes) == 0) {
        ctx->sample_rate = header.hz;
        ctx->block_align = 16;
        av_channel_layout_default(&ctx->ch_layout, 1);
        const int start = offsets[0] + table + header.address;
        if (LoadfileSeg(path, reinterpret_cast<char*>(packet->data), start, packet->size) == packet->size &&
            avcodec_open2(ctx, codec, nullptr) == 0 && avcodec_send_packet(ctx, packet) == 0 &&
            avcodec_receive_frame(ctx, frame) == 0 && frame->format == AV_SAMPLE_FMT_S16P &&
            frame->nb_samples == int(header.bytes / 16 * 28)) {
            alBufferData(buffer, AL_FORMAT_MONO16, frame->data[0], frame->nb_samples * sizeof(int16_t), header.hz);
            ALint bytes = 0;
            alGetBufferi(buffer, AL_SIZE, &bytes);
            loaded = bytes > 0;
        }
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&ctx);
    return loaded;
}

void loadBuffer(ALuint buffer, StreetSound sound) {
    if (sound == StreetSound::rotor && loadRotorRecording(buffer))
        return;
    if (sound >= StreetSound::park) {
        constexpr const char* files[] = {
            "districts/park.wav",           "districts/shops.wav",          "districts/industry.wav",
            "districts/avenue.wav",         "districts/canopy-wind.wav",    "districts/conversation-1.wav",
            "districts/conversation-2.wav", "districts/conversation-3.wav", "districts/conversation-4.wav",
            "districts/conversation-5.wav", "districts/conversation-6.wav", "districts/cycle-bell.wav",
            "districts/door-latch.wav",     "districts/cart-rattle.wav",
            "districts/gunshot-1.wav",      "districts/gunshot-2.wav",      "districts/gunshot-3.wav"};
        static_assert(std::size(files) == int(StreetSound::count) - int(StreetSound::park));
        SDL_AudioSpec spec{};
        Uint8* bytes{};
        Uint32 length{};
        const std::string path = std::string(EnhancementAssetRoot()) + files[int(sound) - int(StreetSound::park)];
        if (!SDL_LoadWAV(path.c_str(), &spec, &bytes, &length)) return;
        const bool usable = spec.format == AUDIO_S16LSB && spec.channels == 1;
        if (usable) alBufferData(buffer, AL_FORMAT_MONO16, bytes, length, spec.freq);
        SDL_FreeWAV(bytes);
        if (!usable) return;
    } else {
        std::vector<int16_t> samples(rate * seconds);
        uint32_t seed = 923761u;
        float smooth = 0, bass = 0, grit = 0;
        for (int i = 0; i < int(samples.size()); ++i) {
            seed = 1664525u * seed + 1013904223u;
            const float noise = (seed >> 8) / 8388608.f - 1.f, t = i / float(rate);
            smooth += .14f * (noise - smooth);
            bass += .022f * (smooth - bass);
            grit += .47f * (noise - grit);
            float s;
            if (sound == StreetSound::water) {
                const float swell = .5f + .33f * cosf(tau * t / 3.f) + .16f * sinf(tau * t / seconds);
                s = bass * 2.6f + swell * swell * (.85f * grit + smooth);
            } else if (sound == StreetSound::railway) {
                const float joint = fmodf(t, .75f);
                const float wheels = expf(-38.f * joint) + (joint > .11f ? expf(-42.f * (joint - .11f)) : 0.f);
                s = bass * 2.7f + .09f * sinf(tau * 54 * t) +
                    wheels * (1.4f * smooth + .18f * sinf(tau * 182 * t));
            } else if (sound == StreetSound::rotor) {
                // Fallback for installations missing the mission bank. Give each
                // blade strike midrange content that carries over the car engine.
                const float beat = .5f + .5f*cosf(tau*12.f*t + .24f*sinf(tau*t));
                const float pulse = beat*beat*beat*beat;
                s = (bass*2.8f + smooth*.92f + .34f*sinf(tau*144.f*t) + .24f*sinf(tau*288.f*t))*(.32f+pulse)
                    + .085f*sinf(tau*420.f*t);
            } else {
                const float notes[] = {659.f, 831.f, 988.f, 740.f};
                const float onsets[] = {.4f, .62f, 1.04f, 3.85f};
                s = 1.3f * bass;
                for (int n = 0; n < 4; ++n) {
                    float age = t - onsets[n];
                    if (age >= 0 && age < 1.f)
                        s += .24f * std::min(age * 65.f, 1.f) * expf(-6.f * age) * sinf(tau * notes[n] * age);
                }
            }
            float edge = std::clamp(std::min(i, int(samples.size()) - 1 - i) / 180.f, 0.f, 1.f);
            samples[i] = int16_t(std::clamp(s * edge, -1.f, 1.f) * 32767);
        }
        alBufferData(buffer, AL_FORMAT_MONO16, samples.data(), samples.size() * sizeof(samples[0]), rate);
    }
}

void prepare(Voice &voice, StreetSound sound) {
    if (!alcGetCurrentContext() || voice.attempted)
        return;
    voice.attempted = true;
    ALuint buffer;
    if (sound == StreetSound::patrolRotor) {
        auto &civilian = voices[int(StreetSound::rotor)];
        prepare(civilian, StreetSound::rotor);
        buffer = civilian.buffer;
    } else {
        alGenBuffers(1, &voice.buffer);
        buffer = voice.buffer;
        if (buffer) loadBuffer(buffer, sound);
    }
    if (!buffer) return;
    ALint size = 0;
    alGetBufferi(buffer, AL_SIZE, &size);
    if (!size) return;
    alGenSources(1, &voice.source);
    if (!voice.source) return;
    CabinAudio::route(voice.source, sound >= StreetSound::gunshot1 ? CabinAudio::Source::gunshot : CabinAudio::Source::outside);
    alSourcei(voice.source, AL_BUFFER, buffer);
    alSourcei(voice.source, AL_SOURCE_RELATIVE, AL_TRUE);
    alSourcei(voice.source, AL_LOOPING, sound < StreetSound::speech1 ? AL_TRUE : AL_FALSE);
    alSourcef(voice.source, AL_ROLLOFF_FACTOR, 0);
    voice.ready = true;
}
} // namespace

void QuestPrepareStreetAudio(int level) {
    prepare(voices[int(StreetSound::patrolRotor)], StreetSound::patrolRotor);
    if (level == 1 || level == 3)
        prepare(voices[int(StreetSound::water)], StreetSound::water);
    for (int i=int(StreetSound::park); i<int(StreetSound::count); ++i)
        prepare(voices[i], StreetSound(i));
    if (level == 0)
        prepare(voices[int(StreetSound::railway)], StreetSound::railway);
    if (level == 2)
        prepare(voices[int(StreetSound::casino)], StreetSound::casino);
}

static float ambienceGain() {
    if (!EnhancementEnabled(Enhancement::ambience)) return 0.f;
    return GetEnhancementSettings().ambienceVolume * .01f * std::clamp((10000 + gMasterVolume) / 10000.f, 0.f, 1.f);
}

void QuestStreetSound(StreetSound sound, float x, float y, float z, float gain, float pitch) {
    auto &v = voices[int(sound)];
    gain *= ambienceGain();
    if (gain > .002f && !v.source)
        prepare(v, sound);
    if (!v.ready)
        return;
    const bool playing = v.gain > 0;
    if (gain > .001f) {
        const float follow = playing ? .4f : 1.f;
        v.x += (x - v.x) * follow;
        v.y += (y - v.y) * follow;
        v.z += (z - v.z) * follow;
    }
    v.gain += (gain - v.gain) * .12f;
    if (v.gain < .001f) {
        if (playing)
            alSourceStop(v.source);
        v.gain = 0;
        return;
    }
    QuestPositionAudio(v.source, v.x, v.y, v.z);
    alSourcef(v.source, AL_GAIN, v.gain);
    alSourcef(v.source, AL_PITCH, pitch);
    if (!playing)
        alSourcePlay(v.source);
}
static float cueGain(StreetSound sound, float x, float y, float z, float gain, float range) {
    const float dx = x - camera_position.vx, dy = y - camera_position.vy, dz = z - camera_position.vz;
    const bool gunshot = sound >= StreetSound::gunshot1;
    const int units = gunshot ? CityUnitsPerMetre(GameLevel) : 256;
    const float fade = std::max(0.f, 1.f - std::sqrt(dx * dx + dy * dy + dz * dz) / (units * range));
    return gain * fade * fade *
           (gunshot ? std::clamp((10000 + gMasterVolume) / 10000.f, 0.f, 1.f) : ambienceGain());
}

void QuestStreetCue(StreetSound sound, float x, float y, float z, float gain, float range, float pitch) {
    auto& v = voices[int(sound)];
    if (!v.ready)
        prepare(v, sound);
    if (!v.ready)
        return;
    ALint state;
    alGetSourcei(v.source, AL_SOURCE_STATE, &state);
    if (state == AL_PLAYING && sound < StreetSound::gunshot1)
        return;
    const float level = cueGain(sound, x, y, z, gain, range);
    if (level < .002f) return;
    v.x = x;
    v.y = y;
    v.z = z;
    v.gain = gain;
    v.range = range;
    QuestPositionAudio(v.source, x, y, z);
    alSourcef(v.source, AL_GAIN, level);
    alSourcef(v.source, AL_PITCH, pitch);
    alSourcePlay(v.source);
}

void QuestVoiceTurn(unsigned tick, unsigned seed, unsigned speakerSeed, bool second, float x, float y, float z) {
    const unsigned turn = 76 + seed % 32, clock = tick + seed;
    if (clock % turn != 3 || bool((clock / turn) & 1) != second)
        return;
    // Use the shared pair seed so the reply always answers the current question.
    const unsigned bank = (seed ^ (seed >> 8)) % 3;
    const unsigned take = (bank + clock / (2 * turn)) % 3 + (second ? 3 : 0);
    QuestStreetCue(StreetSound(int(StreetSound::speech1) + take), x, y, z, .24f, 19.f,
                   .94f + .02f * (speakerSeed % 6));
}

void QuestStreetListener() {
    for (size_t i = 0; i < voices.size(); ++i) {
        auto& v = voices[i];
        if (v.gain <= 0)
            continue;
        if (v.range > 0) {
            ALint state;
            alGetSourcei(v.source, AL_SOURCE_STATE, &state);
            if (state != AL_PLAYING) {
                v.gain = 0;
                continue;
            }
            alSourcef(v.source, AL_GAIN, cueGain(StreetSound(i), v.x, v.y, v.z, v.gain, v.range));
        }
        QuestPositionAudio(v.source, v.x, v.y, v.z);
    }
}
void QuestSilenceStreets() {
    for (auto &v : voices) {
        if (v.gain > 0)
            alSourceStop(v.source);
        v.gain = 0;
    }
}
void QuestCloseStreetAudio() {
    for (auto &v : voices)
        if (v.source)
            alDeleteSources(1, &v.source);
    for (auto &v : voices) {
        if (v.buffer)
            alDeleteBuffers(1, &v.buffer);
        v = {};
    }
}
