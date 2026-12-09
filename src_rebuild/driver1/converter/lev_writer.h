#ifndef LEV_WRITER_H
#define LEV_WRITER_H

#include "lev_file.h"

#include <vector>

struct LevBlob
{
	int					type;
	std::vector<char>	data;
};

// Builds a Driver 2 format LEV: header, load-time lumps, permanent tpages, in-memory lumps, spooled data.
class LevWriter
{
public:
	std::vector<LevBlob>	loadtime;
	std::vector<LevBlob>	inmem;
	std::vector<char>		tpages;			// permanent + special pages, every page padded to a sector
	std::vector<char>		spool;			// sector aligned

	void	AddLump(int section, int type, const void* data, int size);

	bool	Write(const char* path) const;

private:
	bool	Build(std::vector<char>& out) const;
};

#endif // LEV_WRITER_H
