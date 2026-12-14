#undef NDEBUG
#include <cassert>
#include "driver1/runtime/paint_palette.h"

using namespace Driver1::Paint;

constexpr uint16_t rgb(int r, int g, int b) {
    return r | (g << 5) | (b << 10);
}

int main() {
    // Miami coupe. The darker red door is close to the bonnet in the base
    // palette. Carrying its RGB difference over to yellow used to add green.
    const Palette bonnet{rgb(22, 4, 1)};
    const Palette body{rgb(19, 4, 2), uint16_t(0x8000 | rgb(21, 6, 2)), bonnet[0],
                       rgb(29, 29, 29), 0, 0x8000};
    const Palette yellow{rgb(22, 22, 7)};
    const auto result = repaint(body, bonnet, yellow);
    assert(result[0] == rgb(19, 19, 6));
    assert(result[1] == (0x8000 | rgb(21, 21, 7)));
    assert(result[2] == yellow[0]);
    for (int i = 3; i < 16; ++i) assert(result[i] == body[i]);

    const auto cyan = repaint(body, bonnet, {rgb(7, 11, 11)});
    assert(cyan[0] == rgb(6, 10, 10));
    const auto green = repaint(body, bonnet, {rgb(3, 22, 4)});
    assert(green[0] == rgb(3, 19, 3));
    assert(shadePaint(rgb(31, 26, 25), rgb(1, 1, 1), rgb(20, 30, 10)) == rgb(21, 31, 10));
    assert(shadePaint(1, 31, 1) == 0x8000); // Rounding to black must not make a hole.
}
