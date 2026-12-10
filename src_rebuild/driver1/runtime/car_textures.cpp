#include "driver1/cities.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "driver2.h"
#include "car_textures.h"
#include "credits.h"
#include "C/cars.h"
#include "story.h"
#include "C/mission.h"
#include "C/system.h"
#include "C/texture.h"
#include "packed_texture_page.h"

namespace {
// Converted model numbers 8 and up are the detailed, driveable PS1 bodies.
// New York special 10 has the roof light bar. Use the civilian coupe (12) in traffic.
constexpr int bodies[][2] = {{8, 9}, {8, 10}, {8, 9}, {8, 12}, {8, 8}, {8, 8}};
constexpr int garageCars[] = {8, Driver1::garageParkedModel};

const int* cityBodies() {
    return GameLevel == CITY_GARAGE ? garageCars : bodies[GameLevel - CITY_MIAMI];
}
using Palette = std::array<u_short, 16>;
struct Page {
    int id = -1;
    std::vector<u_short> pixels;
    std::vector<Palette> base;
};
// The enhanced renderer draws to GL. Both 320-pixel display buffers in PS1
// VRAM are free during a ride. Keep their last 64 lower words for palettes.
constexpr RECT16 bodyPageRects[] = {{0,256,64,256},{64,256,64,256},{128,256,64,256},
                                    {192,256,64,256},{0,0,64,256},{64,0,64,256}};
std::array<Page, std::size(bodyPageRects)> pages;
std::vector<Palette> palettes;

int component(int word, int channel) {
    return (word >> (5 * channel)) & 31;
}
int brightness(int word) {
    return 3 * component(word, 0) + 6 * component(word, 1) + component(word, 2);
}

std::array<int, 16> byBrightness(const Palette& palette) {
    std::array<int, 16> order{};
    for (int i = 0; i < 16; ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](int a, int b) { return brightness(palette[a]) < brightness(palette[b]); });
    return order;
}

// Match paint shades to the bonnet. Chrome, glass, tyres and contrasting
// lights keep their original entries. Use the city's own civilian paint ramps.
Palette repaint(const Palette& original, const Palette& bonnet, const Palette& target) {
    Palette result = original;
    for (auto& word : result) {
        if (!(word & 0x7fff)) continue;
        int best = -1, error = 33;
        for (int i = 0; i < 16; ++i) {
            int d = 0;
            for (int c = 0; c < 3; ++c) {
                int diff = component(word, c) - component(bonnet[i], c);
                d += diff * diff;
            }
            if (d < error) {
                error = d;
                best = i;
            }
        }
        if (best < 0) continue;
        int colour = word & 0x8000;
        for (int c = 0; c < 3; ++c)
            colour |=
                std::clamp(component(target[best], c) + component(word, c) - component(bonnet[best], c), 0, 31)
                << (5 * c);
        word = colour ? colour : 0x8000;
    }
    return result;
}

u_short addPalette(const Palette& p) {
    const int i = int(palettes.size());
    palettes.push_back(p);
    return GetClut(256 + 16 * (i % 4), 256 + i / 4);
}

Palette readPalette(u_short address) {
    Palette p;
    RECT16 area{short(16 * (address & 63)), short(address >> 6), 16, 1};
    StoreImage(&area, reinterpret_cast<u_long*>(p.data()));
    return p;
}

constexpr unsigned slots(std::initializer_list<int> indices) {
    unsigned mask = 0;
    for (int index : indices) mask |= 1u << index;
    return mask;
}

// Each PS1 body has its own indexed artwork. The windshield and side window
// tiles include the surrounding sheet metal. Repeated bodies reuse the same
// texel indices across cities, even when the level supplies a different CLUT.
struct WindowPaint {
    char body;
    unsigned windshield, sideWindows;
};
constexpr WindowPaint windowPaint[] = {
    {'1', slots({4, 5, 12, 13, 14, 15}),    slots({2, 5, 6, 10, 11, 13})},
    {'3', slots({1, 2, 8, 10, 11, 13, 14}), slots({2, 4, 5, 8, 11, 12, 15})},
    {'5', slots({3, 4, 8, 9, 10}),          slots({1, 3, 7, 9, 10, 14, 15})},
    {'6', slots({3, 6, 7, 13, 15}),         slots({3, 6, 7, 9, 13, 15})},
    {'8', slots({2, 7, 8, 11, 12, 15}),     slots({3, 6, 7, 11, 13, 14})},
    {'A', slots({3, 6, 10, 11, 15}),        slots({2, 5, 7, 9, 10, 13})},
    {'B', slots({2, 4, 9, 14, 15}),         slots({4, 5, 7, 9, 12, 13, 15})},
    {'C', slots({13}),                      slots({5, 8, 9, 12, 13})},
    {'D', slots({1, 4, 8}),                 slots({1, 2, 3, 6, 7, 9, 10, 11})},
    {'E', slots({4, 7, 8, 10, 11, 12, 13}), slots({2, 4, 6, 7, 8, 9, 11, 15})},
    {'G', slots({5}),                       slots({5, 9, 12})},
};

