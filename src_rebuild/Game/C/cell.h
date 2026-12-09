#ifndef CELL_H
#define CELL_H

extern unsigned char cell_object_computed_values[2048];

#ifdef REDRIVER2_ENHANCED
extern int openGarageDoorModel;
extern XZPAIR openGarageDoorPosition;

inline bool IsOpenGarageDoor(const PACKED_CELL_OBJECT& object, const XZPAIR& near)
{
    const int model = (object.value >> 6) | ((object.pos.vy & 1) << 10);
    return model == openGarageDoorModel &&
           near.x + (short)(object.pos.vx - near.x) == openGarageDoorPosition.x &&
           near.z + (short)(object.pos.vz - near.z) == openGarageDoorPosition.z;
}
#endif

inline bool MarkCellObjectUsed(unsigned int index)
{
	unsigned char& bits = cell_object_computed_values[index / 8];
	const unsigned char mask = 1 << (index & 7);
	if (bits & mask)
		return false;
	bits |= mask;
	return true;
}

extern void ClearCopUsage(); // 0x00023DC0

extern PACKED_CELL_OBJECT * GetFirstPackedCop(int cellx, int cellz, CELL_ITERATOR *pci, int use_computed, int level = -1); // 0x00023BAC
extern PACKED_CELL_OBJECT* GetNextPackedCop(CELL_ITERATOR* pci); // 0x0003F5F0
extern CELL_OBJECT* UnpackCellObject(PACKED_CELL_OBJECT* ppco, XZPAIR* near); // 0x000418E8

inline void QuickUnpackCellObject(const PACKED_CELL_OBJECT* ppco, const XZPAIR* near, CELL_OBJECT* pco)
{
	pco->pos.vx = near->x + (short)(ppco->pos.vx - near->x);
	pco->pos.vz = near->z + (short)(ppco->pos.vz - near->z);

	pco->pos.vy = (short)ppco->pos.vy >> 1;

	pco->yang = ppco->value & 63;
	pco->type = (ppco->value >> 6) | ((ppco->pos.vy & 1) << 10);
}

#endif
