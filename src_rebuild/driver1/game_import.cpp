#include "game_import.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include "../disc/image.h"

Driver1::DrivingGame Driver1::readDrivingGame(const std::vector<unsigned char>& archive, int script,
                                             PoliceRules* police, ChaseRange* range) {
    auto fail = [] { throw std::runtime_error("Invalid Driver driving-game script"); };
    if (script < 0 || size_t(script) + 2 > archive.size() / 4) fail();
    const auto begin = PS1::le32(archive.data() + 4 * script);
    const auto end = PS1::le32(archive.data() + 4 * (script + 1));
    if (begin >= end || end > archive.size() || (end - begin) % 4) fail();
    DrivingGame game;
    game.script = script;
    for (size_t pos = begin; pos < end;) {
        const auto* record = archive.data() + pos;
        auto word = [&](int i) -> int32_t {
            if (size_t(i + 1) > (end - pos) / 4) fail();
            return int32_t(PS1::le32(record + 4 * i));
        };
        int size = 1, op = word(0);
        switch (op) {
        case 2: {
            int var = word(1), value = word(2);
            size = 3;
            if (police) police->set(var, value);
            switch (var) {
            case 0: case 5: case 7: case 17: case 20: case 21: case 22: case 23: case 36: case 64: case 65:
                if (value < 0 || value % 4) fail();
                if (size_t(value) > end - pos - 12) fail();
                if (var == 20)
                    memcpy(game.instruction, record + 12, std::min(value, 63));
                size += value / 4;
                break;
            case 10: game.damage = value; break;
            case 31: game.targetDamage = value; break;
            case 42: game.copSpeed = value; break;
            case 43: game.copPower = value; break;
            case 46: game.minimumCops = value; break;
            case 62: game.laps = value; break;
            }
            break;
        }
        case 19: size = 3; game.x = word(1); game.z = word(2); break;
        case 52: size = 2; game.heading = word(1) & 4095; break;
        case 9: size = 2; game.seconds = word(1) / 16384; break;
        case 20:
            if (word(1) < 0 || size_t(word(1)) > ((end-pos)/4-2)/3) fail();
            size = 2 + 3 * word(1);
            if (word(1) > 0) {
                game.ambushHeading = word(2); game.ambushX = word(3); game.ambushZ = word(4);
            }
            break;
        case 22: {
            int bytes = word(2);
            if (bytes < 0 || bytes % 4 || size_t(bytes) > end - pos - 12) fail();
            size = 3 + bytes / 4;
            auto message = reinterpret_cast<const char*>(record + 12);
            // First timed message gives the objective. The last gives the result.
            if (!game.instruction[0]) memcpy(game.instruction, message, std::min(bytes, 63));
            memset(game.finish, 0, sizeof(game.finish));
            memcpy(game.finish, message, std::min(bytes, 63));
            break;
        }
        case 25:
            if (game.count >= 100) fail();
            game.points[game.count++] = {word(2), word(3), word(1)};
            size = 4; break;
        case 38: game.cops = std::max(game.cops, word(1)); size = 2; break;
        case 53: game.heat = std::min(4096, (word(1) - 1) * 430 + 659); size = 2; break;
        case 86:
            while (word(size) != 0x7fffffff) {
                if (game.count >= 100) fail();
                game.points[game.count++] = {word(size), word(size + 1), 0};
                size += 2;
            }
            ++size; break;
        case 67: size = 2; game.chaseCar = word(1); break;
        case 68: size = 2; game.chaseColour = word(1); break;
        case 12: case 24: case 34: case 64: case 84: case 105: case 106: case 110:
            size = 2; break;
        case 92:
            size = 3;
            if (range && word(1) == 0) range->lost = word(2);
            break;
        case 96: case 97: size = 3; break;
        case 109: size = 4; break;
        case 69:
            size = 5;
            if (range && word(1) == 0) range->finish = word(2);
            break;
        case 71: size = 6; break;
        case 1: case 7: case 8: case 10: case 11: case 26: case 28: case 49: case 50:
        case 55: case 58: case 61: case 101: case 107: break;
        default: fail();
        }
        if (size < 1 || size_t(size) > (end - pos) / 4) fail();
        pos += 4 * size;
    }
    return game;
}
