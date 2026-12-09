#pragma once

namespace DiscTextures {
// Fixed-function PSX textures used by world packets. Returns -1 for an uncached material.
int layer(int page, unsigned clut, int bits, bool effect);
void invalidate(int x, int y, int w, int h);
void setSamplers(unsigned program);
void release();
}
