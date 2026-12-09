#ifndef SKY_H
#define SKY_H

extern SVECTOR sun_position[4];
extern SVECTOR moon_position[4];

extern int gTunnelNum;

extern void LoadSky(); // 0x000775C8

#ifdef REDRIVER2_ENHANCED
void QuestTintSkyClear(float rgb[3]);
void QuestHorizonAir(float (*out)[4]);
float QuestSunStrength();
bool QuestHasDaySun();
const SVECTOR& QuestSunDirection();
void DrawQuestSkyDome(const VECTOR& cameraOrigin);
#endif
extern void DrawSkyDome(); // 0x0007795C
extern void DrawLensFlare(); // 0x00077A8C

extern void TunnelSkyFade(); // 0x000787B0

#endif
