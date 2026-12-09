#ifndef D1_CONVERT_H
#define D1_CONVERT_H

#include "lev_file.h"
#include "lev_writer.h"

#include <string>

// Convert the Driver 1 level and add the pedestrian, wheel and effect assets from the Driver 2 donor.
bool D1Dlc_ConvertLev(const LevFile& d1, const LevFile& donor, int city, LevWriter& out, std::string& log);

// Combine the garage skin with the matching driveable Los Angeles car from the same disc.
bool D1Dlc_AddGarageCar(const LevFile& garage, const LevFile& losAngeles, LevWriter& out);

// Structure check of a Driver 2 format LEV (retail or converted). Returns false when problems were found.
// Every problem and a short summary are appended to log.
bool D1Dlc_CheckLev(const LevFile& lev, std::string& log);

#endif // D1_CONVERT_H
