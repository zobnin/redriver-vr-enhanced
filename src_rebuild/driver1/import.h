#pragma once
#include <string>

namespace Driver1 {
// Borrows a seekable PS1 BIN/ISO descriptor. dataRoot contains DRIVER2 and install.
// donor may name a loose CHICAGO.LEV or a Driver 2 disc. Empty selects the installed donor.
// Returns an empty string on success. Call on a worker thread before entering a ride.
std::string importDisc(int fd, const std::string& dataRoot, const std::string& donor = {});
}
