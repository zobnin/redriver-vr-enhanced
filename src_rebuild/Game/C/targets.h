#ifndef TARGETS_H
#define TARGETS_H

extern int gDraw3DArrowBlue;

#ifdef REDRIVER2_ENHANCED
void DrawGroundTargetShadow(VECTOR* position);
#endif
extern void Draw3DTarget(VECTOR *position, int flags, int arrowSpan, int arrowGap); // 0x0007FB44
extern void DrawStopZone(VECTOR *pPosition); // 0x000800F8

#endif
