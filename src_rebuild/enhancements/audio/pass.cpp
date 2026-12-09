#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <AL/al.h>
#include <AL/alc.h>
#include "driver2.h"
#include "game_host.h"
#include "drive.h"
#include "pass.h"
#include "cabin_audio.h"
#include "street_events.h"
#include "streets.h"
#include "street_audio.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/debris.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/players.h"
#include "C/sound.h"

namespace {
struct Emitter {
    float x{}, y{}, z{}, gain{}, speed{};
};
enum Sound { wind, masonry, gravel, bodywork, panelRing, dryRoad, soundCount };
struct Scrape {
    Emitter contact{};
    ContactSurface surface{};
    float pressure{};
};
Emitter gust[2];
Emitter roadTyres;
Scrape scrape[2];
struct Voice {
    ALuint id{};
    float gain{};
    Emitter emitter{};
};
Voice voices[soundCount][2]; // sound, then vehicle side
ALuint buffers[soundCount]{};
int pulseDelay[2]{};
struct Pulse { float amplitude{}; int ms{}; };
struct HandFeedback {
    int previousImpactMs{};
    Pulse impact{}, pending{}, playing{};
};
HandFeedback hands[2];
int airborneTicks;
float fallSpeed;
bool touchedGround;
float headRotation[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
float headOffset[3]{};
float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }

constexpr int sampleRate = 22050, loopSamples = sampleRate * 2;

// A short impulse makes a sheet of steel ring at several unrelated frequencies.
struct Mode {
    float feedback, decay, last{}, older{};
    Mode(float hz, float radius) : feedback(2.f * radius * cosf(6.2831853f * hz / sampleRate)),
                                   decay(radius * radius) {}
    float tick(float drive) {
        const float next = drive + feedback * last - decay * older;
        older = last;
        last = next;
        return next;
    }
};

void createAudio() {
    if (buffers[0] || !alcGetCurrentContext()) return;
    constexpr int overlap = 256;
    std::array<int16_t, loopSamples + overlap> pcm;
    alGenBuffers(soundCount, buffers);
    for (int effect = 0; effect < soundCount; ++effect) {
        uint32_t noise = 21891 + effect * 7919;
        float low = 0, body = 0, grain = 0, grit = 0, phase = 0;
        Mode panel(327.f, .988f), seam(917.f, .994f), edge(1763.f, .996f);
        for (int i = 0; i < int(pcm.size()); ++i) {
            noise = 1664525u * noise + 1013904223u;
            const float white = (noise >> 8) / 8388608.f - 1.f;
            low += .13f * (white - low);
            body += .028f * (low - body);
            float sample;
            if (effect == wind) {
                sample = (low - body) * 2.8f + body;
                sample *= std::clamp(std::min(i, loopSamples - 1 - i) / 96.f, 0.f, 1.f);
            } else if (effect == dryRoad) {
                // Continuous tread hiss over the low rumble of tyres on pavement.
                sample = 1.5f * (low - body) + 2.4f * body;
            } else {
                // Grains catch and release at irregular intervals along the contact patch.
                const float hit = white > .989f ? (white - .989f) * 90.f : 0.f;
                grain = std::max(hit, grain * .993f);
                grit += .42f * (white - grit);
                if (effect == masonry) {
                    sample = (2.9f * low + 1.6f * body) * (.26f + .74f * grain);
                } else if (effect == gravel) {
                    sample = (white - grit) * grain * grain + .22f * panel.tick(hit * .11f);
                } else if (effect == bodywork) {
                    const float drag = (grit - low) * (.12f + .65f * grain);
                    sample = .46f * panel.tick(drag * .060f) + .55f * seam.tick(drag * .14f) + .36f * drag;
                } else {
                    // Stick-slip chatter excites the panel edges in short uneven runs.
                    phase += (.021f + .011f * grain + .003f * body);
                    const bool slipped = phase >= 1.f;
                    if (slipped) phase -= 1.f;
                    const float impulse = slipped ? grain * grain : 0.f;
                    sample = .42f * edge.tick(impulse * .62f) + .24f * seam.tick((hit + impulse) * .34f);
                }
            }
            pcm[i] = int16_t(std::clamp(sample, -1.f, 1.f) * 32760);
        }
        if (effect != wind) {
            for (int i = 0; i < overlap; ++i)
                pcm[i] = ((overlap-i)*pcm[loopSamples+i] + i*pcm[i]) / overlap;
        }
        alBufferData(buffers[effect], AL_FORMAT_MONO16, pcm.data(), loopSamples * sizeof(pcm[0]), sampleRate);
        const int emitters = effect == dryRoad ? 1 : 2;
        for (int side = 0; side < emitters; ++side) {
            auto& v = voices[effect][side];
            alGenSources(1, &v.id);
            CabinAudio::route(v.id, effect == wind ? CabinAudio::Source::outside : CabinAudio::Source::playerCar);
            alSourcei(v.id, AL_BUFFER, buffers[effect]);
            alSourcei(v.id, AL_LOOPING, AL_TRUE);
            alSourcei(v.id, AL_SOURCE_RELATIVE, AL_TRUE);
            alSourcef(v.id, AL_ROLLOFF_FACTOR, 0);
        }
    }
}
void position(Voice& v) {
    QuestPositionAudio(v.id, v.emitter.x, v.emitter.y, v.emitter.z);
}
void updateVoice(Sound effect, int side, Emitter e, float mix = 1.f) {
    Voice& v = voices[effect][side];
    if (e.gain > 0 && !buffers[0]) createAudio();
    if (!v.id) return;
    const bool playing = v.gain > .006f;
    if (e.gain * mix > 0) v.emitter = e;
    const float target = e.gain * mix * (effect == wind ? .20f : .62f) * clamp01((10000 + gMasterVolume) / 10000.f);
    const float attack = effect == wind ? .45f : .78f;
    v.gain += (target - v.gain) * (target > v.gain ? attack : .35f);
    if (v.gain <= .006f) {
        if (playing) alSourceStop(v.id);
        v.gain = 0;
        return;
    }
    position(v);
    alSourcef(v.id, AL_GAIN, v.gain);
    const float pitch = effect == wind ? .80f + .50f * v.emitter.speed :
                        effect == panelRing ? .88f + .24f * v.emitter.speed : .65f + .75f * v.emitter.speed;
    alSourcef(v.id, AL_PITCH, pitch);
    if (!playing) {
        if (effect != wind) {
            const uint32_t offset = uint32_t(CameraCnt) * 1877u + side * 613u + effect * 419u;
            alSourcei(v.id, AL_SAMPLE_OFFSET, offset % loopSamples);
        }
        alSourcePlay(v.id);
    }
}
float extent(const OrientedBox& b, float x, float z) {
    float result = 0;
    for (const auto& r : b.radii)
        result += fabsf(r.vx * x + r.vz * z);
    return result;
}
void passing(const CAR_DATA& car, const CAR_DATA& other) {
    const auto& a = car.hd.oBox;
    const auto& b = other.hd.oBox;
    const float dx = b.location.vx - a.location.vx, dz = b.location.vz - a.location.vz;
    if (fabsf(dx) > 2500 || fabsf(dz) > 2500 ||
        abs(b.location.vy - a.location.vy) > a.length[1] + b.length[1] + 64)
        return;
    const auto& m = car.hd.where.m;
    const float rx = m[0][0] / float(ONE), rz = m[2][0] / float(ONE);
    const float fx = m[0][2] / float(ONE), fz = m[2][2] / float(ONE);
    const float side = dx * rx + dz * rz, fore = dx * fx + dz * fz;
    const float lateral = fabsf(side) - a.length[0] - extent(b, rx, rz);
    const float endGap = fabsf(fore) - a.length[2] - extent(b, fx, fz);
    if (fabsf(side) < a.length[0] || lateral > 380 || endGap > 380) return;
    // The other box's axes reject diagonal cars whose projected extents overlap.
    float gap = std::max(lateral, endGap);
    for (int axis : {0, 2}) {
        const auto& om = other.hd.where.m;
        float x = om[0][axis] / float(ONE), z = om[2][axis] / float(ONE);
        gap = std::max(gap, fabsf(dx * x + dz * z) - b.length[axis] - extent(a, x, z));
    }
    const auto& v = car.st.n.linearVelocity;
    const auto& w = other.st.n.linearVelocity;
    float speed = clamp01((hypotf(float(v[0]) - w[0], float(v[2]) - w[2]) / ONE - 40.f) / 115.f);
    float gain = speed * clamp01(1.f - std::max(0.f, gap) / 380.f);
    int hand = side > 0;
    if (gain <= gust[hand].gain) return;
    const float x = (hand ? 1.f : -1.f) * (a.length[0] + std::max(0.f, lateral));
    const float z = std::clamp(fore, -float(a.length[2] + 140), float(a.length[2] + 140));
    gust[hand] = {a.location.vx + x * rx + z * fx, -float(a.location.vy), a.location.vz + x * rz + z * fz, gain,
                  speed};
}
void queuePulse(int side, float amplitude, int ms) {
    auto& pending = hands[side].pending;
    pending.amplitude = std::max(pending.amplitude, amplitude);
    pending.ms = std::max(pending.ms, ms);
}
void landing(const CAR_DATA& car) {
    int compression = 0;
    for (const auto& wheel : car.hd.wheel)
        compression = std::max(compression, int(wheel.susCompression));
    if (compression == 0) {
        if (touchedGround) {
            ++airborneTicks;
            fallSpeed = std::max(fallSpeed, -car.st.n.linearVelocity[1] / float(ONE));
        }
        return;
    }
    if (airborneTicks >= 3 && fallSpeed > 5.f) {
        const float load = clamp01((fallSpeed - 5.f) / 58.f) * (.65f + .35f * clamp01(compression / 32.f));
        for (int hand = 0; hand < 2; ++hand)
            queuePulse(hand, .40f + .60f * sqrtf(load), 55 + int(225 * load));
    }
    airborneTicks = 0;
    fallSpeed = 0;
    touchedGround = true;
}
void playFeedback(int side) {
    auto& hand = hands[side];
    // Collapse physics substeps into one onset. Sustained pressure is handled by the scrape pulses.
    if (hand.impact.ms > hand.previousImpactMs + 10)
        queuePulse(side, hand.impact.amplitude, hand.impact.ms);
    hand.previousImpactMs = std::max(hand.impact.ms, hand.previousImpactMs * 3 / 5);
    if (hand.pending.amplitude > 0 &&
        (hand.playing.ms <= 0 || hand.pending.amplitude > hand.playing.amplitude + .06f ||
         (hand.pending.amplitude >= hand.playing.amplitude && hand.pending.ms > hand.playing.ms))) {
        hand.pending.ms = std::max(hand.pending.ms, hand.playing.ms);
        hand.playing = hand.pending;
        RumbleController(side, hand.playing.amplitude, hand.playing.ms);
    }
}
} // namespace
void QuestPositionAudio(unsigned source, float x, float y, float z) {
    float delta[] = {x - camera_position.vx, y - camera_position.vy,
                     z - camera_position.vz};
    float seat[3]{}, head[3]{};
    for (int a = 0; a < 3; ++a) {
        for (int k = 0; k < 3; ++k)
            seat[a] += camera_matrix.m[k][a] * delta[k] / (ONE * 256.f);
        seat[a] -= headOffset[a];
    }
    for (int a = 0; a < 3; ++a)
        for (int k = 0; k < 3; ++k)
            head[a] += headRotation[k][a] * seat[k];
    alSource3f(source, AL_POSITION, head[0], -head[1], -head[2]);
}
void QuestInitPassEffects() {
    QuestSilencePassEffects();
    createAudio();
}
void QuestBeginPassTick() {
    roadTyres = {};
    for (int hand = 0; hand < 2; ++hand) {
        hands[hand].pending = {};
        hands[hand].impact = {};
        hands[hand].playing.ms = std::max(0, hands[hand].playing.ms - 33);
        gust[hand] = {};
        scrape[hand] = {};
        if (pulseDelay[hand]) --pulseDelay[hand];
    }
}
void QuestDryRoadTyres(const CAR_DATA& car, int wheelsOnPavement) {
    const float speed = clamp01((car.hd.speed - 10.f) / CityLength(GameLevel, 120));
    const auto& pos = car.hd.where.t;
    roadTyres = {float(pos[0]), -float(pos[1]), float(pos[2]), speed * wheelsOnPavement * .25f, speed};
}
void QuestCarContact(const CAR_DATA& c, ContactSurface surface, int depth, int x, int y, int z, int nx, int nz, int vx, int vz) {
    if (c.controlType != CONTROL_TYPE_PLAYER || c.id != MainPlayer.playerCarId) return;
    const auto& m = c.hd.where.m;
    float normalLength = hypotf(nx, nz);
    if (normalLength < 1) return;
    const float lateral = fabsf(nx * float(m[0][0]) + nz * float(m[2][0])) / (ONE * normalLength);
    const int hand = ((x - c.hd.oBox.location.vx) * float(m[0][0]) +
                      (z - c.hd.oBox.location.vz) * float(m[2][0])) > 0;
    // The two collision solvers report opposite normal conventions.
    const float normalSpeed = (float(vx) * nx + float(vz) * nz) / (normalLength * ONE);
    const float closing = surface == ContactSurface::bodywork ? normalSpeed : -normalSpeed;
    if (closing > 46.f && FrameCnt > 2) QuestWitnessImpact(x,y,z);
    if (closing > 7.f && FrameCnt > 2) {
        const float impact = .32f + .68f * sqrtf(clamp01((closing - 7.f) / 64.f));
        // Keep duration sensitive to closing speed after amplitude reaches the Touch motor's limit.
        const float load = clamp01((closing - 7.f) / 120.f);
        const float material = surface == ContactSurface::breakable ? .62f : 1.f;
        for (int side = 0; side < 2; ++side) {
            const float weight = material * (side == hand ? 1.f : 1.f - clamp01(lateral));
            if (weight * impact <= .10f) continue;
            auto& hit = hands[side].impact;
            hit.amplitude = std::max(hit.amplitude, weight * impact);
            hit.ms = std::max(hit.ms, 30 + int(250.f * load * weight));
        }
    }
    if (lateral < .68f || surface == ContactSurface::breakable) return;
    const float slide = fabsf(float(vx) * nz - float(vz) * nx) / (normalLength * ONE);
    const float gain = clamp01((slide - 12.f) / 88.f);
    const float pressure = clamp01(std::max(0, depth) / 18.f + std::max(0.f, closing) / 55.f);
    auto& hit = scrape[hand];
    if (gain > hit.contact.gain || (gain == hit.contact.gain && pressure > hit.pressure))
        hit = {{float(x), float(-y), float(z), gain, clamp01(slide / 150.f)}, surface, pressure};
}
void QuestStepPassEffects() {
    if (MainPlayer.playerCarId >= 0 && MainPlayer.playerCarId < MAX_CARS) {
        auto& car = car_data[MainPlayer.playerCarId];
        landing(car);
        for (int i = 0; i < MAX_CARS; ++i)
            if (i != car.id && car_data[i].controlType != CONTROL_TYPE_NONE && car_data[i].ap.carCos)
                passing(car, car_data[i]);
        for (int side = 0; side < 2; ++side) {
            const auto& e = scrape[side].contact;
            if (e.gain > .035f && !pulseDelay[side]) {
                VECTOR p = {int(e.x), int(e.y), int(e.z)};
                VECTOR drift = {car.st.n.linearVelocity[0] / ONE, -17, car.st.n.linearVelocity[2] / ONE};
                Setup_Sparks(&p, &drift, 1 + int(e.gain * 3), 0);
                queuePulse(side, .27f + .53f * sqrtf(e.gain), 30 + int(65 * e.gain * (.3f + .7f * scrape[side].pressure)));
                pulseDelay[side] = 4;
            }
            gust[side].gain *= 1.f - e.gain;
        }
    }
    updateVoice(dryRoad, 0, roadTyres, .24f);
    for (int side = 0; side < 2; ++side) {
        playFeedback(side);
        const auto& hit = scrape[side];
        const bool wall = hit.surface == ContactSurface::scenery;
        updateVoice(wind, side, gust[side]);
        const float base = .62f + .38f * hit.pressure;
        updateVoice(masonry, side, hit.contact, wall ? base : 0.f);
        updateVoice(gravel, side, hit.contact, wall ? .75f * hit.pressure : 0.f);
        updateVoice(bodywork, side, hit.contact, wall ? 0.f : base);
        updateVoice(panelRing, side, hit.contact, wall ? 0.f : .16f + .76f * hit.pressure);
    }
}
void QuestPassListener(const DriveView& head) {
    memcpy(headRotation, head.rotation, sizeof(headRotation));
    memcpy(headOffset, head.offset, sizeof(headOffset));
    QuestStreetListener();
    for (auto& row : voices)
        for (auto& v : row)
            if (v.gain > 0) position(v);
}
void QuestSilencePassEffects() {
    CabinAudio::reset();
    QuestSilenceStreets();
    for (int side = 0; side < 2; ++side) {
        if (hands[side].playing.ms > 0) RumbleController(side, 0.f, 0);
        hands[side] = {};
    }
    std::fill(std::begin(pulseDelay), std::end(pulseDelay), 0);
    airborneTicks = 0;
    fallSpeed = 0;
    touchedGround = false;
    for (auto& row : voices)
        for (auto& v : row)
            if (v.gain > 0) {
                alSourceStop(v.id);
                v.gain = 0;
            }
}
void QuestClosePassEffects() {
    CabinAudio::close();
    QuestCloseStreetAudio();
    for (auto& row : voices)
        for (auto& v : row) {
            if (v.id) alDeleteSources(1, &v.id);
            v = {};
        }
    if (buffers[0]) alDeleteBuffers(soundCount, buffers);
    std::fill(std::begin(buffers), std::end(buffers), 0);
}
