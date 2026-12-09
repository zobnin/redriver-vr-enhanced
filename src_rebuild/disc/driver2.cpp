#include "driver2.h"
#include "image.h"
#include "media.h"
#include "default_config.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <system_error>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/syscall.h>
#include <linux/fs.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace {
void ioError(const fs::path& file) { throw std::system_error(errno, std::generic_category(), file.string()); }
struct File {
    int fd;
    File(const fs::path& path, int flags) : fd(open(path.c_str(), flags | O_CLOEXEC, 0600)) {
        if (fd < 0) ioError(path);
    }
    ~File() { close(fd); }
};

struct Stage {
    fs::path path;
    explicit Stage(fs::path file) : path(std::move(file)) {}
    ~Stage() { std::error_code ec; fs::remove(path, ec); }
};

void writeAll(int fd, const void* data, size_t size) {
    auto* p = static_cast<const unsigned char*>(data);
    while (size) {
        auto n = write(fd, p, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) ioError("Writing import");
        size -= n; p += n;
    }
}

void installDefaultConfig(const fs::path& root) {
    const auto config = root / "config.ini";
    if (fs::exists(config)) return;
    Stage tmp(root / "install/.driver2-config.tmp");
    File out(tmp.path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW);
    writeAll(out.fd, driver2DefaultConfig, sizeof(driver2DefaultConfig)-1);
    if (fsync(out.fd)) ioError(tmp.path);
    // Publish without overwriting a configuration created during the import.
    if (syscall(SYS_renameat2, AT_FDCWD, tmp.path.c_str(), AT_FDCWD, config.c_str(), RENAME_NOREPLACE) && errno != EEXIST)
        ioError(config);
}

int identify(const PS1::Disc& disc) {
    const auto system = disc.find({"SYSTEM.CNF"});
    if (!system) throw std::runtime_error("Missing PlayStation boot record");
    const auto data = disc.read(*system, 8192);
    std::string boot(data.begin(),data.end());
    auto start = boot.find("cdrom:");
    if (start != std::string::npos) start = boot.find_first_not_of("\\/ ", start+6);
    if (start == std::string::npos) throw std::runtime_error("Invalid PlayStation boot record");
    const auto name = boot.substr(start, boot.find_first_of(";\r\n ",start)-start);
    const auto exe = disc.find({name});
    if (!exe || exe->size < 2048) throw std::runtime_error("Missing PlayStation executable");
    auto header = disc.read({exe->sector, 2048}, 2048);
    if (memcmp(header.data(), "PS-X EXE", 8)) throw std::runtime_error("Invalid PlayStation executable");
    auto require = [&](PS1::Path path) {
        const auto entry = disc.find(path);
        if (!entry || !entry->size) throw std::runtime_error("Missing Driver 2 resource: " + path.end()[-1]);
    };
    require({"DRIVER2","DATA","FEFONT.BNK"});
    require({"DRIVER2","GFX","FONT2.FNT"});
    require({"DRIVER2","FRONTEND.BIN"});
    require({"DRIVER2","MISSIONS","MISSIONS.BLK"});
    const auto opening = disc.find({"DRIVER2","FMV","0","RENDER1.STR"});
    const auto second = disc.find({"DRIVER2","FMV","1","RENDER16.STR"});
    const bool discOne = opening && opening->size;
    const bool discTwo = second && second->size;
    if (discOne == discTwo) throw std::runtime_error("Cannot identify Driver 2 disc 1 or 2");
    return discOne ? 1 : 2;
}

unsigned char bcd(int n) { return (n/10)*16 + n%10; }

void copyTrack(int source, const PS1::Disc& disc, int dest) {
    constexpr int block = 256;
    constexpr int raw = 2352;
    const int total = int(disc.size()/disc.stride());
    PS1::Bytes input(block * disc.stride()), output(block * raw);
    for (int sector=0; sector<total;) {
        const int count = std::min(block, total-sector);
        PS1::readAt(source, input.data(), count*disc.stride(), int64_t(sector)*disc.stride());
        if (disc.stride() == raw && disc.offset() == 24) {
            writeAll(dest, input.data(), count*raw);
        } else {
            for (int i=0; i<count; ++i) {
                auto* p = output.data()+i*raw;
                std::fill_n(p, raw, 0);
                std::fill(p+1, p+11, 255);
                const int time = sector+i+150;
                p[12] = bcd(time/(60*75)); p[13] = bcd(time/75%60); p[14] = bcd(time%75);
                p[15] = 2; p[18] = p[22] = 8;
                memcpy(p+24, input.data()+i*disc.stride()+disc.offset(), 2048);
                if (sector+i == 0) memcpy(p+driver2DataOnlyMarkerOffset, driver2DataOnlyMarker, sizeof(driver2DataOnlyMarker));
            }
            writeAll(dest, output.data(), count*raw);
        }
        sector += count;
    }
}
}

int Driver2::importDisc(int fd, const std::string& dataRoot) {
    PS1::Disc source(fd);
    if (source.size()/source.stride() > 450000) throw std::runtime_error("Image exceeds PlayStation track size");
    const int number = identify(source);
    const fs::path root(dataRoot), dir = root / "install";
    fs::create_directories(dir);
    File lock(dir/".driver2-import.lock", O_RDWR | O_CREAT);
    if (flock(lock.fd, LOCK_EX) < 0) ioError(dir);
    // A single unpublished staging file also bounds disk use after interruption.
    Stage stage(dir/".driver2-import.tmp");
    File out(stage.path, O_RDWR | O_CREAT | O_TRUNC | O_NOFOLLOW);
    copyTrack(fd, source, out.fd);
    if (identify(PS1::Disc(out.fd)) != number) throw std::runtime_error("Disc changed while importing");
    if (fsync(out.fd)) ioError(stage.path);
    installDefaultConfig(root);
    fs::rename(stage.path, dir/(number == 1 ? "Driver2CD1.bin" : "Driver2CD2.bin"));
    return number;
}
