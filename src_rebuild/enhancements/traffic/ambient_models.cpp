#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include "driver2.h"
#include "ambient_models.h"
#include "packed_texture_page.h"
#include "C/draw.h"
#include "C/mission.h"
#include "C/system.h"

extern char g_cdImageBinaryFileName[];
namespace {
constexpr int sector = 2048, pageBytes = 17 * sector;
using Bytes = std::vector<unsigned char>;
struct Slice {
    const unsigned char *p{};
    size_t size{};
    Slice part(size_t at, size_t n) const {
        return p && at <= size && n <= size - at ? Slice{p + at, n} : Slice{};
    }
    int word(size_t at) const {
        int v = -1;
        if (part(at, 4).p)
            memcpy(&v, p + at, 4);
        return v;
    }
    unsigned half(size_t at) const {
        return part(at, 2).p ? unsigned(p[at]) + 256u * p[at + 1] : 0xffff;
    }
    Slice lump(int wanted) const {
        for (size_t pos = 8; part(pos, 8).p;) {
            int type = word(pos);
            auto data = part(pos + 8, word(pos + 4));
            if (!data.p || type == 255)
                break;
            if (type == wanted)
                return data;
            pos += 8 + ((data.size + 3) & ~size_t(3));
        }
        return {};
    }
};

Bytes originalLevel(int city) {
    char path[160];
    snprintf(path, sizeof(path), "%s%s", gDataFolder, LevelFiles[city]);
    FS_FixPathSlashes(path);
    Bytes level;
    constexpr long maxSize = 32 * 1024 * 1024;
    if (FILE *f = fopen(path, "rb")) {
        fseek(f, 0, SEEK_END);
        const long n = ftell(f);
        rewind(f);
        if (n > 0 && n <= maxSize) {
            level.resize(n);
            if (fread(level.data(), 1, n, f) != size_t(n))
                level.clear();
        }
        fclose(f);
        if (!level.empty())
            return level;
    }
    CdlFILE file{};
    snprintf(path, sizeof(path), "\\%s%s;1", gDataFolder, LevelFiles[city]);
    if (!g_cdImageBinaryFileName[0] || !CdSearchFile(&file, path) || !file.size || file.size > maxSize)
        return {};
    if (FILE *f = fopen(g_cdImageBinaryFileName, "rb")) {
        level.resize(file.size);
        fseek(f, long(CdPosToInt(&file.pos)) * 2352, SEEK_SET);
        unsigned char block[2352];
        for (size_t pos = 0; pos < level.size(); pos += sector) {
            if (fread(block, 1, sizeof(block), f) != sizeof(block)) {
                level.clear();
                break;
            }
            memcpy(level.data() + pos, block + 24, std::min<size_t>(sector, level.size() - pos));
        }
        fclose(f);
    }
    return level;
}

struct Material { int page = -1, palette{}, x{}, y{}, width{}, height{}; };
struct Asset {
    Material side;
    std::vector<CityVertex> triangles;
    std::map<int, Bytes> pages;
};
// Permanent texture pages are stored back-to-front using signed PSX run lengths.
Bytes unpackPage(Slice block) {
    int palettes = block.word(0);
    if (palettes < 1 || palettes > 32)
        return {};
    const size_t src = 4 + 32 * palettes;
    if (src > block.size) return {};
    Bytes page(pageBytes);
    memcpy(page.data(), block.p, src);
    if (!DecodePackedTexturePage(page.data() + sector, block.p + src, block.size - src)) return {};
    return page;
}

Asset loadAsset(int city, const char *marker, const char *modelName = nullptr) {
    const Bytes file = originalLevel(city);
    Slice level{file.data(), file.size()};
    if (level.word(0) != 37)
        return {};
    const auto group = [&](int offset) { return level.part(level.word(offset), level.word(offset + 4)); };
    auto metadata = group(8), permanent = group(16), scene = group(24), spool = group(32);
    auto names = metadata.lump(5), textures = metadata.lump(34);
    if (!textures.p)
        textures = scene.lump(34);
    int numPages = textures.word(0);
    if (numPages <= 0 || numPages > 128 || !names.p)
        return {};
    size_t pos = 8 + 8 * (numPages + 1);
    Asset asset;
    int modelId = -1;
    if (modelName) {
        const auto modelNames = metadata.lump(12);
        for (size_t at = 0, id = 0; at < modelNames.size; ++id) {
            const char *name = reinterpret_cast<const char *>(modelNames.p + at);
            size_t length = strnlen(name, modelNames.size - at);
            if (length == modelNames.size - at) break;
            if (!strcmp(name, modelName)) { modelId = int(id); break; }
            at += length + 1;
        }
        if (modelId < 0) return {};
    }
    int matchPage = -1, matchPalette = -1;
    for (int page = 0; page < numPages; ++page) {
        int count = textures.word(pos);
        pos += 4;
        if (count < 0 || !textures.part(pos, size_t(8) * count).p)
            return {};
        for (int j = 0; j < count; ++j, pos += 8) {
            auto label = names.part(textures.half(pos + 2), strlen(marker) + 1);
            if (label.p && !memcmp(label.p, marker, label.size)) {
                matchPage = page;
                matchPalette = j;
                if (modelName && asset.side.page < 0)
                    asset.side = {page, j, textures.p[pos+4], textures.p[pos+5],
                                  textures.p[pos+6] ? textures.p[pos+6] : 256,
                                  textures.p[pos+7] ? textures.p[pos+7] : 256};
            }
        }
    }
    if (matchPage < 0)
        return {};
    std::array<Slice, 128> compressed{}, raw{};
    size_t address = 0;
    // Special vehicle paint follows the 16-entry permanent-page directory.
    for (int table = 0; table <= int(modelName != nullptr); ++table) {
        const size_t directory = pos + table * (4 + 16 * 8);
        const int count = textures.word(directory);
        if (count < 0 || count > 16) return {};
        for (int i = 0; i < count; ++i) {
            int id = textures.word(directory + 4 + i * 8), bytes = textures.word(directory + 8 + i * 8);
            if (unsigned(id) >= 128 || bytes <= 0 || !permanent.part(address, bytes).p) return {};
            compressed[id] = permanent.part(address, bytes);
            address += (size_t(bytes) + 2047) & ~size_t(2047);
        }
    }
    auto findModel = [&](Slice list, int count, Slice ids) {
        size_t off = 0;
        for (int i = 0; i < count && asset.triangles.empty(); ++i) {
            int size = list.word(off);
            auto model = list.part(off + 4, size);
            if (!model.p)
                break;
            off += 4 + model.size;
            if (modelId >= 0 && int(ids.p ? ids.half(2 + 2 * i) : i) != modelId) continue;
            if (size < 36 || model.half(4) != 65535)
                continue;
            auto vertices = model.part(model.word(16), 8u * model.half(12));
            if (!vertices.p)
                continue;
            std::vector<CityVertex> tris;
            bool matches = modelId >= 0;
            size_t p = model.word(20);
            for (unsigned j = 0; j < model.half(14); ++j) {
                if (p >= model.size) {
                    matches = false;
                    break;
                }
                int kind = model.p[p] & 31, stride = PolySizes[kind];
                auto face = model.part(p, stride);
                p += stride;
                if (!face.p || !stride) {
                    matches = false;
                    break;
                }
                if ((kind | 1) != 11 && (kind | 1) != 21 && (kind | 1) != 23)
                    continue;
                const int page = face.p[1], palette = face.p[2], uv = (kind | 1) == 23 ? 12 : 8;
                if (page >= numPages || palette >= 32)
                    continue;
                matches |= page == matchPage && palette == matchPalette;
                const int indices[] = {0, 1, (kind & 1) ? 3 : 2, 1, 2, 3};
                for (int k = 0; k < ((kind & 1) ? 6 : 3); ++k) {
                    int corner = indices[k];
                    auto v = vertices.part(8u * face.p[4 + corner], 6);
                    auto t = face.part(uv + 2 * corner, 2);
                    if (!v.p || !t.p)
                        return;
                    tris.push_back({short(v.half(0)), short(v.half(2)), short(v.half(4)), t.p[0], t.p[1],
                                    uint8_t(page), uint8_t(palette), cityAmbient});
                }
            }
            if (matches)
                asset.triangles = std::move(tris);
        }
    };
    auto models = scene.lump(1);
    if (models.size >= 4)
        findModel(models.part(4, models.size - 4), models.word(0), {});
    auto directory = scene.lump(26);
    size_t areaCount = 8u + unsigned(directory.word(4));
    const int areas = directory.word(areaCount);
    if (areas < 0 || areas > 256)
        return {};
    for (int i = 0; i < areas; ++i) {
        auto area = directory.part(areaCount + 4 + 16 * i, 16);
        auto pages = directory.part(areaCount + 4 + 16 * (areas + i), 16);
        if (!area.p || !pages.p || area.p[10] > 16)
            continue;
        for (int j = 0; j < area.p[10]; ++j) {
            int id = pages.p[j];
            if (id < numPages) {
                auto data = spool.part(sector * (area.half(0) + 17 * j), pageBytes);
                if (data.word(0) > 0 && data.word(0) <= 32)
                    raw[id] = data;
            }
        }
        if (!asset.triangles.empty() || !area.p[8])
            continue;
        auto bank = spool.part(sector * area.half(2), sector * area.p[8]);
        if (bank.size >= sector)
            findModel(bank.part(0, bank.size - sector), bank.half(bank.size - sector), bank.part(bank.size - sector, sector));
    }
    for (const auto &v : asset.triangles) {
        if (asset.pages.count(v.page))
            continue;
        auto &page = asset.pages[v.page];
        if (compressed[v.page].p)
            page = unpackPage(compressed[v.page]);
        else if (raw[v.page].p)
            page.assign(raw[v.page].p, raw[v.page].p + pageBytes);
        if (page.empty())
            return {};
    }
    return asset;
}
// Repaint the side panel on its own texture page. Quantise the original
// shading separately for navy paint and an ivory band below the windows.
Asset patrolLivery(const Asset &body) {
    Asset patrol = body;
    const auto &m = body.side;
    auto page = patrol.pages.find(m.page);
    if (page == patrol.pages.end() || m.x + m.width > 256 || m.y + m.height > 256) return {};
    auto &pixels = page->second;
    uint16_t palette[16];
    memcpy(palette, pixels.data() + 4 + m.palette * 32, sizeof(palette));
    unsigned tones[16];
    for (int i = 0; i < 16; ++i) {
        int c = palette[i];
        tones[i] = std::min(7, ((c & 31) * 3 + ((c >> 5) & 31) * 6 + ((c >> 10) & 31)) / 32);
    }
    for (int y = 0; y < m.height; ++y) {
        for (int x = 0; x < m.width; ++x) {
            auto &byte = pixels[sector + (m.y+y)*128 + (m.x+x)/2];
            const int shift = ((m.x+x)&1)*4;
            const bool band = y >= m.height*5/8 && y < m.height*3/4;
            const int ink = tones[(byte >> shift)&15] + (band ? 8 : 0);
            byte = uint8_t((byte & ~(15 << shift)) | (ink << shift));
        }
    }
    for (int i = 0; i < 8; ++i) {
        palette[i] = uint16_t(0x8000 | (i*2) | ((i*2+1)<<5) | ((i*3+2)<<10));
        const int white = 14 + i*2;
        palette[8+i] = uint16_t(0x8000 | white | (white<<5) | ((white+1)<<10));
    }
    memcpy(pixels.data() + 4 + m.palette * 32, palette, sizeof(palette));
    return patrol;
}

short scaled(int v, float scale) { return short(std::clamp(std::lround(v * scale), -32767l, 32767l)); }

void appendRotor(const Material &side, int page, float scale, std::vector<CityVertex> &vertices, CityMesh &rotor) {
    rotor.first = vertices.size();
    auto vertex = [&](int x, int y, int z) {
        vertices.push_back({scaled(x, scale), scaled(y, scale), scaled(z, scale), uint8_t(side.x+side.width/2),
                            uint8_t(side.y+side.height*7/8), uint8_t(page), uint8_t(side.palette), cityAmbient});
    };
    // Two tapered blades, visible from above and below. Origin is the mast socket in DrawRotor.
    for (int sign : {-1,1}) {
        const int x[4] = {0, 1010, 1000, 0}, z[4] = {-29, 5, 68, 43};
        for (int i : {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0})
            vertex(sign*x[i], 0, sign*z[i]);
    }
    // The spindle bridges the gap between the airframe and the turning blades.
    for (int i = 0; i < 4; ++i) {
        const int x[] = {-12,-12,12,12}, z[] = {-12,12,12,-12};
        int j = (i+1)%4;
        vertex(x[i],0,z[i]); vertex(x[j],115,z[j]); vertex(x[j],0,z[j]);
        vertex(x[i],0,z[i]); vertex(x[i],115,z[i]); vertex(x[j],115,z[j]);
    }
    rotor.count = int(vertices.size()) - rotor.first;
}
} // namespace

