#include "credits_import.h"
#include "credits_drive.h"
#include <libretro.h>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// The core opens the disc by path. Android refuses to reopen a document from shared
// storage through /proc/self/fd, so the import serves the core's files through this
// VFS and maps one name to the descriptor that the importer already holds.
struct retro_vfs_file_handle { int fd; int64_t pos; std::string path; };
struct retro_vfs_dir_handle { DIR* dir; dirent* entry; std::string path; };

namespace Driver1 {
namespace {
std::mutex coreMutex;
std::string directory, discPath;
int discFd = -1;
unsigned buttons;

retro_vfs_file_handle* vfsOpen(const char* path, unsigned mode, unsigned) {
    int fd;
    if (discPath == path) {
        if (mode != RETRO_VFS_FILE_ACCESS_READ) return nullptr;
        fd = dup(discFd);
    } else {
        int flags = O_RDONLY;
        if (mode & RETRO_VFS_FILE_ACCESS_WRITE) {
            flags = (mode & RETRO_VFS_FILE_ACCESS_READ ? O_RDWR : O_WRONLY) | O_CREAT;
            if (!(mode & RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING)) flags |= O_TRUNC;
        }
        fd = open(path, flags | O_CLOEXEC, 0600);
    }
    if (fd < 0) return nullptr;
    return new retro_vfs_file_handle{fd, 0, path};
}
int vfsClose(retro_vfs_file_handle* f) {
    const int result = close(f->fd);
    delete f;
    return result;
}
const char* vfsPath(retro_vfs_file_handle* f) { return f->path.c_str(); }
int64_t vfsSize(retro_vfs_file_handle* f) {
    struct stat st;
    return fstat(f->fd, &st) ? -1 : st.st_size;
}
int64_t vfsTell(retro_vfs_file_handle* f) { return f->pos; }
int64_t vfsSeek(retro_vfs_file_handle* f, int64_t offset, int whence) {
    int64_t base = 0;
    if (whence == RETRO_VFS_SEEK_POSITION_CURRENT) base = f->pos;
    else if (whence == RETRO_VFS_SEEK_POSITION_END) base = vfsSize(f);
    else if (whence != RETRO_VFS_SEEK_POSITION_START) return -1;
    if (base < 0 || base + offset < 0) return -1;
    return f->pos = base + offset;
}
int64_t vfsRead(retro_vfs_file_handle* f, void* dest, uint64_t size) {
    ssize_t n;
    do n = pread(f->fd, dest, size, f->pos); while (n < 0 && errno == EINTR);
    if (n > 0) f->pos += n;
    return n;
}
int64_t vfsWrite(retro_vfs_file_handle* f, const void* src, uint64_t size) {
    ssize_t n;
    do n = pwrite(f->fd, src, size, f->pos); while (n < 0 && errno == EINTR);
    if (n > 0) f->pos += n;
    return n;
}
int vfsFlush(retro_vfs_file_handle*) { return 0; }
int vfsRemove(const char* path) { return discPath == path ? -1 : remove(path); }
int vfsRename(const char* from, const char* to) { return discPath == from ? -1 : rename(from, to); }
int64_t vfsTruncate(retro_vfs_file_handle* f, int64_t length) { return ftruncate(f->fd, length); }
int vfsStat64(const char* path, int64_t* size) {
    struct stat st;
    if (discPath == path ? fstat(discFd, &st) : stat(path, &st)) return 0;
    if (size) *size = st.st_size;
    return RETRO_VFS_STAT_IS_VALID | (S_ISDIR(st.st_mode) ? RETRO_VFS_STAT_IS_DIRECTORY : 0) |
           (S_ISCHR(st.st_mode) ? RETRO_VFS_STAT_IS_CHARACTER_SPECIAL : 0);
}
int vfsStat(const char* path, int32_t* size) {
    int64_t full = 0;
    const int flags = vfsStat64(path, &full);
    if (size) *size = int32_t(full);
    return flags;
}
int vfsMkdir(const char* dir) { return mkdir(dir, 0700) == 0 ? 0 : errno == EEXIST ? -2 : -1; }
retro_vfs_dir_handle* vfsOpendir(const char* path, bool) {
    DIR* dir = opendir(path);
    return dir ? new retro_vfs_dir_handle{dir, nullptr, path} : nullptr;
}
bool vfsReaddir(retro_vfs_dir_handle* d) { return (d->entry = readdir(d->dir)) != nullptr; }
const char* vfsEntryName(retro_vfs_dir_handle* d) { return d->entry ? d->entry->d_name : nullptr; }
bool vfsEntryIsDir(retro_vfs_dir_handle* d) {
    if (!d->entry) return false;
    if (d->entry->d_type != DT_UNKNOWN) return d->entry->d_type == DT_DIR;
    return vfsStat((d->path + "/" + d->entry->d_name).c_str(), nullptr) & RETRO_VFS_STAT_IS_DIRECTORY;
}
int vfsClosedir(retro_vfs_dir_handle* d) {
    const int result = closedir(d->dir);
    delete d;
    return result;
}
retro_vfs_interface vfs = {vfsPath, vfsOpen, vfsClose, vfsSize, vfsTell, vfsSeek, vfsRead, vfsWrite,
                           vfsFlush, vfsRemove, vfsRename, vfsTruncate, vfsStat, vfsMkdir, vfsOpendir,
                           vfsReaddir, vfsEntryName, vfsEntryIsDir, vfsClosedir, vfsStat64};

bool environment(unsigned cmd, void* data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *static_cast<const char**>(data) = directory.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_VFS_INTERFACE: {
        auto* info = static_cast<retro_vfs_interface_info*>(data);
        if (info->required_interface_version > 3) return false;
        info->required_interface_version = 3;
        info->iface = &vfs;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return true;
    default: return false;
    }
}

int word(const uint8_t* p) {
    int32_t n;
    std::memcpy(&n, p, sizeof(n));
    return n;
}

// Issue the same launch request as Cheats > Credits at the original GameLaunch entry.
void selectCredits(uint8_t* ram, uint32_t entry) {
    constexpr uint32_t request = 0xf000;
    if (word(ram + entry) != 0x27bdffd0) return;
    const uint32_t launch[] = {
        0x24020007, 0xaf820084, 0xaf8200c4, // Newcastle, frontend game mode 7
        0x24020005, 0xaf820098,             // credits submenu
        0x24020001, 0xaf820090,             // show credits
        0xaf8000ac, 0xaf8000b0,             // clear multiplayer and replay selection
        0x27bdffd0, 0x08000000 | (entry + 8) >> 2, 0x00002021 // original prologue and continuation
    };
    constexpr uint32_t jump[] = {0x08000000 | (request >> 2), 0};
    std::memcpy(ram + request, launch, sizeof(launch));
    std::memcpy(ram + entry, jump, sizeof(jump));
}

CreditFrame readFrame(const uint8_t* ram, const CreditProgram& program) {
    CreditFrame frame{};
    for (unsigned i = 0; i < frame.size(); ++i) {
        auto& out = frame[i];
        const auto* car = ram + program.cars + 396 * i;
        const auto* ai = ram + program.traffic + 80 * (i ? i - 1 : 0);
        if (i && !ai[1]) { out.model = absentCreditCar; continue; }
        for (int a = 0; a < 3; ++a) out.position[a] = word(car + 0xc8 + 4*a);
        for (int a = 0; a < 4; ++a) {
            out.rotation[a] = word(car + 0x30 + 4*a);
            out.compression[a] = word(car + 0x78 + 4*a);
        }
        out.heading = word(car + 0xf8);
        out.steer = word(car + 0xf4);
        out.speed = word(car + 0x108);
        out.wheelSpeed = word(car + 0x104) / 256;
        out.model = car[2];
        out.palette = i ? ai[17] : 0;
        out.damage = word(car + 0x114);
    }
    return frame;
}

struct Core {
    bool loaded = false;
    ~Core() {
        if (loaded) retro_unload_game();
        retro_deinit();
    }
};
}

void importCreditDrive(int fd, const std::filesystem::path& work, int frames, const CreditProgram& program) {
    std::lock_guard<std::mutex> guard(coreMutex);
    // Isolate memory cards and core settings from the user's emulator and game saves.
    const auto scratch = work / ".credits-core";
    std::filesystem::create_directory(scratch);
    directory = std::filesystem::absolute(scratch).string();
    std::ofstream out(work / "CREDITS.DRV", std::ios::binary);
    {
        retro_set_environment(environment);
        retro_set_video_refresh(+[](const void*, unsigned, unsigned, size_t){});
        retro_set_audio_sample(+[](int16_t, int16_t){});
        retro_set_audio_sample_batch(+[](const int16_t*, size_t n){return n;});
        retro_set_input_poll(+[]{});
        retro_set_input_state(+[](unsigned port, unsigned device, unsigned, unsigned id) -> int16_t {
            return !port && device == RETRO_DEVICE_JOYPAD && id < 16 && (buttons & (1u << id));
        });
        retro_init();
        Core core;
        retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
        // A name inside the scratch directory, so the core finds no companion CUE or SBI.
        discFd = fd;
        discPath = directory + "/disc.bin";
        const retro_game_info game{discPath.c_str(), nullptr, 0, nullptr};
        if (!(core.loaded = retro_load_game(&game)) || retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM) != 2097152)
            throw std::runtime_error("Cannot open the Driver 1 disc for credits playback");
        auto* ram = static_cast<uint8_t*>(retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        int next = 0;
        for (int step = 0; next < frames && step < 24000; ++step) {
            const bool started = word(ram + program.gameState) == 127;
            if (!started) selectCredits(ram, program.launch);
            buttons = started ? 0 : step % 90 < 4 ? 8 : step % 90 >= 44 && step % 90 < 48 ? 1 : 0;
            retro_run();
            if (word(ram + program.gameState) != 127 || !word(ram + program.cars + 0xc8)) continue;
            const int tick = word(ram + program.tick);
            if (tick < next) continue;
            if (tick != next) throw std::runtime_error("Missing frame in the Driver 1 credits");
            const auto frame = readFrame(ram, program);
            out.write(reinterpret_cast<const char*>(&frame), sizeof(frame));
            ++next;
        }
        if (next != frames) throw std::runtime_error("Driver 1 credits playback did not finish");
    }
    out.close();
    if (!out) throw std::runtime_error("Cannot save the Driver 1 credits drive");
    std::filesystem::remove_all(scratch);
}
}
