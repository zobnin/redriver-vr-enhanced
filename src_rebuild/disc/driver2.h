#pragma once
#include <string>

namespace Driver2 {
// Borrows a seekable file descriptor and returns the installed disc number (1 or 2).
// Throws on invalid media or I/O failure. Call before play.
int importDisc(int fd, const std::string& dataRoot);
}
