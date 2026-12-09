#include "replay_archive.h"
#include <algorithm>
#include <cerrno>
#include "C/loadsave.h"

namespace {
namespace fs = std::filesystem;
const fs::path& saveDirectory() {
    static const auto directory = (fs::path(GetEnhancementSaveDirectory()) / "Replays").lexically_normal();
    return directory;
}
}

std::vector<std::filesystem::path> ListArchivedReplays(std::size_t limit) {
    struct File { fs::path path; fs::file_time_type modified; };
    std::vector<File> files;
    const auto collect = [&](const fs::path& directory) {
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& path = it->path();
            std::error_code entryError;
            if (path.extension() != ".D2RP" || !it->is_regular_file(entryError)) continue;
            const auto modified = it->last_write_time(entryError);
            if (!entryError) files.push_back({path, modified});
        }
    };
    collect(saveDirectory());
    if (saveDirectory() != "Replays") collect("Replays"); // Existing desktop installations.
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) {
        return a.modified != b.modified ? a.modified > b.modified : a.path < b.path;
    });
    std::vector<fs::path> result;
    for (size_t i = 0; i < std::min(files.size(), limit); ++i)
        result.push_back(files[i].path);
    return result;
}

std::string SaveNumberedReplay() {
    std::error_code ec;
    fs::create_directories(saveDirectory(), ec);
    if (ec) return {};
    for (int n = 1; n <= 9999; ++n) {
        const auto name = "Chase" + std::to_string(n) + ".D2RP";
        if (saveDirectory() != "Replays" && fs::exists(fs::path("Replays") / name, ec)) continue;
        const auto path = (saveDirectory() / name).string();
        if (SaveReplayToFile(path.c_str(), true)) return name;
        if (errno != EEXIST) return {};
    }
    return {};
}
