#include "disc_texture_cache.h"
#include <GLES3/gl3.h>
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

extern unsigned short vram[]; // PsyCross's CPU copy, 1024 x 512 words.

namespace DiscTextures {
namespace {
constexpr int size = 256, capacity = 48, colourUnit = 11, coverageUnit = 12;
struct Rect {
    int x, y, w, h;
    bool overlaps(Rect r) const {
        return x < r.x+r.w && r.x < x+w && y < r.y+r.h && r.y < y+h;
    }
};
struct Page { Rect indices, palette; int bits; bool dirty; };
std::vector<Page> pages;
std::unordered_map<uint32_t,int> slots;
GLuint colour{}, coverage{};
int ordinaryPages{};

void allocate(GLuint& texture, int unit, GLenum format) {
    glActiveTexture(GL_TEXTURE0+unit);
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D_ARRAY,texture);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,format,size,size,capacity);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
}

void decode(Page& page, int layer) {
    static std::array<std::array<uint8_t,4>,size*size> pixels;
    static std::array<uint8_t,size*size> mask;
    const auto* palette = vram + 1024*page.palette.y + page.palette.x;
    std::array<std::array<uint8_t,4>,256> colours;
    for (int i=0; i<page.palette.w; ++i) {
        const unsigned c = palette[i];
        colours[i] = {uint8_t((c&31)*8),uint8_t(((c>>5)&31)*8),uint8_t(((c>>10)&31)*8),
                      uint8_t(255-(c>>15)*128)};
    }
    const int perWord = 16/page.bits;
    for (int y=0; y<size; ++y) {
        const auto* row = vram + (y+page.indices.y)*1024 + page.indices.x;
        for (int x=0; x<size; ++x) {
            const int index = (row[x/perWord] >> ((x%perWord)*page.bits)) & (page.palette.w-1);
            pixels[y*size+x] = colours[index];
            mask[y*size+x] = palette[index] ? 255 : 0;
        }
    }
    GLint active, unpack;
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    if (!colour) {
        allocate(colour,colourUnit,GL_RGBA8);
        allocate(coverage,coverageUnit,GL_R8);
    }
    glActiveTexture(GL_TEXTURE0+colourUnit);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY,0,0,0,layer,size,size,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    glActiveTexture(GL_TEXTURE0+coverageUnit);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY,0,0,0,layer,size,size,1,GL_RED,GL_UNSIGNED_BYTE,mask.data());
    glActiveTexture(active);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
    page.dirty = false;
}
}

int layer(int page, unsigned clut, int bits, bool effect) {
    const uint32_t key = ((clut & 32767u)<<6) | ((bits==8 ? 1u : 0u)<<5) | (page&31);
    auto it = slots.find(key);
    int slot;
    if (it == slots.end()) {
        // Vehicle paint variants can fill the cache before the first smoke plume.
        if (pages.size() == capacity || (!effect && ordinaryPages >= capacity-8)) return -1;
        Rect indices{(page&15)*64, ((page>>4)&1)*256, size*bits/16, size};
        Rect palette{int(clut&63)*16, int((clut>>6)&511), 1<<bits, 1};
        if (indices.x+indices.w > 1024 || palette.x+palette.w > 1024) return -1;
        slot = int(pages.size());
        if (!effect) ++ordinaryPages;
        slots.emplace(key,slot);
        pages.push_back({indices,palette,bits,true});
    } else {
        slot = it->second;
    }
    if (pages[slot].dirty) decode(pages[slot],slot);
    return slot;
}

void invalidate(int x, int y, int w, int h) {
    const Rect changed{x,y,w,h};
    for (auto& page : pages)
        if (page.indices.overlaps(changed) || page.palette.overlaps(changed)) page.dirty = true;
}

void setSamplers(unsigned program) {
    glUniform1i(glGetUniformLocation(program,"discColour"),colourUnit);
    glUniform1i(glGetUniformLocation(program,"discCoverage"),coverageUnit);
}
void release() {
    glDeleteTextures(1,&colour);
    glDeleteTextures(1,&coverage);
    colour = coverage = 0;
    pages.clear();
    slots.clear();
    ordinaryPages = 0;
}
}
