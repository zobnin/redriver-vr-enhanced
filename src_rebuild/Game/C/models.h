#ifndef MODELS_H
#define MODELS_H

enum CarModelType
{
	CAR_MODEL_CLEAN = 1,
	CAR_MODEL_DAMAGED,
	CAR_MODEL_LOWDETAIL
};

extern MODEL dummyModel;

extern char* modelname_buffer;
extern char *car_models_lump;

extern MODEL* modelpointers[MAX_MODEL_SLOTS];
#ifdef REDRIVER2_ENHANCED
void ResolveDriver1Instance(int modelIndex);
MODEL* SceneryCollisionModel(int type);
#else
inline MODEL* SceneryCollisionModel(int type) { return modelpointers[type]; }
#endif
extern MODEL* pLodModels[MAX_MODEL_SLOTS];
extern int litSprites[MAX_MODEL_SLOTS / 32];

extern unsigned short *Low2HighDetailTable;
extern unsigned short *Low2LowerDetailTable;

extern int num_models_in_pack;

extern int CleanSpooledModelSlots();
extern void ProcessModel(int modelIdx);

extern void ProcessMDSLump(char *lump_file, int lump_size); // 0x00064CFC

extern int ProcessCarModelLump(char *lump_ptr, int lump_size); // 0x00064E6C

extern MODEL* FindModelPtrWithName(char *name); // 0x0005D40C

#ifdef REDRIVER2_ENHANCED
MODEL* DetailedSceneryModel(int model);
#endif
extern int FindModelIdxWithName(const char *name); // 0x0005D4C4

#endif
