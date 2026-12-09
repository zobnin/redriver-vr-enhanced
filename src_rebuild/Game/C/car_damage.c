#include "driver2.h"
#include "bcollide.h"
#include "mission.h"
#include "driver1/runtime/damage.h"

// [D] [T]
void ApplyDamage(CAR_DATA *cp, char region, int value, char fakeDamage)
{
	const bool driver1 = IsDriver1City(GameLevel);
	const int limit = driver1 ? SHRT_MAX : USHRT_MAX;
	if (driver1)
		value = Driver1::scaleDamage(*cp, value);
	else
	{
		if (cp->controlType == CONTROL_TYPE_PLAYER || cp->controlType == CONTROL_TYPE_LEAD_AI)
			value *= FIXEDH(gPlayerDamageFactor);
		else
			value *= 2;

		if (cp->controlType == CONTROL_TYPE_PURSUER_AI)
		{
			if (gCopDifficultyLevel == 1) value = value * 12 >> 4;
			else if (gCopDifficultyLevel == 2) value = value * 7 >> 4;
		}
	}

	if (!fakeDamage)
		cp->totalDamage = MIN(limit, cp->totalDamage + value);

	short *pRegion = &cp->ap.damage[region];
	*pRegion = MIN(4095, *pRegion + value);

	// adjust symmetric regions
	if (region == 1)
		region = 0;
	else if (region == 0)
		region = 1;
	else if (region == 3)
		region = 4;
	else if (region == 4)
		region = 3;
	else
		region = -1;

	if (region != -1)
	{
		pRegion = &cp->ap.damage[region];
		value >>= 1;

		if (*pRegion < value)
		{
			if (!fakeDamage)
				cp->totalDamage = MIN(limit, cp->totalDamage + value - *pRegion);

			*pRegion = value;
		}
	}
}
