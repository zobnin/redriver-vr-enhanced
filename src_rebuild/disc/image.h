#pragma once
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

namespace PS1 {
using Bytes = std::vector<unsigned char>;
using Path = std::initializer_list<std::string>;
struct Extent { uint32_t sector, size; };
void readAt(int fd, void* dest, size_t size, int64_t pos);
unsigned le32(const unsigned char* p);

class Disc {
public:
    explicit Disc(int fd);
    std::optional<Extent> find(Path path) const;
    Bytes read(Extent entry, size_t limit) const;
    Bytes resource(Path path, size_t exactSize) const;
    int stride() const { return sectorSize; }
    int offset() const { return dataOffset; }
    int64_t size() const { return byteSize; }
private:
    int fd, sectorSize = 0, dataOffset = 0;
    int64_t byteSize;
    Extent root{};
};
// The executable named by SYSTEM.CNF, such as SLUS_008.42.
std::string bootExecutable(const Disc& disc);
}