unsigned roofPaintSlots(const char* name) {
    if (std::strstr(name, "ROF_DM0")) return 0xffff;
    const bool windshield = !std::strcmp(name + 1, "WIN_DM0");
    if (windshield || !std::strcmp(name + 1, "SWN_DM0"))
        for (const auto& material : windowPaint)
            if (material.body == name[0])
                return windshield ? material.windshield : material.sideWindows;
    return 0;
}

Palette panelPaint(const Palette& panel, const Palette& source, const Palette& paint, unsigned slots = 0xffff) {
    const auto from = byBrightness(source), to = byBrightness(panel);
    Palette target = panel;
    const auto peak = [](int word) {
        return std::max({component(word, 0), component(word, 1), component(word, 2)});
    };
    for (int i = 0; i < 16; ++i) {
        const int donor = from[i], slot = to[i];
        if (!(slots & (1u << slot))) continue;
        const int shade = peak(panel[slot]), reference = peak(source[donor]);
        if (!shade || !reference || !paint[donor]) continue;
        // Some cities use a nearly black civilian base (New York's bonnet is 1–6 out of 31).
        // When both the detailed panel and the new paint are brighter than that base,
        // use the brighter of their two shades as the limit. Scale RGB together to keep the hue.
        const int divisor = std::max(reference, std::min(shade, peak(paint[donor])));
        int word = panel[slot] & 0x8000;
        for (int c = 0; c < 3; ++c)
            word |= ((shade * component(paint[donor], c) + divisor / 2) / divisor) << (5 * c);
        target[slot] = word ? word : 0x8000;
    }
    return target;
}

void setPaint(int pair) {
    auto& first = pages[2 * pair];
    auto& second = pages[2 * pair + 1];
    if (first.id < 0 || second.id < 0) return;
    const Palette* bonnet = nullptr;
    for (auto* p : {&first, &second})
        for (int i = 0; i < int(p->base.size()) && i < tpage_texamts[p->id]; ++i) {
            const char* name = texturename_buffer + tpage_ids[p->id][i].nameoffset;
            if (std::strstr(name, "BON_DM0")) bonnet = &p->base[i];
        }
    int page, slot;
    if (!bonnet || !GetTEXINFName("BON", &page, &slot)) return;
    const auto& paints = civ_clut[GetCarPalIndex(page)][slot];
    const Palette source = readPalette(texture_cluts[page][slot]);
    int roofPage, roofSlot;
    const bool haveRoof = GetTEXINFName("ROF", &roofPage, &roofSlot) != nullptr;
    const Palette roofSource = haveRoof ? readPalette(texture_cluts[roofPage][roofSlot]) : source;
    for (int variant = 1; variant < 6; ++variant) {
        if (!paints[variant] || paints[variant] == texture_cluts[page][slot]) continue;
        const Palette paint = readPalette(paints[variant]);
        const Palette target = panelPaint(*bonnet, source, paint);
        const auto roof = haveRoof ? civ_clut[GetCarPalIndex(roofPage)][roofSlot][variant] : 0;
        const Palette roofPaint = roof ? readPalette(roof) : paint;
        for (auto* p : {&first, &second})
            for (int i = 0; i < int(p->base.size()) && i < tpage_texamts[p->id]; ++i) {
                const char* name = texturename_buffer + tpage_ids[p->id][i].nameoffset;
                if (!std::strstr(name, "DM0")) continue;
                // The police car has a fixed white roof, door surrounds and doors.
                if (!std::strcmp(name, "9ROF_DM0")) continue;
                const unsigned roofSlots = roofPaintSlots(name);
                if (!roofSlots && (std::strstr(name, "WIN") || std::strstr(name, "SWN"))) continue;
                if (palettes.size() >= 1024) return; // 64 VRAM words by 256 lines
                Palette colours;
                if (roofSlots) {
                    colours = panelPaint(p->base[i], roof ? roofSource : source, roofPaint, roofSlots);
                } else {
                    colours = repaint(p->base[i], *bonnet, target);
                }
                civ_clut[GetCarPalIndex(p->id)][i][variant] = addPalette(colours);
            }
    }
}
} // namespace

