#include "driver2.h"
#include "C/pad.h"
#include "driver1/runtime/garage.h"
#include "driver1/runtime/vehicle_physics.h"
#include <array>
#include <cstdio>

int main() {
    CAR_COSMETICS chassis{};
    chassis.powerRatio = 4096;
    CAR_DATA player{}, target{};
    player.controlType = CONTROL_TYPE_PLAYER;
    player.ap.carCos = &chassis;
    auto check = [&](unsigned pad, const CAR_DATA* opponent, int expected) {
        const int actual = Driver1::padThrust(player, pad, opponent);
        if (actual == expected) return true;
        std::fprintf(stderr, "pad %u at (%d, %d): got %d, expected %d\n", pad, player.hd.where.t[0],
                     player.hd.where.t[2], actual, expected);
        return false;
    };
    bool ok = check(0, nullptr, 0) && check(CAR_PAD_ACCEL, nullptr, 7200);
    // The wheel sample can still qualify when the body has slowed below the
    // threshold on the first tick of a spin. Later ticks only require yaw.
    int frames = 0;
    player.hd.wheel_speed = -100 * ONE;
    ok &= !D1Garage_Reverse180(player, 201, frames) && frames == 0;
    player.hd.wheel_speed = -101 * ONE;
    ok &= !D1Garage_Reverse180(player, 200, frames) && frames == 0;
    ok &= !D1Garage_Reverse180(player, 201, frames) && frames == 1;
    ok &= !D1Garage_Reverse180(player, 200, frames) && frames == 0;
    player.hd.wheel_speed = 101 * ONE;
    ok &= !D1Garage_Reverse180(player, 201, frames) && frames == 0;
    player.hd.wheel_speed = -103 * ONE;
    player.st.n.linearVelocity[2] = -100 * ONE;
    ok &= !D1Garage_Reverse180(player, 203, frames) && frames == 1;
    player.hd.wheel_speed = player.st.n.linearVelocity[2] = 0;
    for (int tick = 2; tick <= 20; ++tick) ok &= !D1Garage_Reverse180(player, 201, frames);
    ok &= D1Garage_Reverse180(player, 201, frames) && frames == 21;
    ok &= Driver1::stoppingPad(123) == (CAR_PAD_BRAKE | CAR_PAD_HANDBRAKE);
    ok &= Driver1::stoppingPad(-123) == (CAR_PAD_ACCEL | CAR_PAD_HANDBRAKE);
    ok &= Driver1::stoppingPad(0) == CAR_PAD_HANDBRAKE;
    chassis.colBox.vz = 500;
    player.st.n.linearVelocity[0] = 1700;
    player.st.n.linearVelocity[1] = 1300;
    player.st.n.angularVelocity[1] = 400;
    player.hd.acc[0] = 900;
    player.hd.acc[1] = -320;
    player.hd.aacc[1] = 360;
    Driver1::applyParkingFriction(player, 0); // No locked rear tyre in contact.
    ok &= player.hd.acc[0] == 900 && player.hd.aacc[1] == 360;
    Driver1::applyParkingFriction(player, 4000);
    ok &= player.hd.acc[0] == -1700 && player.hd.aacc[1] == -400 && player.hd.acc[1] == -320;
    player.hd.acc[2] = 8500; // A collision exceeds available grip.
    Driver1::applyParkingFriction(player, 4000);
    ok &= player.hd.acc[2] >= 4500 && player.hd.acc[2] < 8500;
    player.hd.acc[2] = 0;
    player.st.n.angularVelocity[1] = 800000; // Rear axle sliding in a handbrake turn.
    Driver1::applyParkingFriction(player, 4000);
    ok &= player.hd.aacc[1] == -400;
    // Both coordinates are quantized independently before the original distance test.
    for (const auto& sample :
         {std::array<int, 3>{4095, 0, 6700}, {3072, 1024, 7400}, {5120, 2048, 7400}, {-5121, 0, 8000}}) {
        player.hd.where.t[0] = sample[0];
        player.hd.where.t[2] = sample[1];
        ok &= check(CAR_PAD_ACCEL, &target, sample[2]);
    }
    player.hd.changingGear = 1;
    ok &= check(CAR_PAD_ACCEL, &target, 1);
    player.controlType = CONTROL_TYPE_LEAD_AI;
    ok &= check(CAR_PAD_ACCEL, nullptr, 0);
    player.hd.changingGear = 0;
    ok &= check(CAR_PAD_ACCEL, nullptr, 7000);
    ok &= check(CAR_PAD_BRAKE | CAR_PAD_ACCEL, nullptr, -7000);
    player.hd.wheel_speed = -150 * 4096;
    ok &= check(CAR_PAD_BRAKE, nullptr, -3500);
    return ok ? 0 : 1;
}
