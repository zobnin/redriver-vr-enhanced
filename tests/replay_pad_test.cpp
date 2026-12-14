#include "driver2.h"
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
