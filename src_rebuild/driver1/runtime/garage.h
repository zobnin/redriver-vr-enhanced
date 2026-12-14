#pragma once
void D1Garage_Reset();
void D1Garage_ResetTimer();
void D1Garage_LoadSpeech();
void D1Garage_Step(CAR_DATA* car);
void D1Garage_Draw();

// IVIEW.BIN 0x7a4, 0xd80: only the first tick of the spin requires fast reverse.
inline bool D1Garage_Reverse180(const CAR_DATA& car, int yaw, int& frames) {
    if (yaw <= 200 || (frames == 0 && (car.hd.wheel_speed >> 12) > -101)) {
        frames = 0;
        return false;
    }
    return ++frames > 20;
}
