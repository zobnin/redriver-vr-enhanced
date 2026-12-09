#include "water_shader.h"
#include <GLES3/gl3.h>
#include <array>
#include <cstdint>

namespace {
GLuint waveTexture;
constexpr int cells = 32, samplesPerCell = 4, size = cells * samplesPerCell;
constexpr int waveUnit = 8; // Units 0–7 hold PSX pages, city materials and lighting.

// Bake smooth periodic noise once. Hardware filtering then averages unresolved
// ripples at grazing angles and across the horizon in both renderers.
void createWaves() {
    std::array<uint8_t,cells*cells> lattice;
    uint32_t seed = 0x72eaf00d;
    for (auto& value : lattice) {
        seed = seed * 1664525u + 1013904223u;
        value = uint8_t(seed >> 24);
    }
    auto sample = [&](int x,int y) { return lattice[(y % cells)*cells + (x % cells)]; };
    auto weight = [](int pixel) {
        const float f = ((pixel % samplesPerCell) + .5f) / samplesPerCell;
        return f*f*(3.f-2.f*f);
    };
    std::array<uint8_t,size*size> pixels;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const int u = x / samplesPerCell, v = y / samplesPerCell;
            const float fx = weight(x), fy = weight(y);
            const float a = (1.f-fx)*sample(u,v) + fx*sample(u+1,v);
            const float b = (1.f-fx)*sample(u,v+1) + fx*sample(u+1,v+1);
            pixels[y*size+x] = uint8_t((1.f-fy)*a + fy*b + .5f);
        }
    }
    GLint active, unpack;
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glActiveTexture(GL_TEXTURE0 + waveUnit);
    glGenTextures(1,&waveTexture);
    glBindTexture(GL_TEXTURE_2D,waveTexture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexImage2D(GL_TEXTURE_2D,0,GL_R8,size,size,0,GL_RED,GL_UNSIGNED_BYTE,pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glActiveTexture(active);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
}
}

void QuestSetWaterSampler(unsigned program) {
    const GLint sampler = glGetUniformLocation(program,"u_waterWaves");
    if (sampler < 0) return;
    if (!waveTexture) createWaves();
    glUniform1i(sampler,waveUnit);
}

void QuestReleaseWaterTexture() {
    glDeleteTextures(1,&waveTexture);
    waveTexture = 0;
}
