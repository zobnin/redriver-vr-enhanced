#ifndef D1_MAP_H
#define D1_MAP_H

#include "lev_file.h"
#include "lev_writer.h"

#include <string>

// Convert native 3000-unit cells into 2048-unit cells, including objects, roads and terrain heights.
struct D1TerrainMaterials;
bool D1Dlc_ConvertMap(const LevFile& d1, LevWriter& out, std::string& log, const D1TerrainMaterials& terrain,
                      const std::vector<int>& crateTypes);

// Structure check of the map lumps and the spooled regions of a Driver 2 format LEV. Returns the number of problems.
int D1Dlc_CheckMap(const LevFile& lev, std::string& log);

#endif // D1_MAP_H
