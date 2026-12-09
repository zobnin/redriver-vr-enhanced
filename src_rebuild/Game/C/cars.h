#ifndef CARS_H
#define CARS_H

#ifdef REDRIVER2_ENHANCED
void StepQuestCarSmoke();
struct QuestEyePoint;
void DrawCarBodyFromSeat(CAR_DATA& car, CAR_MODEL& mesh, bool full, MATRIX& matrix, const QuestEyePoint& origin);
#endif


#define CAR_INDEX(cp)  (int)(cp-car_data)

#define IS_ROADBLOCK_CAR(cp) (cp->controlType == CONTROL_TYPE_CIV_AI && (cp->controlFlags & CONTROL_FLAG_COP_SLEEPING))

// PHYSICS
extern CAR_DATA car_data[MAX_CARS + 2];	// all cars + Tanner cbox + Camera cbox

// active cars
extern CAR_DATA* active_car_list[MAX_CARS];
extern bool CarNightLightsOn(const CAR_DATA* cp);
extern int CarIndicatorType(const CAR_DATA* cp); // -1 off, 0/1 sides, 2 both
extern bool CarBrakeLightsOn(const CAR_DATA* cp);
extern bool CarReverseLightsOn(const CAR_DATA* cp);
extern unsigned char lightsOnDelay[MAX_CARS];

extern CAR_MODEL NewCarModel[MAX_CAR_RESIDENT_MODELS];
extern CAR_MODEL NewLowCarModel[MAX_CAR_RESIDENT_MODELS];

extern MODEL* gCarLowModelPtr[MAX_CAR_RESIDENT_MODELS];
extern MODEL* gCarDamModelPtr[MAX_CAR_RESIDENT_MODELS];
extern MODEL* gCarCleanModelPtr[MAX_CAR_RESIDENT_MODELS];

extern int whichCP;		// car poly counter
extern int baseSpecCP;	// special car poly counter

extern SVECTOR gTempCarVertDump[MAX_CARS][MAX_DENTING_VERTS];
extern DENTUVS gTempHDCarUVDump[MAX_CARS][MAX_DENTING_UVS];
extern DENTUVS gTempLDCarUVDump[MAX_CARS][MAX_DENTING_LOD_UVS];

#ifdef REDRIVER2_ENHANCED
SVECTOR QuestBeaconCentre(const CAR_DATA& car, int side);
SVECTOR QuestCarLampSocket(const CAR_DATA& car, SVECTOR socket, bool front);
#endif
extern MODEL *gHubcapModelPtr;
extern MODEL *gCleanWheelModelPtr;
extern MODEL *gFastWheelModelPtr;
extern MODEL *gDamWheelModelPtr;

extern short FrontWheelRotation[MAX_CARS];
extern short BackWheelRotation[MAX_CARS];

extern char LeftLight;
extern char RightLight;

constexpr int carPaletteStride = TEXTURE_PALETTES_PER_PAGE * 6;
extern u_short civ_clut[10][TEXTURE_PALETTES_PER_PAGE][6];

struct CarWheelMesh {
    MODEL* model;
    SVECTOR vertices[24];
};
unsigned CarWheelColour(int wheel, int face);
bool BuildCarWheelMesh(CarWheelMesh& mesh, const CAR_DATA* car, int wheel, int radius);
int CarWheelRenderY(const CAR_COSMETICS& cosmetics, const CAR_DATA* car, int wheel);
int CarWheelRenderX(const CAR_COSMETICS& cosmetics, int wheel);
extern void DrawCar(CAR_DATA *cp, int view); // 0x000210B8

// [A] loads car model from file
char* LoadCarModelFromFile(char* dest, int modelNumber, int type);

extern MODEL* GetCarModel(char *src, char **dest, int KeepNormals); // 0x00065134
extern void startBuildNewCars(int isSpecial); // 0x00022860
extern void buildNewCarFromModel(int index, int detail, char* polySrc, MODEL* model, bool lowDetailOnly = false); // 0x00022960

extern void MangleWheelModels(); // 0x000230C8

extern char GetCarPalIndex(int tpage); // 0x00023390


#endif
