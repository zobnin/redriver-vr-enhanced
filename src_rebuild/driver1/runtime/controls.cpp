#include "driver2.h"
#include "vehicle_physics.h"
#include "C/pad.h"

namespace Driver1 {
// Driver 1 holds the handbrake and opposes rolling in either direction when it takes control.
unsigned stoppingPad(int wheelSpeed) {
    if (wheelSpeed > 0) return CAR_PAD_HANDBRAKE | CAR_PAD_BRAKE;
    if (wheelSpeed < 0) return CAR_PAD_HANDBRAKE | CAR_PAD_ACCEL;
    return CAR_PAD_HANDBRAKE;
}

// Sliding tyres already have a speed-dependent force. Near rest, blend in the
// grip from the loaded rear contacts to stop and then hold against the slope.
void applyParkingFriction(CAR_DATA& car, int grip) {
    if (grip <= 0) return;
    const auto& state = car.st.n;
    const auto& box = car.ap.carCos->colBox;
    const int radius = MAX(box.vx, box.vz);
    const auto slip = [radius](int64_t x, int64_t z, int64_t yaw) {
        return ABS(x) + ABS(z) + ABS(yaw) * radius / ONE;
    };
    // Match the 15-unit wheel-speed threshold for sliding under braking.
    constexpr int slidingSpeed = 15 * ONE;
    const auto speed = slip(state.linearVelocity[0], state.linearVelocity[2], state.angularVelocity[1]);
    if (speed >= slidingSpeed) return;
    grip = int(grip * (slidingSpeed - speed) / slidingSpeed);
    const int64_t x = int64_t(state.linearVelocity[0]) + car.hd.acc[0];
    const int64_t z = int64_t(state.linearVelocity[2]) + car.hd.acc[2];
    const int64_t yaw = int64_t(state.angularVelocity[1]) + car.hd.aacc[1];
    const auto impulse = slip(x, z, yaw);
    if (impulse <= grip) {
        car.hd.acc[0] = -state.linearVelocity[0];
        car.hd.acc[2] = -state.linearVelocity[2];
        car.hd.aacc[1] = -state.angularVelocity[1];
        car.hd.wheel_speed = 0;
    } else {
        car.hd.acc[0] -= int(x * grip / impulse);
        car.hd.acc[2] -= int(z * grip / impulse);
        car.hd.aacc[1] -= int(yaw * grip / impulse);
    }
}

// US PS1 ProcessCarPad, 0x202ac..0x2046c. The player's chase boost
// uses squared distance in blocks of 1024 and three absolute thrust levels.
int padThrust(const CAR_DATA& car, unsigned pad, const CAR_DATA* chaseTarget) {
    int thrust;
    if (pad & CAR_PAD_BRAKE) {
        const int speed = FIXEDH(car.hd.wheel_speed);
        thrust = speed > -23 ? -7000 : ((speed + 278) * -7000) >> 8;
    } else if (pad & CAR_PAD_ACCEL) {
        const bool lead = car.controlType == CONTROL_TYPE_LEAD_AI;
        if (car.hndType == 0 && car.hd.changingGear) return lead ? 0 : 1;
        thrust = lead ? 7000 : 7200;
        if (chaseTarget) {
            const int dx = (car.hd.where.t[0] - chaseTarget->hd.where.t[0]) >> 10;
            const int dz = (car.hd.where.t[2] - chaseTarget->hd.where.t[2]) >> 10;
            const int64_t distance = int64_t(dx) * dx + int64_t(dz) * dz;
            thrust = distance > 30 ? 8000 : distance >= 10 ? 7400 : 6700;
        }
    } else {
        return 0;
    }
    return FIXEDH(car.ap.carCos->powerRatio * thrust);
}
} // namespace Driver1
