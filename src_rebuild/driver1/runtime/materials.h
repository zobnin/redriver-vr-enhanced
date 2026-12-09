#pragma once
#include "driver1/cities.h"
#include <string_view>

struct Driver1Materials {
    const char *stone, *awning, *rail, *water, *tree;
    const char *shop[5], *upper[7], *industry[3];
};
inline constexpr Driver1Materials driver1Materials[] = {
    {"TWALL04",
     "CANOPISS",
     "FENCE01",
     "SEA",
     "P-TREE02",
     {"PISSHOP", "BLDBOT", "SHPTOP"},
     {"BLDTOP", "HSETOP", "SIDEWIN", "TOP0"},
     {"WARE", "DOCK"}},
    {"BRICK1",
     "TILES1",
     "WOODWALL",
     "WATER",
     "TREE02",
     {"SHOP"},
     {"WINDOW", "WINDO", "POSH", "HOUSE", "WALL", "BRICK"},
     {"RUSTWALL", "WARE"}},
    {"TWALL2",
     "CANOPY01",
     "RODPOST",
     "LASEA",
     "TREE",
     {"SHOP_BOT", "SS1", "SS2"},
     {"SHOP_TOP", "DT3-", "DT2-", "WINDOW", "MDWING"},
     {"WARE", "FACT", "DOCK"}},
    {"CONCRETE",
     "CAFEWALL",
     "CHFENCE",
     "SEA",
     "NYTREE",
     {"ESSHOP", "SHOPP", "SHOPS", "SEACAFE"},
     {"ESWINDW", "TALLWIND", "HIGHWIND", "GLASS", "VWALL", "OLDBRIK"},
     {"WARE", "DOCK"}},
    {"FRNT4",
     "FRNT6",
     "FENCE",
     "SEA",
     "TREE1A",
     {"MARTHAS", "FRNT1"},
     {"FRNT2", "FRNT3", "FRNT4", "FRNT5", "FRNT6", "FRNT8", "FRNT9"},
     {"QUAYSIDE"}},
    {"SHACK6B", "SHACK1B", "FENCE-1C", "SEA", "DEDTREE2", {}, {}, {}},
    {"WALL", "CEILING", "PILLAR", "SEA", "TREE", {}, {}, {}}};
static_assert(std::size(driver1Materials) == CITY_COUNT - CITY_MIAMI);
inline const Driver1Materials& importedMaterials(int city) {
    return driver1Materials[city - CITY_MIAMI];
}
template <size_t N> inline bool matchesDriver1Material(std::string_view name, const char* const (&prefixes)[N]) {
    for (const char* prefix : prefixes)
        if (prefix && name.compare(0, std::char_traits<char>::length(prefix), prefix) == 0) return true;
    return false;
}
