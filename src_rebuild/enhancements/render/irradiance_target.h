#pragma once
#include <GLES3/gl3.h>

// A dry surface's diffuse response is independent of its disc texture. Keep
// irradiance, eye depth and normal together so interpolation cannot cross a kerb.
struct IrradianceTarget {
    static constexpr int lightUnit = 14, normalUnit = 15;
    GLuint fbo{}, textures[2]{}, depth{};
    int width{}, height{};
    bool ready{};

    void release() {
        glDeleteFramebuffers(1,&fbo);
        glDeleteTextures(2,textures);
        glDeleteRenderbuffers(1,&depth);
        *this = {};
    }
    bool resize(int w, int h) {
        if (width == w && height == h) return ready;
        release();
        width = w;
        height = h;
        GLint previous, active, renderbuffer;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&previous);
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&renderbuffer);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGenFramebuffers(1,&fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
        glGenTextures(2,textures);
        const GLenum attachments[] = {GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
        for (int i=0; i<2; ++i) {
            glActiveTexture(GL_TEXTURE0+(i ? normalUnit : lightUnit));
            glBindTexture(GL_TEXTURE_2D,textures[i]);
            glTexStorage2D(GL_TEXTURE_2D,1,i ? GL_RGBA8 : GL_RGBA16F,w,h);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,attachments[i],GL_TEXTURE_2D,textures[i],0);
        }
        glDrawBuffers(2,attachments);
        glGenRenderbuffers(1,&depth);
        glBindRenderbuffer(GL_RENDERBUFFER,depth);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,w,h);
        glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);
        ready = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindRenderbuffer(GL_RENDERBUFFER,renderbuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,previous);
        glActiveTexture(active);
        return ready;
    }
};
