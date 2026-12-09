#include "driver2.h"
#include "driver1/mission_rules.h"
#include "C/cop_ai.h"
#include "C/mission.h"

void Driver1::PoliceRules::apply() const {
    gCopRespawnTime = respawnTicks;
    gCopDesiredSpeedScale = speed;
    gCopMaxPowerScale = power;
    gCopData.autoMaxPowerScaleLimit = powerGain;
    gCopData.autoDesiredSpeedScaleLimit = speedGain;
    gCopData.autoRespawnScaleLimit = respawnGain;
    gCopData.autoBatterPlayerTrigger = batterFelony;
    gCopData.roadblockTrigger = roadblockFelony;
    gCopData.immortal = immortal;
}
