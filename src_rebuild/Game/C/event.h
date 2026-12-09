#ifndef EVENT_H
#define EVENT_H

enum SpecialCamera
{
	SPECIAL_CAMERA_SET = 0,
	SPECIAL_CAMERA_SET2 = 1,
	SPECIAL_CAMERA_RESET = 2,
	SPECIAL_CAMERA_WAIT = 3,
};

typedef struct _EVENT EVENT;

struct _EVENT
{
	EVENT* next;
	VECTOR position;
	short rotation;
	short timer;
	short flags;
	short radius;
	int model;
	int* data;
	int* node;
};

struct EventGlobal
{
	int camera;
	int draw;
	EVENT** track;
	EVENT* cameraEvent;
};

extern EventGlobal events;

extern CELL_OBJECT *EventCop;
extern int event_models_active;

extern int carsOnBoat;

extern void InitEvents(); // 0x0004BBD4
extern void SetUpEvents(int full); // 0x00046258
extern VECTOR* TriggerEvent(int i);

extern void EventCollisions(CAR_DATA *cp, int type); // 0x0004BC50

extern void StepEvents(); // 0x00048A60

#ifdef REDRIVER2_ENHANCED
bool AtVegasYardDoor(int x, int z);
const EVENT* QuestNextElTrain(const EVENT* previous);
const EVENT* NextRigidEvent(int& cursor, unsigned& id);
void MarkCityEventModels(bool* used, int capacity);
void QuestCaptureEventStep();
void QuestPrepareEventFrame(float fraction);
const TEXTURE_DETAILS* GetRigidEventPose(const EVENT& ev, unsigned id, VECTOR_NOPAD& pos, MATRIX& local, int& rotorAngle);
void GetHelicopterRotorCorners(int angle, SVECTOR (&corners)[4]);
bool GetHelicopterArrowAnchors(const VECTOR* eventPosition, VECTOR& upperTip, int& span, int& arrowGap);
int GetActiveMissionLorries(const EVENT*& lorries, unsigned& id);
int QuestBridgePoses(float (*poses)[4]);
#endif

extern void DrawEvents(int camera); // 0x00049C38

extern void EventCameraOffset(SVECTOR* offset);

extern sdPlane* EventSurface(VECTOR *pos, sdPlane *plane); // 0x0004A688

extern void OffsetTarget(VECTOR *target); // 0x0004BD2C

extern void SetSpecialCamera(SpecialCamera type, int change); // 0x0004B29C

extern int DetonatorTimer(); // 0x0004B5FC

extern void MultiCarEvent(MS_TARGET *target); // 0x0004BAB0


#endif
