#include "sky_reflection.h"
#include <GLES3/gl3.h>

namespace SkyReflection {
namespace {
constexpr int textureUnit = 9;
GLuint texture;
Pixels sky{};
bool dirty = true;

void upload() {
    GLint active, unpack;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0 + textureUnit);
    if (!texture) glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, sky.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glActiveTexture(active);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpack);
    dirty = false;
}
}

void update(const Pixels& pixels) {
    sky = pixels;
    dirty = true;
    if (texture) upload();
}

void bind(unsigned program) {
    const GLint sampler = glGetUniformLocation(program, "u_paintSky");
    if (sampler < 0) return;
    if (dirty) upload();
    glUniform1i(sampler, textureUnit);
}

void release() {
    glDeleteTextures(1, &texture);
    texture = 0;
    dirty = true;
}
}
