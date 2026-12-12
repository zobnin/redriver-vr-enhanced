#include "credits_import.h"
#include "credits_drive.h"
#include <libretro.h>
#include <cstring>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>

namespace Driver1 {
namespace {
std::mutex coreMutex;
std::string directory;
unsigned buttons;
bool environment(unsigned cmd, void* data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *static_cast<const char**>(data) = directory.c_str();
        return true;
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
        const std::string path = "/proc/self/fd/" + std::to_string(fd);
        const retro_game_info game{path.c_str(), nullptr, 0, nullptr};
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
