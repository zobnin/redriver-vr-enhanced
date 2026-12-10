#ifndef DENTING_H
#define DENTING_H


extern void InitialiseDenting(); // 0x0003B1C0
extern void LoadDenting(int level); // 0x0003B1F0

extern void DentCar(CAR_DATA *cp); // 0x0003A310
extern void CreateDentableCar(CAR_DATA *cp); // 0x0003A6E4

extern void InitHubcap(); // 0x0003A874
extern void HandlePlayerHubcaps(int playerId);
extern void StepHubcap();
extern void DrawHubcap(float fraction);

extern void SetupSpecDenting(char *loadbuffer); // 0x0003B240

#ifdef REDRIVER2_ENHANCED
// Impact dents: cosmetic dents around the point of each hit (Options > Impact dents).
extern void ImpactDentFromLever(CAR_DATA* cp, const int* lever, int value);	// car contact, lever from the cog in world space
extern void ImpactDentFromSide(CAR_DATA* cp, int nose, int door, int value);	// wall contact in the car's physics axes
extern void ApplyImpactDents(CAR_DATA* cp, MODEL* clean);
extern void ResetImpactDents(int carId);
extern void SwapImpactDents(int a, int b);
#endif


#endif
