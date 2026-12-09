#pragma once
#include <cstdint>

namespace Driver1 {
struct CreditLine {
    enum { text, textGap, textBigGap, portrait, logo };
    std::uint8_t type, style, advance;
    char name[29];
};
static_assert(sizeof(CreditLine) == 32);
constexpr int creditLineCount = 140;
}
