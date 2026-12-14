#include "driver2.h"
#include "C/handling.h"
#include "C/pad.h"
#include "C/replays.h"
#include "pedals.h"
#include <cstdio>

PLAYER player[MAX_PLAYERS]{};
unsigned char NumPlayers = 1;
char NoPlayerControl = 0;
int CameraCnt = 0, ClearCameras = 0;

int main() {
    REPLAY_PARAMETER_BLOCK parameters{};
    ReplayParameterPtr = &parameters;
    PADRECORD tape[2]{};
    auto& stream = ReplayStreams[0];
    stream.PadRecordBufferEnd = tape + 2;

    // US PS1 wheel angles after steering and centring. Negative angles round
    // down to the next multiple of four before centring, as on the console.
    constexpr int normal[] = {-228, -152, -88, -40, -4, 0, 0, 0, 0, 0, 0, 36, 84, 148, 224};
    constexpr int fast[] = {-452, -316, -204, -120, -52, -8, 0, 0, 0, 4, 52, 116, 204, 312, 452};
    for (int raw = -128; raw <= 127; ++raw) {
        constexpr int edges[] = {46, 57, 69, 81, 93, 105, 117};
        int index = 7;
        for (int edge : edges) index += (raw >= edge) - (raw <= -edge);
        for (bool quick : {false, true}) {
            for (int pressure : {0, 64, QuestPedals::full}) {
                unsigned pad = QuestPedals::withPressure(pressure ? CAR_PAD_BRAKE : 0, pressure);
                if (quick) pad |= CAR_PAD_FASTSTEER;
                char steer = char(raw), type = 4;
                stream.PadRecordBuffer = tape;
                TimeToWay = 1;
                cjpRecord(0, &pad, &steer, &type);
                CAR_DATA car{};
                ApplyCarSteering(&car, pad, steer, type != 0);
                const int expected = quick ? fast[index] : normal[index];
                if (type != 4 || car.wheel_angle != expected) {
                    std::fprintf(stderr, "Stick %d fast %d brake %d: angle %d, expected %d\n",
                                 raw, quick, pressure, car.wheel_angle, expected);
                    return 1;
                }
            }
        }
    }

    CAR_DATA digital{};
    for (int tick = 0; tick < 12; ++tick) ApplyCarSteering(&digital, CAR_PAD_RIGHT, 0, false);
    if (digital.wheel_angle != 352) return 1;
    ApplyCarSteering(&digital, 0, 0, false);
    if (digital.wheel_angle != 288 || digital.hd.autoBrake) return 1;
    for (int tick = 0; tick < 14; ++tick)
        ApplyCarSteering(&digital, CAR_PAD_LEFT | CAR_PAD_FASTSTEER, 0, false);
    if (digital.wheel_angle != -511) return 1;

    // cjpRecord decodes the packed sample back into the live controls before the car moves.
    const unsigned actions[] = {0, CAR_PAD_WHEELSPIN, CAR_PAD_HANDBRAKE, CAR_PAD_LEAVECAR};
    for (unsigned action : actions) {
        for (int pressure = 0; pressure <= QuestPedals::full; ++pressure) {
            for (unsigned pedal : {CAR_PAD_ACCEL, CAR_PAD_BRAKE}) {
                const unsigned buttons = action | MPAD_R1 | (pressure ? pedal : 0);
                const unsigned expected = QuestPedals::withPressure(buttons, pressure);
                stream.PadRecordBuffer = tape;
                TimeToWay = 1;
                unsigned live = expected, replay = 0;
                char steer = 63, type = 4, replaySteer = 0, replayType = 0;
                cjpRecord(0, &live, &steer, &type);
                if (!cjpPlay(0, &replay, &replaySteer, &replayType) || live != expected || replay != expected ||
                    steer != 63 || replaySteer != steer || type != 4 || replayType != type) {
                    std::fprintf(stderr, "Expected pad %x, live %x, replay %x\n", expected, live, replay);
                    return 1;
                }
            }
        }
    }
}
