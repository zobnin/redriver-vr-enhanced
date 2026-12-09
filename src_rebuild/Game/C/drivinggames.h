#ifndef DRIVINGGAMES_H
#define DRIVINGGAMES_H

void InitCourseConeModel();
extern MODEL* gTrailblazerConeModel;

extern int gTrailblazerConeIndex;
extern void InitDrivingGames(); // 0x0004310C
extern void HandleDrivingGames(); // 0x0004326C
extern void DrawDrivingGames(); // 0x000438DC

extern void MoveSmashedCones(); // 0x00043CE0
extern void DrawSmashedCones(); // 0x00044168


#endif
