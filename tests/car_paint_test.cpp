#undef NDEBUG
#include <cassert>
#include <array>
#include <cstdio>
#include <initializer_list>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include "atmosphere_shader.h"
#include "car_paint_shader.h"
#include "light_gpu.h"

namespace {
// Exercise the actual fragment shader on a single painted panel, without disc data.
constexpr char vertex[] = R"glsl(#version 300 es
void main() { gl_Position = vec4(0.,0.,0.,1.); gl_PointSize = 1.; }
)glsl";
constexpr char inputs[] = R"glsl(#version 300 es
precision highp float;
uniform vec4 u_water[6], u_lightBounds, v_eyeMetres;
uniform vec3 base;
uniform float v_paintStrength, shadow;
const vec3 v_paintNormal = vec3(0.,-.8,-.6);
out vec4 colour;
)glsl";
constexpr char sample[] = R"glsl(
void main() { colour = vec4(carPaint(base,shadow),1.); }
)glsl";

void attach(GLuint program, GLenum type, std::initializer_list<const char*> source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, source.size(), source.begin(), nullptr);
    glCompileShader(shader);
    GLint compiled;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char error[2048];
        glGetShaderInfoLog(shader, sizeof(error), nullptr, error);
        std::fprintf(stderr, "%s\n", error);
    }
    assert(compiled);
    glAttachShader(program, shader);
    glDeleteShader(shader);
}
}

int main() {
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(display, nullptr, nullptr)) return 77;
    const EGLint format[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                             EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLConfig config;
    EGLint count;
    if (!eglChooseConfig(display, format, &config, 1, &count) || !count) return 77;
    const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLSurface surface = eglCreatePbufferSurface(display, config, size);
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    if (!context || !surface || !eglMakeCurrent(display, surface, surface, context)) return 77;

    GLuint program = glCreateProgram();
    attach(program, GL_VERTEX_SHADER, {vertex});
    attach(program, GL_FRAGMENT_SHADER, {inputs, questAtmosphereDistance, questAtmosphereFragment,
                                         questCarPaintFragment, sample});
    glLinkProgram(program);
    GLint linked;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    assert(linked);
    glUseProgram(program);
    glDisable(GL_DITHER);
    auto uniform = [&](const char* name) { return glGetUniformLocation(program, name); };
    glUniform4f(uniform("u_water[0]"), 1, 0, 0, 0);
    glUniform4f(uniform("u_water[1]"), 0, 0, 1, 0);
    glUniform4f(uniform("u_water[3]"), 0, 0, 0, 1);
    QuestEyeLights eye{};
    eye.air[8][0] = 1.09f; eye.air[8][1] = 1.05f; eye.air[8][2] = .94f;
    eye.air[9][0] = .85f; eye.air[9][1] = .99f; eye.air[9][2] = 1.09f;
    eye.setPaintTints(false);
    glUniform4fv(uniform("u_air[0]"), 15, eye.air[0]);
    glUniform3f(uniform("base"), .90f, .30f, .15f);
    glUniform4f(uniform("u_air[11]"), 0, -.8f, -.6f, 1);
    glUniform4f(uniform("u_lightBounds"), 0, 0, 0, .48f);
    auto draw = [&](float shadow, float strength) {
        glUniform1f(uniform("shadow"), shadow);
        glUniform1f(uniform("v_paintStrength"), strength);
        glDrawArrays(GL_POINTS, 0, 1);
        std::array<unsigned char, 4> pixel{};
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        assert(glGetError() == GL_NO_ERROR);
        return pixel;
    };

    // Sun and eye aligned. Gloss should brighten even the red channel without clipping it.
    glUniform4f(uniform("v_eyeMetres"), 0, .8f, .6f, 1);
    const auto highlight = draw(1, 1), diffuse = draw(1, 0);
    const auto shade = draw(.52f, 1), partial = draw(.76f, 1);
    assert(highlight[0] < 255 && highlight[0] > diffuse[0] && highlight[1] > diffuse[1]);
    assert(shade[0] > 0 && shade[0] < partial[0] && partial[0] < highlight[0]);
    assert(shade == draw(.52f, 0));
    assert(diffuse[0] > 225 && diffuse[1] > 72 && diffuse[2] > 32);

    // Turn the eye, then put the sun behind the panel.
    glUniform4f(uniform("v_eyeMetres"), 0, 0, 1, 1);
    assert(draw(1, 1)[1] < highlight[1]);
    assert(draw(1, 0) == diffuse && draw(.52f, 1) == shade);
    glUniform4f(uniform("u_air[11]"), 0, .8f, .6f, 1);
    assert(draw(1, 1) == shade);

    // Reflected sky can still be visible in shade. Distance only fades the reflection.
    GLuint sky;
    glGenTextures(1, &sky);
    glBindTexture(GL_TEXTURE_2D, sky);
    const unsigned char blue[] = {0, 0, 255, 255};
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, blue);
    glUniform4f(uniform("u_air[7]"), 0, 0, 0, 1);
    glUniform4f(uniform("u_air[12]"), 1, 1, 1, 0);
    glUniform4f(uniform("u_water[5]"), 0, 0, 0, 1);
    const auto reflected = draw(.52f, 1);
    assert(reflected[2] > shade[2] && reflected[0] < shade[0]);
    assert(draw(.52f, 0) == shade);
    glDeleteTextures(1, &sky);

    // Miami's cyan bonnet in sun and yellow door in shade both used to turn green.
    glUniform4f(uniform("u_air[11]"), 0, -.8f, -.6f, 1);
    eye.setPaintTints(true);
    glUniform4fv(uniform("u_air[13]"), 2, eye.air[13]);
    glUniform3f(uniform("base"), .55f, .70f, .70f);
    const auto cyan = draw(1, 0);
    assert(cyan[1] > cyan[0] && cyan[1] >= cyan[2] && cyan[1] - cyan[2] <= 6);
    glUniform3f(uniform("base"), .8f, .8f, .35f);
    const auto yellow = draw(.52f, 0);
    assert(yellow[0] > yellow[2] && yellow[1] >= yellow[0] && yellow[1] - yellow[0] <= 5);

    glDeleteProgram(program);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
}
