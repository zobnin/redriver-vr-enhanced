#include "cabin_mirror.h"
#include <GLES3/gl3.h>
#include "port_log.h"

namespace CabinMirror {
bool capturing;
namespace {
GLuint framebuffer, colour, depth;
GLint oldDraw, oldRead, viewport[4];
bool failed;

bool allocate() {
    GLint oldTexture, oldDepth;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&oldTexture);
    glGetIntegerv(GL_RENDERBUFFER_BINDING,&oldDepth);
    glGenTextures(1,&colour);
    glBindTexture(GL_TEXTURE_2D,colour);
    glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,lens.width,lens.height);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D,oldTexture);
    glGenRenderbuffers(1,&depth);
    glBindRenderbuffer(GL_RENDERBUFFER,depth);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH24_STENCIL8,lens.width,lens.height);
    glBindRenderbuffer(GL_RENDERBUFFER,oldDepth);
    glGenFramebuffers(1,&framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,colour,0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,depth);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
}
}

unsigned texture() { return colour; }

void bindTarget() {
    glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
    glViewport(0,0,lens.width,lens.height);
}

bool begin() {
    if (failed) return false;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&oldDraw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&oldRead);
    glGetIntegerv(GL_VIEWPORT,viewport);
    if (!framebuffer && !allocate()) {
        PortLog(PortLogLevel::error,"REDRIVER2","Could not create the rear-view mirror framebuffer");
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,oldDraw);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,oldRead);
        release();
        failed=true;
        return false;
    }
    bindTarget();
    const bool scissor=glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    // The presenter has just cleared the main eye with this scene's sky colour.
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    capturing=true;
    return true;
}

void end() {
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,framebuffer);
    const GLenum transient[]{GL_DEPTH_ATTACHMENT,GL_STENCIL_ATTACHMENT};
    glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER,2,transient);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,oldDraw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,oldRead);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    capturing=false;
}

void release() {
    if (framebuffer) glDeleteFramebuffers(1,&framebuffer);
    if (depth) glDeleteRenderbuffers(1,&depth);
    if (colour) glDeleteTextures(1,&colour);
    framebuffer=depth=colour=0;
    failed=capturing=false;
}
}
