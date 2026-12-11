#include "image.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace PS1 {
using std::runtime_error;

unsigned le32(const unsigned char* p) {
    return unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16 | unsigned(p[3]) << 24;
}

void readAt(int fd, void* dest, size_t size, int64_t pos) {
    auto* p = static_cast<unsigned char*>(dest);
    while (size) {
        const auto n = pread(fd, p, size, pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw runtime_error("Incomplete or non-seekable disc image");
        p += n; size -= n; pos += n;
    }
}

static Extent location(const unsigned char* record) { return {le32(record+2), le32(record+10)}; }

Disc::Disc(int image) : fd(image) {
    struct stat st{};
    if (fstat(fd, &st) < 0) throw runtime_error("Cannot determine disc size");
    byteSize = st.st_size;
    std::array<unsigned char, 2048> sector{};
    for (auto layout : {std::pair{2048,0}, {2352,24}, {2352,16}}) {
        sectorSize = layout.first; dataOffset = layout.second;
        readAt(fd, sector.data(), sector.size(), 16 * sectorSize + dataOffset);
        if (memcmp(sector.data(), "\1CD001\1", 7) || sector[156] < 34) continue;
        const unsigned sectors = le32(sector.data()+80);
        if (sectors < 17 || byteSize % sectorSize || sectors > byteSize / sectorSize ||
            sector[128] != 0 || sector[129] != 8)
            throw runtime_error("Incomplete or unsupported ISO volume");
        root = location(sector.data()+156);
        return;
    }
    throw runtime_error("Expected an ISO 9660 data track (ISO or raw BIN)");
}

Bytes Disc::read(Extent e, size_t limit) const {
    if (e.size > limit || int64_t(e.sector) + (int64_t(e.size)+2047)/2048 > byteSize/sectorSize)
        throw runtime_error("Invalid disc extent");
    Bytes result(e.size), raw(64 * sectorSize);
    for (size_t p = 0; p < result.size();) {
        const size_t count = std::min<size_t>(64, (result.size()-p+2047)/2048);
        readAt(fd, raw.data(), count*sectorSize, (int64_t(e.sector)+p/2048)*sectorSize);
        for (size_t i=0; i<count; ++i) {
            const size_t n = std::min<size_t>(2048, result.size()-p);
            memcpy(result.data()+p, raw.data()+i*sectorSize+dataOffset, n);
            p += n;
        }
    }
    return result;
}

std::optional<Extent> Disc::find(Path path) const {
    Extent entry = root;
    bool directory = true;
    for (const auto& component : path) {
        if (!directory) return {};
        const auto table = read(entry, 1024*1024);
        bool found = false;
        for (size_t pos = 0; pos < table.size();) {
            const auto* rec = table.data()+pos;
            const size_t n = *rec;
            if (!n) { pos = (pos/2048+1)*2048; continue; }
            if (n < 34 || n > table.size()-pos || 33u+rec[32] > n)
                throw runtime_error("Invalid ISO directory entry");
            std::string name(reinterpret_cast<const char*>(rec+33), rec[32]);
            if (name.substr(0, name.find(';')) == component) {
                entry = location(rec); directory = (rec[25]&2) != 0;
                if (int64_t(entry.sector) + (int64_t(entry.size)+2047)/2048 > byteSize/sectorSize)
                    throw runtime_error("Disc entry outside image: " + component);
                found = true;
                break;
            }
            pos += n;
        }
        if (!found) return {};
    }
    return directory ? std::nullopt : std::optional<Extent>(entry);
}

Bytes Disc::resource(Path path, size_t exactSize) const {
    auto e = find(path);
    if (!e || e->size != exactSize) throw runtime_error("Missing or unsupported disc resource: " + path.end()[-1]);
    return read(*e, exactSize);
}

std::string bootExecutable(const Disc& disc) {
    const auto system = disc.find({"SYSTEM.CNF"});
    if (!system) throw runtime_error("Missing PlayStation boot record");
    const auto data = disc.read(*system, 8192);
    const std::string boot(data.begin(), data.end());
    auto start = boot.find("cdrom:");
    if (start != std::string::npos) start = boot.find_first_not_of("\\/ ", start+6);
    if (start == std::string::npos) throw runtime_error("Invalid PlayStation boot record");
    return boot.substr(start, boot.find_first_of(";\r\n ", start)-start);
}
}