void QuestAppendTrafficModels(std::vector<CityVertex> &vertices, std::array<const char *, 128> &pages,
                              int firstFreePage, CityMesh *traffic) {
    static Asset assets[trafficRotor];
    // The Driver 2 airframes keep their real size in the larger Driver 1 units.
    const float scale = QuestTrafficScale();
    for (int i = 0; i < trafficRotor; ++i) {
        auto &asset = assets[i];
        if (asset.triangles.empty()) {
            if (i == trafficPatrol) asset = patrolLivery(assets[trafficHelicopter]);
            else if (i == trafficHelicopter) asset = loadAsset(3, "SIDEHELI", "CHOPPERCLEAN");
            else asset = loadAsset(i, i == trafficPlane ? "AERO" : "IATUG4");
        }
        if (asset.triangles.empty() || firstFreePage < 0 || firstFreePage + asset.pages.size() > pages.size())
            continue;
        std::array<int, 128> mapped{};
        for (const auto &[id, pixels] : asset.pages) {
            mapped[id] = firstFreePage;
            pages[firstFreePage++] = reinterpret_cast<const char *>(pixels.data());
        }
        auto &mesh = traffic[i];
        mesh.first = vertices.size();
        for (auto v : asset.triangles) {
            v.page = mapped[v.page];
            v.x = scaled(v.x, scale);
            v.y = scaled(v.y, scale);
            v.z = scaled(v.z, scale);
            vertices.push_back(v);
        }
        mesh.count = int(vertices.size()) - mesh.first;
        if (i == trafficHelicopter && asset.pages.count(asset.side.page))
            appendRotor(asset.side, mapped[asset.side.page], scale, vertices, traffic[trafficRotor]);
    }
}

float QuestTrafficScale() { return CityUnitsPerMetre(GameLevel) / 256.f; }
