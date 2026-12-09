// Headless reference capture for the US PS1 game. Link with a software libretro
// PlayStation core. Usage and state requirements are in docs/driver1-formats.md.
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string_view>
#include <vector>

extern "C" {
struct retro_game_info { const char* path; const void* data; size_t size; const char* meta; };
void retro_set_environment(bool (*)(unsigned, void*));
void retro_set_video_refresh(void (*)(const void*, unsigned, unsigned, size_t));
void retro_set_audio_sample(void (*)(int16_t, int16_t));
void retro_set_audio_sample_batch(size_t (*)(const int16_t*, size_t));
void retro_set_input_poll(void (*)());
void retro_set_input_state(int16_t (*)(unsigned, unsigned, unsigned, unsigned));
void retro_set_controller_port_device(unsigned, unsigned);
void retro_init();
bool retro_load_game(const retro_game_info*);
size_t retro_serialize_size();
bool retro_unserialize(const void*, size_t);
void* retro_get_memory_data(unsigned);
size_t retro_get_memory_size(unsigned);
void retro_run();
void retro_unload_game();
void retro_deinit();
}

namespace {
const char* systemDirectory;
bool cross;
constexpr size_t player = 0x9ad64, lead = player + 23 * 396;

bool environment(unsigned command, void* data) {
    switch (command) {
    case 9: *static_cast<const char**>(data) = systemDirectory; return true;
    case 10: return true; // Accept the core's software pixel format.
    case 17: *static_cast<bool*>(data) = false; return true; // Options did not change.
    default: return false;
    }
}

int32_t word(const uint8_t* p) {
    uint32_t result = uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
                      (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    return static_cast<int32_t>(result);
}

void putWord(uint8_t* p, int32_t value) {
    for (int i = 0; i < 4; ++i) p[i] = uint32_t(value) >> (8 * i);
}

// Keep the observer close enough to stream the level without touching the
// recorded driver. Enable explicitly for runs longer than the lost-target timer.
void follow(uint8_t* ram) {
    constexpr std::array<int, 3> offset{5000, 7000, 0};
    for (size_t i = 0; i < offset.size(); ++i) {
        const int pos = (word(ram + lead + 0x24 + 4*i) >> 4) + offset[i];
        putWord(ram + player + 0x24 + 4*i, pos * 16);
        putWord(ram + player + 0x18 + 4*i, pos);
        putWord(ram + player + 0xc8 + 4*i, pos);
        putWord(ram + player + 0x40 + 4*i, 0);
    }
}

bool capture(const char* statePath, int ticks, bool select, bool followTarget) {
    std::ifstream stateFile(statePath, std::ios::binary | std::ios::ate);
    const auto stateSize = retro_serialize_size();
    if (!stateFile || stateFile.tellg() != std::streampos(stateSize)) {
        std::fprintf(stderr, "Expected a raw save state from the same libretro core.\n");
        return false;
    }
    std::vector<char> state(stateSize);
    stateFile.seekg(0);
    if (!stateFile.read(state.data(), state.size()) || !retro_unserialize(state.data(), state.size())) return false;
    auto* ram = static_cast<uint8_t*>(retro_get_memory_data(2));
    if (!ram || retro_get_memory_size(2) != 2097152) return false;
    if (select) {
        cross = true;
        for (int i = 0; i < 5; ++i) retro_run();
        cross = false;
    }

    int previous = -1, count = 0, idle = 0;
    std::puts("tick,x,y,z,heading,speed,steer,buttons,thrust,gear");
    while (count < ticks && idle++ < (count ? 300 : 3600)) {
        retro_run();
        // US executable's lead ProcessCarPad call and its simulation frame counter.
        if (word(ram + 0x232c0) != 0x0c007fc9 || ram[0x96558] != 3 || ram[lead] != 23) continue;
        const int tick = word(ram + 0x96d98);
        if (tick <= 0 || tick == previous) continue;
        if (previous >= 0 && tick != previous + 1) {
            std::fprintf(stderr, "Non-consecutive simulation ticks %d and %d.\n", previous, tick);
            return false;
        }
        if (!count) {
            const uint32_t header = uint32_t(word(ram + 0x97328)) & 0x1fffff;
            if (header < 4600 || header > 2097152 - 620) return false;
            uint32_t hash = 2166136261u;
            for (int i = 0; i < 3000; ++i) hash = (hash ^ ram[header - 4600 + i]) * 16777619u;
            std::fprintf(stderr, "REPLAY.BLK pad stream FNV-1a %08x, first PS1 tick %d\n", hash, tick);
        }
        const auto* c = ram + lead;
        std::printf("%d,%d,%d,%d,%d,%d,%d,%d,%d,%u\n", tick, word(c + 0x24) >> 4,
                    word(c + 0x28) >> 4, word(c + 0x2c) >> 4, word(c + 0xf8),
                    word(c + 0x108), word(c + 0xf4), word(c + 0x188), word(c + 0xf0), unsigned(c[0x184]));
        if (followTarget && tick > 12) follow(ram);
        previous = tick;
        ++count;
        idle = 0;
    }
    if (count < ticks) std::fprintf(stderr, "Captured %d of %d requested ticks.\n", count, ticks);
    return count == ticks;
}
}

int main(int argc, char** argv) {
    if (argc < 5 || argc > 7) {
        std::fprintf(stderr, "%s DISC.cue BIOS_DIRECTORY RAW_STATE TICKS [--select] [--follow]\n", argv[0]);
        return 2;
    }
    int ticks = 0;
    const char* end = argv[4] + std::strlen(argv[4]);
    const auto parsed = std::from_chars(argv[4], end, ticks);
    if (parsed.ec != std::errc{} || parsed.ptr != end || ticks < 1) return 2;
    bool select = false, followTarget = false;
    for (int i = 5; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--select") select = true;
        else if (std::string_view(argv[i]) == "--follow") followTarget = true;
        else return 2;
    }
    systemDirectory = argv[2];
    retro_set_environment(environment);
    retro_set_video_refresh(+[](const void*, unsigned, unsigned, size_t) {});
    retro_set_audio_sample(+[](int16_t, int16_t) {});
    retro_set_audio_sample_batch(+[](const int16_t*, size_t n) { return n; });
    retro_set_input_poll(+[] {});
    retro_set_input_state(+[](unsigned port, unsigned device, unsigned index, unsigned id) -> int16_t {
        return cross && !port && device == 1 && !index && id == 0;
    });
    retro_init();
    retro_set_controller_port_device(0, 1);
    const retro_game_info game{argv[1], nullptr, 0, nullptr};
    const bool loaded = retro_load_game(&game);
    const bool ok = loaded && capture(argv[3], ticks, select, followTarget);
    if (loaded) retro_unload_game();
    retro_deinit();
    return ok ? 0 : 1;
}
