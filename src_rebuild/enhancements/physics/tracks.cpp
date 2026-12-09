#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <vector>
#include "driver2.h"
#include "tracks.h"
#include "performance_mode.h"
#include "scenery.h"
#include "world_quad.h"
#include "C/camera.h"
#include "C/draw.h"
#include "C/debris.h"
#include "C/loadsave.h"
#include "C/main.h"
#include "C/system.h"

namespace {
namespace fs = std::filesystem;
const fs::path& trackRoot() {
    static const auto root = fs::path(GetEnhancementSaveDirectory()) / "quest-tracks-v1";
    return root;
}
fs::path tileDirectory;
constexpr int cellWidth = 4096, radius = 20480;
using Cell = std::pair<int, int>;
// Fixed-width, little-endian records shared by both presentations. X/Z are relative to the cell.
struct Mark {
    int16_t xyz[4][3];
    uint16_t surface;
};
static_assert(sizeof(Mark) == 26);
// Keep the actual curved quads, but only append a new one when it covers
// previously unmarked pavement. Each bit samples an 8-unit (3 cm) square.
using Coverage = std::map<std::array<int, 3>, uint64_t>;
struct Tile {
    std::vector<Mark> marks;
    Coverage coverage;
    bool coverageReady{};
    size_t saved{};
};
std::map<Cell, Tile> tiles;
std::set<Cell> dirty;
int city = -1;

int cellOf(int n) { return n >= 0 ? n / cellWidth : -1 - (-(n + 1) / cellWidth); }
bool cover(Coverage& coverage, const Mark& mark) {
    constexpr int texel = 8;
    const int corners[] = {0, 1, 3, 2};
    int minZ = mark.xyz[0][2], maxZ = minZ;
    for (const auto& p : mark.xyz) {
        minZ = std::min<int>(minZ, p[2]);
        maxZ = std::max<int>(maxZ, p[2]);
    }
    bool changed = false;
    const int layer = ((mark.xyz[0][1] + mark.xyz[2][1]) / 32) * 4 + mark.surface;
    constexpr float halfTexel = texel / 2.f;
    for (int row = int(std::ceil((minZ - halfTexel) / texel)); row * texel + texel / 2 < maxZ; ++row) {
        const int z = row * texel + texel / 2;
        float lo = 1e9f, hi = -1e9f;
        for (int i = 0; i < 4; ++i) {
            const auto& a = mark.xyz[corners[i]];
            const auto& b = mark.xyz[corners[(i + 1) % 4]];
            if ((a[2] > z) == (b[2] > z)) continue;
            const float x = a[0] + (z - a[2]) * float(b[0] - a[0]) / (b[2] - a[2]);
            lo = std::min(lo, x);
            hi = std::max(hi, x);
        }
        if (hi < lo) continue;
        int left = int(std::ceil((lo - halfTexel) / texel));
        const int right = int(std::floor((hi - halfTexel) / texel));
        while (left <= right) {
            const int word = left >= 0 ? left / 64 : -1 - (-(left + 1) / 64);
            const int last = std::min(right, word * 64 + 63);
            const uint64_t mask =
                (UINT64_MAX << (left - word * 64)) & (UINT64_MAX >> (63 - (last - word * 64)));
            auto& bits = coverage[{layer, row, word}];
            changed |= (bits & mask) != mask;
            bits |= mask;
            left = last + 1;
        }
    }
    return changed;
}
std::string filename(Cell c) {
    char name[64];
    snprintf(name, sizeof(name), "%d_%d_%d.bin", city, c.first, c.second);
    return (tileDirectory / name).string();
}
Tile& load(Cell c) {
    auto [it, inserted] = tiles.try_emplace(c);
    Tile& tile = it->second;
    if (inserted && !QuestBenchmarkActive()) {
        if (FILE* f = fopen(filename(c).c_str(), "rb")) {
            Mark m;
            while (fread(&m, sizeof(m), 1, f) == 1) {
                tile.marks.push_back(m);
            }
            fclose(f);
            tile.saved = tile.marks.size();
        }
    }
    return tile;
}
bool save(Cell c, Tile& tile) {
    const auto name = filename(c);
    FILE* f = fopen(name.c_str(), "r+b");
    if (!f && errno == ENOENT) {
        std::error_code error;
        fs::create_directories(tileDirectory, error);
        if (error) return false;
        f = fopen(name.c_str(), "w+b");
    }
    if (!f) return false;
    // Rewriting from the last complete record also repairs a partial tail after interruption.
    const size_t count = tile.marks.size() - tile.saved;
    bool ok = fseek(f, long(tile.saved * sizeof(Mark)), SEEK_SET) == 0 &&
              fwrite(tile.marks.data() + tile.saved, sizeof(Mark), count, f) == count;
    if (fclose(f) != 0) ok = false;
    if (ok) tile.saved = tile.marks.size();
    return ok;
}
void draw(const Mark& m, Cell c) {
    QuestEyePoint points[4];
    for (int i = 0; i < 4; ++i) {
        const float x = c.first * cellWidth + m.xyz[i][0] - camera_position.vx;
        const float y = -m.xyz[i][1] - camera_position.vy;
        const float z = c.second * cellWidth + m.xyz[i][2] - camera_position.vz;
        const auto& rot = inv_camera_matrix.m;
        auto axis = [&](int j) { return (rot[j][0] * x + rot[j][1] * y + rot[j][2] * z) / ONE; };
        points[i] = {axis(0), axis(1), axis(2)};
    }
    const auto& p = points[2];
    if (p.z < -350 || fabsf(p.x) > 1.8f * p.z + 650 || fabsf(p.y) > 1.8f * p.z + 650) return;
    auto& q = QuestAddEffectQuad(); // Subtractive blend, tested against the completed world depth buffer.
    q.points[0] = points[0];
    q.points[1] = points[1];
    q.points[2] = points[3];
    q.points[3] = points[2];
    const auto& t = gTyreTexture.coords;
    const unsigned char uv[4][2] = {{t.u0, t.v0}, {t.u1, t.v1}, {t.u3, t.v3}, {t.u2, t.v2}};
    memcpy(q.uv, uv, sizeof(uv));
    q.tag.pad0 = m.surface == 1 ? 26 : 17;
    q.tag.pad1 = q.tag.pad2 = m.surface == 1 ? 26 : 35;
    q.tpage = gTyreTexture.tpageid | 0x40;
    q.clut = gTyreTexture.clutid;
}
} // namespace
bool QuestBeginRideTracks(int level) {
    city = level;
    tiles.clear();
    dirty.clear();
    if (QuestBenchmarkActive()) return true;
    const fs::path folder = trackRoot() / std::to_string(level);
    const fs::path active = folder / "current", retired = folder / "previous";
    std::error_code error;
    // A fresh run only reads its own current directory.
    fs::create_directories(folder, error);
    if (error) return false;
    fs::remove_all(retired, error);
    if (error) return false;
    // Detach the whole ride at once, including cells already evicted from memory.
    // The first skid in the new ride creates its current directory.
    fs::rename(active, retired, error);
    if (error && error != std::errc::no_such_file_or_directory) return false;
    tileDirectory = active;
    fs::remove_all(retired, error);
    // Reclaim old-format files only for the selected city. A cleanup interrupted
    // by shutdown can resume on the next reset without making old tracks visible.
    for (fs::directory_iterator it(trackRoot(), error), end; !error && it != end; it.increment(error)) {
        const std::string name = it->path().filename().string();
        int owner, consumed = 0;
        if (std::sscanf(name.c_str(), "%d_%*d_%*d.bin%n", &owner, &consumed) == 1 &&
            consumed == int(name.size()) && owner == level) {
            std::error_code ignored;
            fs::remove(it->path(), ignored);
        }
    }
    return true;
}
void QuestAddTrack(const VECTOR_NOPAD& a, const VECTOR_NOPAD& b, const VECTOR_NOPAD& d, const VECTOR_NOPAD& e,
                   int surface) {
    if (city < 0 || (a.vx == d.vx && a.vz == d.vz)) return;
    if (abs(d.vx - a.vx) > 1024 || abs(d.vz - a.vz) > 1024) return; // teleport or reset
    Cell c{cellOf(d.vx), cellOf(d.vz)};
    const VECTOR_NOPAD* corners[] = {&a, &b, &d, &e};
    Mark m{};
    for (int i = 0; i < 4; ++i) {
        m.xyz[i][0] = corners[i]->vx - c.first * cellWidth;
        m.xyz[i][1] = corners[i]->vy;
        m.xyz[i][2] = corners[i]->vz - c.second * cellWidth;
    }
    m.surface = surface;
    Tile& tile = load(c);
    if (!tile.coverageReady) {
        for (const Mark& old : tile.marks)
            cover(tile.coverage, old);
        tile.coverageReady = true;
    }
    if (cover(tile.coverage, m)) {
        tile.marks.push_back(m);
        dirty.insert(c);
    }
}
void QuestFlushTracks() {
    if (QuestBenchmarkActive()) { dirty.clear(); return; }
    for (auto it = dirty.begin(); it != dirty.end();) {
        if (save(*it, tiles.at(*it)))
            it = dirty.erase(it);
        else
            ++it;
    }
}
void QuestDrawTracks() {
    if (city < 0) return;
    const int cx = cellOf(camera_position.vx), cz = cellOf(camera_position.vz);
    constexpr int reach = radius / cellWidth;
    for (auto it = tiles.begin(); it != tiles.end();) {
        auto [x, z] = it->first;
        if ((abs(x - cx) > reach + 1 || abs(z - cz) > reach + 1) && !dirty.count(it->first))
            it = tiles.erase(it);
        else
            ++it;
    }
    // Files for empty cells are probed once on entry and cached for both eyes.
    for (int dz = -reach; dz <= reach; ++dz)
        for (int dx = -reach; dx <= reach; ++dx) {
            Cell c{cx + dx, cz + dz};
            // Reject whole blocks behind this eye before looking up any of their quads.
            const int x = c.first * cellWidth + cellWidth / 2 - camera_position.vx;
            const int z = c.second * cellWidth + cellWidth / 2 - camera_position.vz;
            const auto& front = inv_camera_matrix.m[2];
            if ((front[0] * x + front[2] * z) / ONE < -cellWidth && std::abs(front[1]) < ONE / 2) continue;
            for (const Mark& mark : load(c).marks)
                draw(mark, c);
        }
}