int Driver1LegacyPlayerBody(int city, int model) {
    if (model != 1 && model != 2) return model;
    if (city == CITY_GARAGE) return garageCars[model - 1];
    return bodies[city - CITY_MIAMI][model - 1];
}

bool Driver1SpareBodyPages(int body) {
    const int player = residentCarModels[0];
    const auto* city = cityBodies();
    return player < 8 || player == body || player == city[0] || player == city[1];
}

int Driver1BodyModel(int slot, int civilianModel, const int* modelOffsets) {
    if (civilianModel < 1 || civilianModel > 2) return civilianModel;
    // Newcastle supplies one detailed player body and two distinct civilian bodies for the credits.
    if (Driver1::Credits::active() && slot != 0) return civilianModel;
    // Mission scripts address the original city cars by resident slot.
    if (Driver1Story::mission(gCurrentMissionNumber) || GameType == GAME_PURSUIT) return civilianModel;
    // Older garage imports only contain the first textured body.
    const bool oneBody = GameLevel == CITY_NEWCASTLE || GameLevel == CITY_TRAIN ||
                         (GameLevel == CITY_GARAGE && modelOffsets[3 * Driver1::garageParkedModel] < 0);
    const int pair = oneBody ? 0 : civilianModel - 1;
    if (pages[2 * pair].id < 0 || pages[2 * pair + 1].id < 0) return civilianModel;
    return cityBodies()[pair];
}

void LoadDriver1CarPages(int& sector, const XYPAIR* special, int count) {
    pages = {};
    palettes.clear();
    auto& banks = carTpages[GameLevel];
    std::fill(banks + 4, std::end(banks), -1);
    const auto* city = cityBodies();
    // A mission's player car or a street scene's cab.
    int spareBody = 0;
    for (int slot = 0; GameLevel <= CITY_NEWYORK && !spareBody && slot < MAX_CAR_RESIDENT_MODELS; ++slot) {
        const int body = residentCarModels[slot];
        if (body >= 8 && body != city[0] && body != city[1]) spareBody = body;
    }
    for (int i = 0; i < count; ++i) {
        const int start = sector, bytes = special[i].y, id = special[i].x;
        sector += (bytes + 2047) / 2048;
        const int model = GameLevel == CITY_GARAGE && i / 2 == 1 ? Driver1::garageParkedModel : 8 + i / 2;
        int pair = model == city[0] ? 0 : model == city[1] ? 1 : model == spareBody ? 2 : -1;
        if (pair < 0 || unsigned(id) >= unsigned(tpage_amount) || bytes < 4 || bytes > 65536) continue;
        const int index = 2 * pair + i % 2;
        std::vector<char> block((sector - start) * 2048);
        loadsectors(block.data(), start, sector - start);
        int n;
        memcpy(&n, block.data(), sizeof(n));
        if (n < 1 || n > TEXTURE_PALETTES_PER_PAGE || 4 + 32 * n >= bytes) continue;
        auto& p = pages[index];
        p.base.resize(n);
        memcpy(p.base.data(), block.data() + 4, n * sizeof(Palette));
        p.pixels.resize(64 * 256);
        const int offset = 4 + n * 32;
        if (!DecodePackedTexturePage(reinterpret_cast<unsigned char*>(p.pixels.data()),
                                     reinterpret_cast<const unsigned char*>(block.data() + offset),
                                     bytes - offset))
            continue;
        p.id = banks[4 + index] = id;
        texture_pages[id] = GetTPage(0, 0, bodyPageRects[index].x, bodyPageRects[index].y);
        for (int j = 0; j < n; ++j) {
            const auto clut = addPalette(p.base[j]);
            texture_cluts[id][j] = clut;
            std::fill_n(civ_clut[4 + index][j], 6, clut);
        }
    }
    setPaint(0);
    setPaint(1);
    setPaint(2);
}

void UploadDriver1CarPages() {
    if (!IsDriver1City(GameLevel) || palettes.empty()) return;
    // The enhanced presenters render into GL framebuffers. The lower PS1
    // display buffer is available after SetupDrawBuffers clears it at ride start.
    for (int i = 0; i < int(pages.size()); ++i) {
        auto& p = pages[i];
        if (p.id < 0) continue;
        RECT16 rect = bodyPageRects[i];
        LoadImage(&rect, reinterpret_cast<u_long*>(p.pixels.data()));
    }
    palettes.resize((palettes.size() + 3) / 4 * 4);
    RECT16 rect{256, 256, 64, short(palettes.size() / 4)};
    LoadImage(&rect, reinterpret_cast<u_long*>(palettes.data()));
}
