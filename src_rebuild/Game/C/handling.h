#ifndef HANDLING_H
#define HANDLING_H

extern int ghost_mode;
extern int playerghost;
extern int playerhitcopsanyway;

inline void GetContactVelocity(const int* linear, const int* angular, const int* lever, int* velocity)
{
	velocity[0] = linear[0] + FIXEDH(angular[1] * lever[2] - angular[2] * lever[1]);
	velocity[1] = linear[1] + FIXEDH(angular[2] * lever[0] - angular[0] * lever[2]);
	velocity[2] = linear[2] + FIXEDH(angular[0] * lever[1] - angular[1] * lever[0]);
}

void SetCarSpawnOrientation(CAR_DATA& car, int heading, int axleOffset);
extern void InitCarPhysics(CAR_DATA *cp, LONGVECTOR4* startpos, int direction); // 0x0005381C
extern void TempBuildHandlingMatrix(CAR_DATA *cp, int init); // 0x000539E8

extern void FixCarCos(CAR_COSMETICS *carCos, int externalModelNumber); // 0x00056C24

extern void GlobalTimeStep(); // 0x00053C00

extern void SetShadowPoints(CAR_DATA *c0, VECTOR* outpoints); // 0x000551EC

extern void LongQuaternion2Matrix(LONGQUATERNION* qua, MATRIX *m); // 0x000553CC
void UpdateCarDrawMatrix(CAR_DATA* car);
extern void RebuildCarMatrix(RigidBodyState *st, CAR_DATA *cp); // 0x00056AE4

extern void StepCarPhysics(CAR_DATA *cp); // 0x00056A0C

extern void InitialiseCarHandling(); // 0x00056A6C

extern void CheckCarToCarCollisions(); // 0x000556E0

extern unsigned StoppedCarPad(const CAR_DATA* car);
void ApplyCarSteering(CAR_DATA* cp, unsigned pad, int steer, bool analogue);
extern void ProcessCarPad(CAR_DATA *cp, u_int pad, char PadSteer, char use_analogue); // 0x00055A9C

extern void InitSkidding(); // 0x00056CB8
extern void TerminateSkidding(int player_id); // 0x000562AC

extern void CheckCarEffects(CAR_DATA *cp, int player_id); // 0x00056350

extern int GetPlayerId(CAR_DATA *cp); // 0x00056CEC


#endif
