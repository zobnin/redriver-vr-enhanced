#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

std::vector<std::filesystem::path> ListArchivedReplays(std::size_t limit);
std::string SaveNumberedReplay();
