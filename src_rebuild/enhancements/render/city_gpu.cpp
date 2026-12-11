#include <GLES3/gl3.h>
#include "port_log.h"
#include <algorithm>
#include <cstddef>
#include <cmath>
#include <cstring>
#include <string>
#include "light_shader.h"
#include "disc_texture_cache.h"
#include "irradiance_target.h"
#include "atmosphere_shader.h"
#include "sky_reflection.h"
#include "performance_shader.h"
#include "water_shader.h"
#include "tree_variation.h"
#include "helicopter.h"
#include "searchlight_shader.h"
#include "city_gpu.h"
#include "windscreen.h"
#include "settings.h"
#include "projection.h"
#include "performance_gpu.h"
#include "driver2.h"
#include <PsyX/PsyX_render.h>
#include <PsyX/PsyX_public.h>
#include "light_gpu.h"
#include "C/camera.h"
#include "C/draw.h"
#include "C/event.h"
#include "C/system.h"
#include "C/sky.h"
#include "C/main.h"
#include "C/mission.h"
#include "C/tile.h"
#include "C/texture.h"
#include "scenery.h"
#include "streets.h"
#include "street_lamps.h"

extern int gContentOverride;

namespace {
GLuint program, vao, geometry, instances, waterGeometry, atlas, farGroups;
GLuint facadeVao, facadeBuffer;
GLuint glassProgram, glassVao, glassBuffer;
GLint glassLens, glassDepth, glassLight;
bool glassUnavailable;
struct CityMaterial {
    GLuint id{};
    GLint atmosphereLoc, rotation, billboard, camera, projection, sceneDepthLoc, bridgePoses, shades, wind;
    GLint sharpGround, snowCover, lightData, lightTiles, lightBounds, tileScale, waterParams, sunTransform;
    GLint screenLightScale;
    QuestLampUniforms lampUniforms;
};
constexpr int diffusePass = int(QuestMaterialLight::count), resolvePass = diffusePass+1;
std::array<CityMaterial,resolvePass+1> materialsByLight;
IrradianceTarget irradiance;
GLuint beamProgram;
GLint beamSource, beamEnd, beamProjection, beamDepth, beamStrength, beamWall;
constexpr int ceilingLayer = 4, shadowLayers = ceilingLayer + 1;
GLuint shadowProgram, shadowFbo[shadowLayers], shadowDepth, carOwners, carVao, carBuffer;
GLint shadowCamera, shadowScale, shadowWind, solidCar, peelCars;
constexpr int shadowHalfHeight = 131072;
SunProjection shadowProjection, farShadowProjection;
bool ceilingsReady;
struct AtlasVertex {
    short x, y, z;
    unsigned short u, v;
    uint8_t layer, shade, wireWeight;
    int8_t roadEdgeX, roadEdgeZ, roadEdgeY;
};
struct FacadeVertex {
    AtlasVertex vertex;
    CityInstance placement;
};
struct FacadeSpan { GLint first; GLsizei count; };
constexpr size_t maxFacadeVertices = 256 * 1024 / sizeof(FacadeVertex);
std::vector<AtlasVertex> atlasVertices;
std::vector<FacadeVertex> facadeVertices;
std::vector<FacadeSpan> facadeSpans;
constexpr int atlasSize = 1024;
constexpr int gutter = 4; // Two mip levels; neighbouring materials never bleed together.
struct MaterialRect {
    int x = 256, y = 256, right = -1, bottom = -1;
    int destX{}, destY{}, layer{};
};
std::vector<CityInstance> visible;

const char* vertexSource = R"(#version 300 es
precision highp float;
layout(location=0) in vec3 vertex;
layout(location=1) in vec2 material;
layout(location=4) in float texLayer;
layout(location=6) in float wireWeight;
layout(location=7) in vec3 roadEdgeOffset;
layout(location=5) in vec4 waterCorners;
layout(location=2) in float shade;
layout(location=3) in vec4 placement;
layout(location=8) in highp uint groupData;
flat out float facadeOpacity;
out mediump vec4 aerial;
uniform mat3 rotation, billboard;
uniform vec3 camera, shades[15];
uniform vec2 wind;
uniform vec2 yawTable[64];
uniform vec4 treeShapes[64];
uniform vec4 bridgePoses[16];
uniform vec4 projection;
uniform vec2 sceneDepth;
#ifdef SUN_SHADOW_PASS
uniform vec4 sunProjection;
uniform bool solidCar;
flat out highp uint casterOwner;
flat out float casterCoverage;
#endif
out vec2 uv;
flat out int layer;
flat out int isWater;
uniform int sharpGround;
flat out int shadowReceiver;
flat out int sharpTexels;
flat out float snowRetention;
flat out int leafTint;
flat out float canvasGain;
out highp vec4 v_eyeMetres;
flat out vec3 light;
#ifndef SUN_SHADOW_PASS
// Insert the same radial ramp used by the PSX world shader.
ATMOSPHERE_DISTANCE
#endif
void main() {
    facadeOpacity = float(groupData)/65535.;
    int placementFlags = int(max(placement.w,0.));
    int yaw = placementFlags & 63, bridge = ((placementFlags & 2047)/64)-1, n = int(shade) & 63;
    vec2 axis = yawTable[yaw];
    if (placement.w < 0.) {
        float angle = -1. - placement.w;
        axis = vec2(cos(angle),sin(angle));
    }
    vec2 localXZ = vertex.xz;
    float localY = vertex.y;
    bool tree = n >= 39 && n <= 42;
    int detail = placementFlags >> 12; // Road edge mask or tree shape, tint and original lighting flag.
    int edges = tree ? 0 : detail;
    if (edges != 0) {
        bool joinX = (edges & (vertex.x < 0.0 ? 4 : 1)) != 0;
        bool joinZ = (edges & (vertex.z < 0.0 ? 2 : 8)) != 0;
        if (joinX) localXZ.x += roadEdgeOffset.x;
        if (joinZ) localXZ.y += roadEdgeOffset.y;
        if ((edges & 16) != 0 ? joinX : joinZ) localY += roadEdgeOffset.z;
    }
    vec3 v = vec3(dot(axis,localXZ), localY, dot(vec2(-axis.y,axis.x),localXZ));
    bool sprite = n == 34 || n == 35;
    vec3 world = placement.xyz+v;
    leafTint = 0;
    if (tree) {
        vec4 shape = treeShapes[detail & 63];
        float rise = -vertex.y;
        world.y = placement.y - rise * shape.x;
        world.xz += v.xz * (shape.y * clamp(rise / 160.0, 0.0, 1.0));
        world.xz += vec2(axis.x,-axis.y) * (rise * shape.z);
        float phase = wind.x + dot(placement.xz,vec2(.00023,.00017));
        world.xz += vec2(1.0,.42) * (sin(phase) * wind.y * rise * shape.x * shape.w);
        if (n <= 40) leafTint = (detail >> 6) & 3;
    }
    if (n == 46) {
        float flex = wireWeight/255.;
        float phase = 3.*wind.x + dot(placement.xz,vec2(.00023,.00017)) - 4.8*flex + vertex.x*.0025;
        float flutter = sin(phase) + .27*sin(2.*phase+flex);
        world.xz += vec2(axis.y,axis.x) * (18.+1800.*wind.y)*flex*flutter;
        world.y += 8.*flex*cos(phase);
    }
    uv = (material.xy + vec2(0.5))/1024.0;
    layer = int(texLayer) & 127;
    if (n == 47) {
        uv = material.xy / 255.;
        layer = -1 - int(texLayer); // A negative layer carries the blue component of untextured paint.
    }
#ifdef SUN_SHADOW_PASS
    casterCoverage = solidCar ? 1.-fract(material.x)*(512./255.) : 1.;
    casterOwner = solidCar ? uint(material.x) : groupData; // The car VAO supplies the one-based slot here.
    vec3 relative = (solidCar ? vertex : world) - camera;
    // The map stores height. Level faces of a caster, such as the pavement
    // inside Driver 1 building models, can lie flush with the street tiles or
    // 1-2 units above them. Record them 6 units lower so a flush receiver never
    // compares against its own height. Walls keep their depth: lowering them
    // would lift their shadow off the ground. The normal index sets one of
    // its two low bits on faces flatter than 45 degrees.
    bool level = n < 32 ? (n & 3) != 0 : n == 33 || n == 37 || n == 47;
    float casterDepth = relative.y + (!solidCar && level ? 6.0 : 0.0);
    gl_Position = vec4((relative.xz - relative.y*sunProjection.xy)*sunProjection.z,
                        casterDepth*sunProjection.w,1.0);
    return;
#else
    if (wireWeight > 0.0 && n != 46) {
        float phase = wind.x + dot(placement.xz,vec2(.00023,.00017));
        float gust = sin(phase) + .22*sin(phase*2.0 + vertex.x*.001);
        world.xz += vec2(axis.y,axis.x) * gust * wind.y * wireWeight * 6.0;
        world.y += cos(phase) * wind.y * wireWeight * 1.8;
    }
    bool openWater = n == 38;
    if (openWater) world.y += waterCorners[int(vertex.x > 0.0) + 2 * int(vertex.z > 0.0)];
    if (bridge>=0) {
        vec4 hinge=bridgePoses[bridge];
        float h=(hinge.w>0.5 ? world.x : world.z)-hinge.z;
        float rotated=dot(hinge.xy,vec2(h,world.y))+hinge.z;
        world.y=dot(vec2(-hinge.y,hinge.x),vec2(h,world.y));
        if(hinge.w>0.5) world.x=rotated; else world.z=rotated;
    }
    vec3 eye = sprite ? rotation*(placement.xyz-camera)+billboard*vertex : rotation*(world-camera);
    int plane = ((yaw/8)*4-n) & 31;
    int colour = openWater ? 12 : n >= 32 ? n-24 : ((plane & 3)==0 ? plane/4 : (plane & 3)==2 ? 5 : 0);
    // Generated canopy cloth uses the city's ambient light and its own reflectance.
    canvasGain = n == 43 ? .64 : n == 44 ? .53 : n == 45 ? .38 : 1.0;
    if (canvasGain < 1.0 || n == 46) colour = 8;
    if (n == 47) colour = 9;
    if (layer >= 0 && texLayer >= 128.) canvasGain = 2.;
    if (tree) colour = (n == 40 || n == 42 || (detail & 256) != 0) ? 11 : 14;
    light = shades[sprite && yaw==63 ? 11 : colour];
    snowRetention = (n == 33 || n == 47) ? .12 : .84;
    shadowReceiver = int(shade) >= 128 ? -1 : (tree || sprite) ? 0 : 1;
    sharpTexels = int((sharpGround != 0 && n == 33) || (sharpGround == 2 && n == 37));
    isWater = openWater ? 2 : int(n == 36);
    v_eyeMetres = vec4(eye/256.0, (placementFlags & 2048) != 0 ? 2.0 : 1.0);
    vec2 ray = world.xz/256.0 - u_air[10].zw;
    float distance = length(ray);
    aerial = vec4(0.);
    if (u_air[9].w > 0. && distance > u_air[8].w) {
        float opacity = airOpacity(distance,u_air[2].w-world.y/256.);
        aerial = vec4(opacity*horizonColour(ray), opacity);
    }
    // Match TileNxN's separate depth priorities for the road bed and its paint.
    // Applying the scale to depth alone preserves coverage at shared edges.
    // Driver 1 pavement off the tile grid yields to the grid's coplanar strips.
    float bias = (int(shade) & 64) != 0 ? 0.991 : n==37 ? 1.005 : n==33 ? ((edges & 32) != 0 ? 0.997 : 0.995) : 1.0;
    vec2 xy = eye.xy*projection.xy + eye.z*projection.zw;
    gl_Position = vec4(xy, sceneDepth.x*eye.z-sceneDepth.y/bias, eye.z);
#endif
})";
const char* fragmentSource = R"(#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2DArray atlas;
uniform highp vec4 u_lightBounds;
in highp vec4 v_eyeMetres;
const float v_paintStrength = 0.0;
const vec3 v_paintNormal = vec3(0.0);
in vec2 uv;
flat in int layer;
flat in int isWater;
#define WATER_RECEIVER (isWater != 0)
flat in int shadowReceiver;
flat in int sharpTexels;
flat in float snowRetention;
flat in int leafTint;
flat in float canvasGain;
uniform bool snowCover;
flat in float facadeOpacity;
in mediump vec4 aerial;
uniform highp vec4 u_water[6];
flat in vec3 light;
layout(location=0) out vec4 colour;
)";
const char* diffuseFragment = R"(
layout(location=1) out vec4 surface;
void main() {
    if (isWater == 2) discard;
    if (layer >= 0 && textureLod(atlas,vec3(uv,float(layer)),0.).a < .5) discard;
    colour = vec4(localLighting(vec3(1.))/.65,v_eyeMetres.z);
    surface = vec4(surfaceNormalToEye()*.5+.5,1.);
})";

const char* fragmentMain = R"(
uniform highp sampler2D diffuseLight, diffuseSurface;
uniform vec2 screenLightScale;
vec3 cityLighting(vec3 albedo) {
#ifdef RESOLVE_CITY_LIGHT
    vec2 coord = gl_FragCoord.xy*screenLightScale;
    vec4 lit = textureLod(diffuseLight,coord,0.);
    // Irradiance is nonnegative. A black bilinear sample means every
    // contributing receiver is dark, including at a depth discontinuity.
    if (all(equal(lit.rgb,vec3(0.)))) return vec3(0.);
    vec3 normal = surfaceNormalToEye();
    vec3 encoded = textureLod(diffuseSurface,coord,0.).xyz*2.-1.;
    float tolerance = clamp(.014*v_eyeMetres.z,.06,.4);
    if (abs(lit.a-v_eyeMetres.z) < tolerance && dot(normal,encoded)>.96)
        return lit.rgb*(.13+.52*albedo);
    // At a silhouette the filtered sample can belong to another object. Choose
    // among the four actual receivers; uncovered subpixel edges retain ambient light.
    ivec2 size = textureSize(diffuseLight,0);
    vec2 p = coord*vec2(size)-.5;
    ivec2 base = ivec2(floor(p));
    vec2 f = fract(p);
    vec3 sum = vec3(0.);
    float total = 0.;
    for (int y=0; y<2; ++y) for (int x=0; x<2; ++x) {
        ivec2 tc = clamp(base+ivec2(x,y),ivec2(0),size-1);
        vec4 tap = texelFetch(diffuseLight,tc,0);
        vec3 n = texelFetch(diffuseSurface,tc,0).xyz*2.-1.;
        float w = (x==0 ? 1.-f.x : f.x)*(y==0 ? 1.-f.y : f.y);
        w *= smoothstep(.80,.96,dot(normal,n))*(1.-smoothstep(tolerance,4.*tolerance,abs(tap.a-v_eyeMetres.z)));
        sum += tap.rgb*w;
        total += w;
    }
    return sum/max(.03,total)*(.13+.52*albedo);
#else
    return localLighting(albedo);
#endif
}
void main() {
    // Open water uses continuous world-space ripples across the collision cells.
    vec4 texel;
    if (isWater == 2) {
        texel = vec4(.5,.5,.5,1.0);
    } else if (layer < 0) {
        texel = vec4(uv, float(-1-layer)/255., 1.);
    } else if (sharpTexels != 0) {
        // Use pixel coverage for sharp magnification while always sampling the original artwork.
        vec2 dx = dFdx(uv), dy = dFdy(uv);
        vec2 p = uv * 1024.0 - .5;
        vec2 width = clamp((abs(dx)+abs(dy))*1024.0, vec2(.001), vec2(1.0));
        vec2 f = clamp((fract(p)-.5)/width+.5, 0.0, 1.0);
        vec2 sampleUV = (floor(p)+.5+f)/1024.0;
        texel = textureLod(atlas,vec3(sampleUV,float(layer)),0.);
    } else {
        texel = textureLod(atlas,vec3(uv,float(layer)),0.);
    }
    if(texel.a < 0.5 && isWater == 0) discard;
    if (canvasGain < 1.0)
        texel.rgb = mix(vec3(dot(texel.rgb, vec3(.2126,.7152,.0722))), texel.rgb, .70) * canvasGain;
    if (snowCover && isWater == 0 && shadowReceiver == 1) {
        vec3 up = cross(u_water[1].xyz,u_water[0].xyz);
        float slope = abs(dot(surfaceNormalToEye(),up));
        float luminance = dot(texel.rgb,vec3(.2126,.7152,.0722));
        // The retail street stays dark. Snow collects on roofs and sills;
        // the painted road, shop windows and vertical brick keep their detail.
        float cover = smoothstep(.60,.92,slope) * snowRetention;
        texel.rgb = mix(texel.rgb,vec3(.85,.88,.91) * (.76+.24*luminance),cover);
    }
    if (leafTint != 0) texel.rgb = treeLeafColour(texel.rgb, leafTint);
    colour = isWater != 0 ? shadeWater(texel.rgb) : vec4(texel.rgb*light,1.0);
#ifdef BLENDED_OPEN_WATER
    if (isWater != 2) colour.a = 1.0;
#else
    if (isWater == 2) {
        // Reconstruct the distant reflected haze in the surface colour. The authored
        // panorama still covers the ocean beyond the last geometry.
        if (colour.a < 1.) {
            vec3 dir = normalize(v_eyeMetres.xyz);
            vec2 horizontal = vec2(dot(dir,u_water[0].xyz),dot(dir,u_water[1].xyz));
            float rise = clamp(dot(dir,cross(u_water[1].xyz,u_water[0].xyz)),0.,1.);
            float azimuth = atan(horizontal.y,horizontal.x+1.e-8)/6.2831853;
            vec3 sky = textureLod(u_paintSky,vec2(azimuth,rise),0.).rgb;
            sky *= vec3(u_air[5].w,u_air[6].w,u_air[7].w);
            colour.rgb = mix(shadeReflectedHorizon(sky),colour.rgb,colour.a);
        }
    }
    colour.a = 1.0;
#endif
    if (facadeOpacity > 0.) colour.a *= facadeOpacity;
    if (facadeOpacity == 0. && aerial.a > .92 &&
        worldThreshold(v_eyeMetres.xyz) < smoothstep(.92,.999,aerial.a)) discard;
    if (isWater != 0) {
        colour.rgb += cityLighting(texel.rgb);
#ifndef QUEST_BENCHMARK_NO_HAZE
        if (isWater == 1) colour.rgb = colour.rgb*(1.-aerial.a) + aerial.rgb;
#endif
        return;
    }
    float shadow = shadowReceiver >= 0 ? sunVisibility(shadowReceiver != 0,0) : 1.;
    colour.rgb = outdoorLight(colour.rgb,shadow) + cityLighting(texel.rgb);
    if (canvasGain > 1.5 && u_air[0].w > 0.) {
        // Only named casino signs emit. The coarsest mip supplies a small
        // halo around the coloured tubes, clipped to their own facade.
        vec3 blur = textureLod(atlas,vec3(uv,float(layer)),2.).rgb;
        float peak = max(texel.r,max(texel.g,texel.b));
        float glow = max(blur.r,max(blur.g,blur.b));
        colour.rgb += u_air[0].w * (.43*texel.rgb*smoothstep(.45,.88,peak)
                                    + .17*blur*smoothstep(.22,.7,glow));
    }
#ifndef QUEST_BENCHMARK_NO_HAZE
    colour.rgb = colour.rgb*(1.-aerial.a) + aerial.rgb;
#endif
})";

GLuint compile(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char message[512]{};
        glGetShaderInfoLog(shader, sizeof(message), nullptr, message);
        PortLog(PortLogLevel::error, "REDRIVER2-VR", "City shader: %s", message);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint linkProgram(const char* vertex, const char* fragment) {
    GLuint vs = compile(GL_VERTEX_SHADER, vertex), fs = compile(GL_FRAGMENT_SHADER, fragment);
    GLuint linked = 0;
    if (vs && fs) {
        linked = glCreateProgram();
        glAttachShader(linked, vs);
        glAttachShader(linked, fs);
        glLinkProgram(linked);
        GLint ok;
        glGetProgramiv(linked, GL_LINK_STATUS, &ok);
        if (!ok) {
            char message[512]{};
            glGetProgramInfoLog(linked, sizeof(message), nullptr, message);
            PortLog(PortLogLevel::error, "REDRIVER2-VR", "City program: %s", message);
            glDeleteProgram(linked);
            linked = 0;
        }
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return linked;
}

void bindAtlasAttributes(GLsizei stride) {
    // AtlasVertex is also the first member of the streamed facade format.
    glVertexAttribPointer(0,3,GL_SHORT,GL_FALSE,stride,nullptr);
    glVertexAttribPointer(1,2,GL_UNSIGNED_SHORT,GL_FALSE,stride,(void*)offsetof(AtlasVertex,u));
    glVertexAttribPointer(2,1,GL_UNSIGNED_BYTE,GL_FALSE,stride,(void*)offsetof(AtlasVertex,shade));
    glVertexAttribPointer(4,1,GL_UNSIGNED_BYTE,GL_FALSE,stride,(void*)offsetof(AtlasVertex,layer));
    glVertexAttribPointer(6,1,GL_UNSIGNED_BYTE,GL_FALSE,stride,(void*)offsetof(AtlasVertex,wireWeight));
    glVertexAttribPointer(7,3,GL_BYTE,GL_FALSE,stride,(void*)offsetof(AtlasVertex,roadEdgeX));
    for (GLuint i : {0u,1u,2u,4u,6u,7u}) glEnableVertexAttribArray(i);
}

void bindInstances(size_t offset, GLsizei stride = sizeof(CityInstance)) {
    glVertexAttribPointer(3,4,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(offset));
    glVertexAttribIPointer(8,1,GL_UNSIGNED_INT,stride,
                           reinterpret_cast<void*>(offset+offsetof(CityInstance,group)));
}

void setPlacementLayout(size_t offset, GLsizei stride, GLuint divisor) {
    bindInstances(offset,stride);
    for (GLuint i : {3u,8u}) {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i,divisor);
    }
}

// One combined triangle list can submit all materials and placements in a
// multi-mesh building, in their original order, for both its depth and colour.
void stageFadingFacades(const CityMesh* meshes, const CityFacadeBatch& fading) {
    facadeVertices.clear();
    facadeSpans.clear();
    size_t first = 0;
    for (const size_t end : fading.groupEnds) {
        const size_t remaining = maxFacadeVertices - facadeVertices.size();
        size_t count = 0;
        bool mixed = false;
        if (end > first+1 && remaining) {
            const int initialMesh = fading.sections[first].mesh;
            for (size_t i = first; i < end; ++i) {
                const int model = fading.sections[i].mesh;
                const size_t n = meshes[model].count;
                if (n > remaining-count) { count = 0; break; }
                count += n;
                mixed |= model != initialMesh;
            }
        }
        FacadeSpan span{GLint(facadeVertices.size()),0};
        if (mixed && count) {
            span.count = GLsizei(count);
            for (size_t i = first; i < end; ++i) {
                const auto& section = fading.sections[i];
                const auto& mesh = meshes[section.mesh];
                for (int k = 0; k < mesh.count; ++k)
                    facadeVertices.push_back({atlasVertices[mesh.first+k],section.placement});
            }
        }
        facadeSpans.push_back(span);
        first = end;
    }
    if (!facadeVertices.empty()) {
        glBindBuffer(GL_ARRAY_BUFFER,facadeBuffer);
        glBufferData(GL_ARRAY_BUFFER,facadeVertices.size()*sizeof(FacadeVertex),facadeVertices.data(),GL_STREAM_DRAW);
    }
}

// Each city pass shares the eye framebuffer and depth buffer with PsyCross.
GLuint silhouetteProgram, silhouetteVao, silhouetteBuffer;
GLint silhouetteLens, silhouetteDepth;
bool silhouetteUnavailable;

struct CityEyeState {
    GLint oldProgram, oldVAO, oldBuffer, cullMode;
    GLboolean depth, blend, stencil, scissor, cull;

    CityEyeState(GLuint shader = program, GLuint array = vao) {
        glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVAO);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldBuffer);
        glGetIntegerv(GL_CULL_FACE_MODE, &cullMode);
        depth = glIsEnabled(GL_DEPTH_TEST);
        blend = glIsEnabled(GL_BLEND);
        stencil = glIsEnabled(GL_STENCIL_TEST);
        scissor = glIsEnabled(GL_SCISSOR_TEST);
        cull = glIsEnabled(GL_CULL_FACE);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_FRONT); // Original screen-space winding has Y down.
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_SCISSOR_TEST);
        glUseProgram(shader);
        glBindVertexArray(array);
    }

    ~CityEyeState() {
        glBindVertexArray(oldVAO);
        glBindBuffer(GL_ARRAY_BUFFER, oldBuffer);
        glUseProgram(oldProgram);
        glCullFace(cullMode);
        if (cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        if (depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
        if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        if (stencil) glEnable(GL_STENCIL_TEST);
        if (scissor) glEnable(GL_SCISSOR_TEST);
    }
};

void setMatrix(GLint uniform, const MATRIX& matrix) {
    float values[9];
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row)
            values[3 * col + row] = matrix.m[row][col] / 4096.f;
    glUniformMatrix3fv(uniform, 1, GL_FALSE, values);
}
} // namespace

bool QuestPrepareCabinSilhouette() {
    if (silhouetteProgram || silhouetteUnavailable) return silhouetteProgram != 0;
    silhouetteProgram = linkProgram(R"(#version 300 es
layout(location=0) in vec3 eye;
layout(location=1) in float grey;
uniform vec4 lens;
uniform vec2 depth;
flat out lowp float shade;
void main() {
    gl_Position = vec4(eye.xy*lens.xy + eye.z*lens.zw, depth.x*eye.z-depth.y, eye.z);
    shade = grey;
})", R"(#version 300 es
precision mediump float;
flat in lowp float shade;
out vec4 colour;
void main() { colour = vec4(vec3(shade),1.); }
)");
    if (!silhouetteProgram) {
        silhouetteUnavailable = true;
        return false;
    }
    silhouetteLens = glGetUniformLocation(silhouetteProgram, "lens");
    silhouetteDepth = glGetUniformLocation(silhouetteProgram, "depth");
    GLint oldVao, oldBuffer;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldBuffer);
    glGenVertexArrays(1, &silhouetteVao);
    glBindVertexArray(silhouetteVao);
    glGenBuffers(1, &silhouetteBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, silhouetteBuffer);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(CabinFillVertex), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(CabinFillVertex),
                          reinterpret_cast<void*>(offsetof(CabinFillVertex, shade)));
    glBindVertexArray(oldVao);
    glBindBuffer(GL_ARRAY_BUFFER, oldBuffer);
    return true;
}

void QuestDrawCabinSilhouette(const std::vector<CabinFillVertex>& vertices) {
    if (vertices.empty()) return;
    CityEyeState state(silhouetteProgram, silhouetteVao);
    GLint depthFunc;
    GLboolean depthWrite;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    const auto f = GetPresentationLightView();
    const auto d = sceneDepth(1.f);
    glUniform4f(silhouetteLens, 2.f/(f.right-f.left), -2.f/(f.up-f.down),
                -(f.right+f.left)/(f.right-f.left), -(f.up+f.down)/(f.up-f.down));
    glUniform2f(silhouetteDepth, d.slope, d.offset);
    glBindBuffer(GL_ARRAY_BUFFER, silhouetteBuffer);
    glBufferData(GL_ARRAY_BUFFER, vertices.size()*sizeof(CabinFillVertex), vertices.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(vertices.size()));
    glDepthMask(depthWrite);
    glDepthFunc(depthFunc);
}

void QuestDrawWindscreen(const std::vector<Windscreen::Vertex>& vertices) {
    if (vertices.empty() || glassUnavailable) return;
    if (!glassProgram) {
        glassProgram = linkProgram(R"(#version 300 es
layout(location=0) in vec3 eye;
layout(location=1) in vec2 shape;
uniform vec4 lens;
uniform vec2 depth;
out mediump vec2 uv;
void main() {
    gl_Position=vec4(eye.xy*lens.xy+eye.z*lens.zw,depth.x*eye.z-depth.y,eye.z);
    uv=shape;
})", R"(#version 300 es
precision mediump float;
in vec2 uv;
uniform float light;
out vec4 colour;
void main() {
    vec2 p=vec2(uv.x*(1.+.16*uv.y),uv.y);
    float r=length(p);
    float cover=1.-smoothstep(.86-min(fwidth(r),.6),1.,r);
    float glint=1.-smoothstep(.06,.64,length(p-vec2(-.30,.44)));
    float rim=smoothstep(.53,.92,r)*(.5-.45*p.y);
    vec3 tint=mix(vec3(.09,.13,.17),vec3(.84,.91,.98)*light,clamp(glint+rim,0.,1.));
    colour=vec4(tint,cover*(.14+.48*glint+.44*rim));
})");
        if (!glassProgram) { glassUnavailable=true; return; }
        glassLens=glGetUniformLocation(glassProgram,"lens");
        glassDepth=glGetUniformLocation(glassProgram,"depth");
        glassLight=glGetUniformLocation(glassProgram,"light");
        glGenVertexArrays(1,&glassVao);
        glGenBuffers(1,&glassBuffer);
        CityEyeState state(glassProgram,glassVao);
        glBindBuffer(GL_ARRAY_BUFFER,glassBuffer);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(Windscreen::Vertex),nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,sizeof(Windscreen::Vertex),
                              reinterpret_cast<void*>(offsetof(Windscreen::Vertex,shape)));
    }
    CityEyeState state(glassProgram,glassVao);
    GLint func,src,dst,srcAlpha,dstAlpha,eq,eqAlpha;
    GLboolean write;
    glGetBooleanv(GL_DEPTH_WRITEMASK,&write);
    glGetIntegerv(GL_DEPTH_FUNC,&func);
    glGetIntegerv(GL_BLEND_SRC_RGB,&src); glGetIntegerv(GL_BLEND_DST_RGB,&dst);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&srcAlpha); glGetIntegerv(GL_BLEND_DST_ALPHA,&dstAlpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&eq); glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&eqAlpha);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    const auto f=GetPresentationLightView();
    const auto d=sceneDepth(1.f);
    glUniform4f(glassLens,2.f/(f.right-f.left),-2.f/(f.up-f.down),
                -(f.right+f.left)/(f.right-f.left),-(f.up+f.down)/(f.up-f.down));
    glUniform2f(glassDepth,d.slope,d.offset);
    glUniform1f(glassLight,gTimeOfDay==TIME_NIGHT ? .50f : 1.f);
    glBindBuffer(GL_ARRAY_BUFFER,glassBuffer);
    glBufferData(GL_ARRAY_BUFFER,vertices.size()*sizeof(Windscreen::Vertex),vertices.data(),GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES,0,GLsizei(vertices.size()));
    glDepthMask(write);
    glDepthFunc(func);
    glBlendEquationSeparate(eq,eqAlpha);
    glBlendFuncSeparate(src,dst,srcAlpha,dstAlpha);
}

void QuestReleaseCityGPU() {
    DiscTextures::release();
    irradiance.release();
    glDeleteVertexArrays(1,&glassVao);
    glDeleteBuffers(1,&glassBuffer);
    if (glassProgram) glDeleteProgram(glassProgram);
    glassProgram=glassVao=glassBuffer=0;
    glassUnavailable=false;
    glDeleteVertexArrays(1, &silhouetteVao);
    glDeleteBuffers(1, &silhouetteBuffer);
    if (silhouetteProgram) glDeleteProgram(silhouetteProgram);
    silhouetteProgram = silhouetteVao = silhouetteBuffer = 0;
    silhouetteUnavailable = false;
    glDeleteVertexArrays(1, &facadeVao);
    glDeleteBuffers(1, &facadeBuffer);
    facadeVao = facadeBuffer = 0;
    std::vector<AtlasVertex>().swap(atlasVertices);
    std::vector<FacadeVertex>().swap(facadeVertices);
    std::vector<FacadeSpan>().swap(facadeSpans);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &geometry);
    glDeleteBuffers(1, &instances);
    glDeleteBuffers(1, &waterGeometry);
    glDeleteTextures(1, &atlas);
    if (beamProgram) glDeleteProgram(beamProgram);
    beamProgram = 0;
    for (auto& material : materialsByLight) {
        if (material.id) glDeleteProgram(material.id);
        material = {};
    }
    if (shadowProgram) glDeleteProgram(shadowProgram);
    glDeleteFramebuffers(shadowLayers, shadowFbo);
    glDeleteTextures(1, &carOwners);
    glDeleteTextures(1, &farGroups);
    farGroups = 0;
    glDeleteVertexArrays(1, &carVao);
    glDeleteBuffers(1, &carBuffer);
    glDeleteTextures(1, &shadowDepth);
    std::fill_n(shadowFbo, shadowLayers, 0);
    shadowProgram = carOwners = shadowDepth = carVao = carBuffer = 0;
    ceilingsReady = false;
    program = vao = geometry = instances = waterGeometry = atlas = 0;
    visible.clear();
}

bool QuestUploadCity(const std::vector<CityVertex>& vertices, const std::array<const char*, 128>& areaPages) {
    if (vertices.empty())
        return false;
    const auto effect = QuestBenchmarkSelectedEffect();
    std::string eyeVertex(vertexSource);
    const std::string marker = "ATMOSPHERE_DISTANCE";
    std::string distanceShader(questAtmosphereDistance);
    // Keep the distance-based coverage for non-building cutouts in both runs.
    if (QuestBenchmarkOmitsHaze(effect))
        distanceShader += "\n#define horizonColour(ray) vec3(0.0)\n";
    eyeVertex.replace(eyeVertex.find(marker),marker.size(),distanceShader);
    const std::string overrides = QuestBenchmarkFragmentOverrides(effect);
    const std::string tail = questWaterFragment + std::string(QuestBenchmarkWaterOverrides(effect)) + fragmentMain;
    for (int kind=0; kind<int(materialsByLight.size()); ++kind) {
        if (kind == int(QuestMaterialLight::unlitEffects) || kind == int(QuestMaterialLight::sky)) continue;
        std::string fragment(fragmentSource);
        if (kind == diffusePass) fragment += "\n#define DIFFUSE_PASS\n";
        else if (kind == resolvePass) fragment += "\n#define RESOLVE_CITY_LIGHT\n#define QUEST_NO_LOCAL_LIGHTS\n";
        else fragment += questMaterialDefines[kind];
        fragment += std::string(questAtmosphereDistance) + questAtmosphereFragment + questLightFragment + overrides;
        if (effect == QuestBenchmarkEffect::BlendedWater) fragment += "\n#define BLENDED_OPEN_WATER\n";
        fragment += kind == diffusePass ? diffuseFragment : tail;
        materialsByLight[kind].id = linkProgram(eyeVertex.c_str(),fragment.c_str());
        if (kind == int(QuestMaterialLight::mixed) && !materialsByLight[kind].id) return false;
    }
    program = materialsByLight[int(QuestMaterialLight::mixed)].id;
    std::string casterVertex(eyeVertex);
    casterVertex.insert(casterVertex.find('\n') + 1, "#define SUN_SHADOW_PASS\n");
    // Foliage, fences and perforated facades use the same cutouts as the eye pass.
    shadowProgram = linkProgram(casterVertex.c_str(), R"(#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2DArray atlas;
in vec2 uv;
flat in int layer;
uniform bool solidCar, peelCars;
uniform highp usampler2D carOwners;
flat in highp uint casterOwner;
flat in float casterCoverage;
layout(location=0) out highp uint owner;
void main() {
    if (solidCar) {
        if (casterCoverage < 1. && fract(52.9829189*fract(dot(floor(gl_FragCoord.xy),
            vec2(.06711056,.00583715)))) >= casterCoverage) discard;
        if (peelCars && texelFetch(carOwners, ivec2(gl_FragCoord.xy), 0).r == casterOwner) discard;
    } else if (layer >= 0 && textureLod(atlas,vec3(uv,float(layer)),0.).a < .5) discard;
    owner = casterOwner;
})");

    GLint oldProgram, oldVAO, oldBuffer, oldTexture;
    glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldBuffer);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldTexture);
    float axes[64][2];
    for (int i = 0; i < 64; i++) {
        axes[i][0] = matrixtable[i].m[0][0] / 4096.f;
        axes[i][1] = matrixtable[i].m[0][2] / 4096.f;
    }
    for (auto& material : materialsByLight) {
        if (!material.id) continue;
        glUseProgram(material.id);
        material.rotation = glGetUniformLocation(material.id, "rotation");
        material.billboard = glGetUniformLocation(material.id, "billboard");
        material.camera = glGetUniformLocation(material.id, "camera");
        material.projection = glGetUniformLocation(material.id, "projection");
        material.sceneDepthLoc = glGetUniformLocation(material.id, "sceneDepth");
        material.bridgePoses = glGetUniformLocation(material.id, "bridgePoses");
        const GLint yawTable = glGetUniformLocation(material.id, "yawTable");
        material.wind = glGetUniformLocation(material.id, "wind");
        material.shades = glGetUniformLocation(material.id, "shades");
        glUniform2fv(yawTable, 64, axes[0]);
        glUniform4fv(glGetUniformLocation(material.id, "treeShapes"), CityTrees::shapes.size(), &CityTrees::shapes[0].height);
        QuestSetWaterSampler(material.id);
        SkyReflection::bind(material.id);
        glUniform1i(glGetUniformLocation(material.id, "atlas"), 2);
        glUniform1i(glGetUniformLocation(material.id, "u_sunDepth"), 3);
        glUniform1i(glGetUniformLocation(material.id, "u_carOwners"), 6);
        glUniform1i(glGetUniformLocation(material.id, "u_farGroups"), 7);
        material.atmosphereLoc = glGetUniformLocation(material.id, "u_air[0]");
        material.sunTransform = glGetUniformLocation(material.id, "u_eyeToSun[0]");
        material.snowCover = glGetUniformLocation(material.id, "snowCover");
        material.sharpGround = glGetUniformLocation(material.id, "sharpGround");
        material.waterParams = glGetUniformLocation(material.id, "u_water[0]");
        material.lampUniforms = QuestLocateLampUniforms(material.id);
        glUniform1i(glGetUniformLocation(material.id,"diffuseLight"),IrradianceTarget::lightUnit);
        glUniform1i(glGetUniformLocation(material.id,"diffuseSurface"),IrradianceTarget::normalUnit);
        material.screenLightScale = glGetUniformLocation(material.id,"screenLightScale");
        material.lightData = glGetUniformLocation(material.id, "u_lights");
        material.lightTiles = glGetUniformLocation(material.id, "u_tiles");
        material.lightBounds = glGetUniformLocation(material.id, "u_lightBounds");
        material.tileScale = glGetUniformLocation(material.id, "u_tileScale");
    }
    glUseProgram(program);
    if (shadowProgram) {
        glUseProgram(shadowProgram);
        glUniform2fv(glGetUniformLocation(shadowProgram, "yawTable"),64,axes[0]);
        glUniform4fv(glGetUniformLocation(shadowProgram, "treeShapes"), CityTrees::shapes.size(), &CityTrees::shapes[0].height);
        glUniform1i(glGetUniformLocation(shadowProgram, "atlas"),2);
        shadowCamera = glGetUniformLocation(shadowProgram, "camera");
        shadowScale = glGetUniformLocation(shadowProgram, "sunProjection");
        shadowWind = glGetUniformLocation(shadowProgram, "wind");
        solidCar = glGetUniformLocation(shadowProgram, "solidCar");
        peelCars = glGetUniformLocation(shadowProgram, "peelCars");
        glUniform1i(glGetUniformLocation(shadowProgram, "carOwners"), 6);
        glGenTextures(1, &carOwners);
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, carOwners);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8UI, questShadowSize, questShadowSize);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glGenTextures(1, &farGroups);
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, farGroups);
        glTexStorage2D(GL_TEXTURE_2D,1,GL_R32UI,questShadowSize,questShadowSize);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glGenTextures(1, &shadowDepth);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D_ARRAY, shadowDepth);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_DEPTH_COMPONENT24, questShadowSize, questShadowSize, shadowLayers);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        GLint drawFbo;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
        glGenFramebuffers(shadowLayers, shadowFbo);
        for (int layer = 0; layer < shadowLayers; ++layer) {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, shadowFbo[layer]);
            glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, shadowDepth, 0, layer);
            GLenum colour = GL_NONE;
            if (layer == 3 || layer == 2) {
                colour = GL_COLOR_ATTACHMENT0;
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, colour, GL_TEXTURE_2D, layer == 2 ? farGroups : carOwners, 0);
            }
            glDrawBuffers(1, &colour);
            if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                PortLog(PortLogLevel::error, "REDRIVER2-VR", "Sun shadow framebuffer incomplete");
                glDeleteFramebuffers(shadowLayers, shadowFbo);
                std::fill_n(shadowFbo, shadowLayers, 0);
                break;
            }
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFbo);
        glGenVertexArrays(1, &carVao);
        glBindVertexArray(carVao);
        glGenBuffers(1, &carBuffer);
        glBindBuffer(GL_ARRAY_BUFFER, carBuffer);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ShadowPoint), nullptr);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, sizeof(ShadowPoint), reinterpret_cast<void*>(3*sizeof(float)));
        glEnableVertexAttribArray(1);
        glUseProgram(program);
    }
    beamProgram = linkProgram(questBeamVertex, questBeamFragment);
    if (beamProgram) {
        glUseProgram(beamProgram);
        beamWall = glGetUniformLocation(beamProgram, "wall");
        beamSource = glGetUniformLocation(beamProgram, "source");
        beamEnd = glGetUniformLocation(beamProgram, "endAndRadius");
        beamProjection = glGetUniformLocation(beamProgram, "projection");
        beamDepth = glGetUniformLocation(beamProgram, "sceneDepth");
        beamStrength = glGetUniformLocation(beamProgram, "strength");
        glUniform1f(glGetUniformLocation(beamProgram, "slices"), questBeamSlices);
        glUseProgram(program);
    }
    QuestUploadStreetLamps();

    // A material is a rectangle on a PSX page plus its own 16-colour palette.
    // Expand each used rectangle once; the GPU can then filter it in one fetch.
    std::vector<MaterialRect> materials(128 * TEXTURE_PALETTES_PER_PAGE);
    for (const auto& v : vertices) {
        if (v.page == cityUntextured) continue;
        auto& m = materials[v.page * TEXTURE_PALETTES_PER_PAGE + v.palette];
        m.x = std::min(m.x, int(v.u));
        m.right = std::max(m.right, int(v.u));
        m.y = std::min(m.y, int(v.v));
        m.bottom = std::max(m.bottom, int(v.v));
    }
    int x = 0, y = 0, rowHeight = 0, layer = 0;
    auto aligned = [](int size) { return (size + gutter - 1) & ~(gutter - 1); };
    for (auto& m : materials) {
        if (m.right < 0)
            continue;
        const int w = aligned(m.right - m.x + 1 + 2 * gutter), h = aligned(m.bottom - m.y + 1 + 2 * gutter);
        if (x + w > atlasSize) {
            x = 0;
            y += rowHeight;
            rowHeight = 0;
        }
        if (y + h > atlasSize) {
            x = y = rowHeight = 0;
            ++layer;
        }
        m.destX = x + gutter;
        m.destY = y + gutter;
        m.layer = layer;
        x += w;
        rowHeight = std::max(rowHeight, h);
    }
    glActiveTexture(GL_TEXTURE2);
    glGenTextures(1, &atlas);
    glBindTexture(GL_TEXTURE_2D_ARRAY, atlas);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 3, GL_RGBA8, atlasSize, atlasSize, layer + 1);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 2);
    std::vector<uint8_t> packed(256 * 128);
    std::vector<uint32_t> pixels;
    for (int page = 0; page < 128; page++) {
        const auto first = materials.begin() + page * TEXTURE_PALETTES_PER_PAGE;
        if (std::none_of(first, first + TEXTURE_PALETTES_PER_PAGE, [](const MaterialRect& m) { return m.right >= 0; }))
            continue;
        unsigned short cluts[TEXTURE_PALETTES_PER_PAGE][16]{};
        const char* area = areaPages[page];
        const bool resident = tpageloaded[page] || (nperms && tpageslots[0] == page);
        if (area && !(gContentOverride && resident)) {
            int count;
            memcpy(&count, area, 4);
            if (count < 0 || count > (CDSECTOR_SIZE - 4) / 32)
                continue;
            memcpy(cluts, area + 4, count * 32);
            memcpy(packed.data(), area + CDSECTOR_SIZE, packed.size());
        } else if (resident && page < tpage_amount) {
            const auto tp = texture_pages[page];
            RECT16 rect{short((tp & 15) * 64), short((tp & 16) * 16), 64, 256};
            StoreImage(&rect, reinterpret_cast<u_long*>(packed.data()));
            for (int i = 0; i < TEXTURE_PALETTES_PER_PAGE; i++) {
                if (first[i].right < 0) continue;
                const auto id = texture_cluts[page][i];
                RECT16 clut{short((id & 63) * 16), short(id >> 6), 16, 1};
                StoreImage(&clut, reinterpret_cast<u_long*>(cluts[i]));
            }
        } else
            continue;
        for (int i = 0; i < TEXTURE_PALETTES_PER_PAGE; i++) {
            const auto& m = first[i];
            if (m.right < 0)
                continue;
            const int w = aligned(m.right - m.x + 1 + 2 * gutter), h = aligned(m.bottom - m.y + 1 + 2 * gutter);
            pixels.resize(w * h);
            for (int py = 0; py < h; py++)
                for (int px = 0; px < w; px++) {
                    const int u = std::clamp(m.x + px - gutter, m.x, m.right),
                              v = std::clamp(m.y + py - gutter, m.y, m.bottom);
                    const unsigned c = cluts[i][(packed[v * 128 + u / 2] >> ((u & 1) * 4)) & 15];
                    pixels[py * w + px] =
                        ((c & 31) << 3) | ((c & 0x3e0) << 6) | ((c & 0x7c00) << 9) | (c ? 0xff000000u : 0);
                }
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, m.destX - gutter, m.destY - gutter, m.layer, w, h, 1, GL_RGBA,
                            GL_UNSIGNED_BYTE, pixels.data());
        }
    }
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glActiveTexture(oldTexture);

    bool neon[128][TEXTURE_PALETTES_PER_PAGE]{};
    if (GameLevel == 2) for (const char* name : {"MBAYSN","MBAYENT","MONTENT1"}) {
        int page, palette;
        if (GetTEXINFName(const_cast<char*>(name),&page,&palette) && unsigned(page)<128 && unsigned(palette)<TEXTURE_PALETTES_PER_PAGE)
            neon[page][palette] = true;
    }
    atlasVertices.clear();
    atlasVertices.reserve(vertices.size());
    for (const auto& v : vertices) {
        if (v.page == cityUntextured) {
            atlasVertices.push_back({v.x, v.y, v.z, v.u, v.v, v.palette, v.shade, 0, v.roadEdgeX, v.roadEdgeZ, v.roadEdgeY});
            continue;
        }
        const auto& m = materials[v.page * TEXTURE_PALETTES_PER_PAGE + v.palette];
        atlasVertices.push_back({v.x, v.y, v.z, (unsigned short)(m.destX + v.u - m.x), (unsigned short)(m.destY + v.v - m.y),
                          uint8_t(m.layer | (neon[v.page][v.palette] ? 128 : 0)), v.shade, v.wireWeight, v.roadEdgeX, v.roadEdgeZ, v.roadEdgeY});
    }
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &geometry);
    glBindBuffer(GL_ARRAY_BUFFER, geometry);
    glBufferData(GL_ARRAY_BUFFER, atlasVertices.size() * sizeof(AtlasVertex), atlasVertices.data(), GL_STATIC_DRAW);
    bindAtlasAttributes(sizeof(AtlasVertex));
    glGenBuffers(1, &instances);
    glBindBuffer(GL_ARRAY_BUFFER, instances);
    setPlacementLayout(0,sizeof(CityInstance),1);
    glGenBuffers(1, &waterGeometry);
    glBindBuffer(GL_ARRAY_BUFFER, waterGeometry);
    glVertexAttribPointer(5, 4, GL_SHORT, GL_FALSE, 0, nullptr);
    glVertexAttribDivisor(5, 1);

    facadeVertices.reserve(maxFacadeVertices);
    glGenVertexArrays(1, &facadeVao);
    glBindVertexArray(facadeVao);
    glGenBuffers(1, &facadeBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, facadeBuffer);
    bindAtlasAttributes(sizeof(FacadeVertex));
    setPlacementLayout(offsetof(FacadeVertex,placement),sizeof(FacadeVertex),0);
    glBindVertexArray(oldVAO);
    glBindBuffer(GL_ARRAY_BUFFER, oldBuffer);
    glUseProgram(oldProgram);
    return true;
}

bool QuestRenderSunShadows(const SunProjection& sun, CityMesh* meshes, int count, bool refreshBuildings,
                           const SunProjection& farSun, bool refreshFar,
                           const std::vector<ShadowPoint>& cars, const std::vector<ShadowPoint>* ceilings) {
    if (!shadowFbo[0]) return false;
    shadowProjection = sun;
    farShadowProjection = farSun;
    GLint framebuffer, viewport[4], oldProgram, oldVao, oldBuffer;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&framebuffer);
    glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM,&oldProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&oldVao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&oldBuffer);
    const bool scissor = glIsEnabled(GL_SCISSOR_TEST), cull = glIsEnabled(GL_CULL_FACE);
    const bool depth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean writeDepth;
    glGetBooleanv(GL_DEPTH_WRITEMASK,&writeDepth);
    const bool offsetEnabled = glIsEnabled(GL_POLYGON_OFFSET_FILL);
    GLfloat oldFactor, oldUnits;
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &oldFactor);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &oldUnits);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.2f, 2.f);
    glViewport(0, 0, questShadowSize, questShadowSize);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glUseProgram(shadowProgram);
    glUniform2f(shadowWind, QuestWindPhase(), QuestWindStrength());
    // Layer 3 records the first vehicle facing the sun. Peel every triangle of
    // that owner from layer 1 so a door can still receive the shadow of a car behind its roof.
    GLint activeTexture;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, 0); // The owner image is a render target during the first draw.
    if (ceilings) {
        ceilingsReady = !ceilings->empty();
        if (ceilingsReady) {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, shadowFbo[ceilingLayer]);
            glClear(GL_DEPTH_BUFFER_BIT);
            glDisable(GL_POLYGON_OFFSET_FILL);
            glUniform3f(shadowCamera, sun.x, 0.f, sun.z);
            glUniform4f(shadowScale, 0.f, 0.f, 1.f/questShadowHalfWidth, 1.f/shadowHalfHeight);
            glUniform1i(solidCar, 1);
            glUniform1i(peelCars, 0);
            glBindVertexArray(carVao);
            glBindBuffer(GL_ARRAY_BUFFER, carBuffer);
            glBufferData(GL_ARRAY_BUFFER, ceilings->size()*sizeof(ShadowPoint), ceilings->data(), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, ceilings->size());
            glEnable(GL_POLYGON_OFFSET_FILL);
        }
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, shadowFbo[3]);
    GLboolean colourMask[4];
    glGetBooleanv(GL_COLOR_WRITEMASK, colourMask);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    const GLuint clearOwner[4]{};
    glClearBufferuiv(GL_COLOR, 0, clearOwner);
    glClear(GL_DEPTH_BUFFER_BIT);
    if (!cars.empty()) {
        glUniform3f(shadowCamera, sun.x, 0.f, sun.z);
        glUniform4f(shadowScale, sun.slopeX, sun.slopeZ, 1.f/questShadowHalfWidth, 1.f/shadowHalfHeight);
        glUniform1i(solidCar, 1);
        glUniform1i(peelCars, 0);
        glBindVertexArray(carVao);
        glBindBuffer(GL_ARRAY_BUFFER, carBuffer);
        glBufferData(GL_ARRAY_BUFFER, cars.size()*sizeof(ShadowPoint), cars.data(), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, cars.size());
    }
    glBindTexture(GL_TEXTURE_2D, carOwners);
    glColorMask(colourMask[0], colourMask[1], colourMask[2], colourMask[3]);
    glActiveTexture(activeTexture);
    glUniform1i(solidCar, 0);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, instances);
    // Layer 1 receives foliage and the closest vehicle behind the first vehicle.
    for (int layer : {2, 0, 1}) {
        if ((layer == 2 && !refreshFar) || (layer == 0 && !refreshBuildings)) continue;
        const auto& projection = layer == 2 ? farSun : sun;
        const int halfWidth = layer == 2 ? FarShadowHalfWidth(GameLevel) : questShadowHalfWidth;
        glUniform3f(shadowCamera, projection.x, 0.f, projection.z);
        glUniform4f(shadowScale, sun.slopeX, sun.slopeZ, 1.f/halfWidth, 1.f/shadowHalfHeight);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, shadowFbo[layer]);
        if (layer == 2) glClearBufferuiv(GL_COLOR,0,clearOwner);
        glClear(GL_DEPTH_BUFFER_BIT);
        visible.clear();
        for (int i = 0; i < count; ++i) {
            const auto& mesh = meshes[i];
            const auto& entries = layer == 2 ? mesh.farBuildings : mesh.casters;
            if (layer == 2 || mesh.tree == (layer == 1))
                visible.insert(visible.end(), entries.begin(), entries.end());
        }
        if (visible.empty()) continue;
        glBufferData(GL_ARRAY_BUFFER, visible.size()*sizeof(CityInstance), visible.data(), GL_STREAM_DRAW);
        size_t offset = 0;
        for (int i = 0; i < count; ++i) {
            const auto& mesh = meshes[i];
            const auto& entries = layer == 2 ? mesh.farBuildings : mesh.casters;
            if ((layer != 2 && mesh.tree != (layer == 1)) || entries.empty()) continue;
            bindInstances(offset);
            glDrawArraysInstanced(GL_TRIANGLES, mesh.first, mesh.shadowCount < 0 ? mesh.count : mesh.shadowCount, entries.size());
            offset += entries.size()*sizeof(CityInstance);
        }
    }
    if (!cars.empty()) {
        glUniform1i(solidCar, 1);
        glUniform1i(peelCars, 1);
        glBindVertexArray(carVao);
        glDrawArrays(GL_TRIANGLES, 0, cars.size());
    }
    glPolygonOffset(oldFactor, oldUnits);
    if (!offsetEnabled) glDisable(GL_POLYGON_OFFSET_FILL);
    glBindVertexArray(oldVao);
    glBindBuffer(GL_ARRAY_BUFFER,oldBuffer);
    glUseProgram(oldProgram);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,framebuffer);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    glDepthMask(writeDepth);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    if (cull) glEnable(GL_CULL_FACE);
    if (!depth) glDisable(GL_DEPTH_TEST);
    return true;
}

void QuestSunShadowUniforms(QuestEyeLights& eye) {
    if (!QuestSunShadowMapActive()) return;
    const auto& sun = shadowProjection;
    eye.bounds[3] = .48f;
    constexpr float uv = .5f / questShadowHalfWidth, depth = .5f / shadowHalfHeight;
    if (ceilingsReady) {
        eye.sunCover[0] = sun.slopeX * (uv/depth);
        eye.sunCover[1] = sun.slopeZ * (uv/depth);
        eye.sunCover[2] = depth;
        eye.sunCover[3] = 48.f * uv;
    }
    for (int i = 0; i < 3; ++i) {
        const auto& r = inv_camera_matrix.m[i];
        eye.sunShadow[0][i] = (r[0] - r[1]*sun.slopeX) * (256.f / ONE) * uv;
        eye.sunShadow[1][i] = (r[2] - r[1]*sun.slopeZ) * (256.f / ONE) * uv;
        eye.sunShadow[2][i] = r[1] * (256.f / ONE) * depth;
    }
    const float dy = camera_position.vy;
    eye.sunShadow[0][3] = .5f + (camera_position.vx - sun.x - dy*sun.slopeX) * uv;
    eye.sunShadow[1][3] = .5f + (camera_position.vz - sun.z - dy*sun.slopeZ) * uv;
    eye.sunShadow[2][3] = .5f + (dy - 2.f) * depth;
    // Both cascades look along the same sun ray and share depth. Remap near UV to far UV.
    const int farHalfWidth = FarShadowHalfWidth(GameLevel);
    const float farUv = .5f / farHalfWidth;
    eye.sunShadow[3][0] = (sun.x - farShadowProjection.x)*farUv + .5f;
    eye.sunShadow[3][1] = (sun.z - farShadowProjection.z)*farUv + .5f;
    eye.sunShadow[3][2] = float(questShadowHalfWidth) / farHalfWidth;
    eye.sunShadow[3][3] = 1.f / questShadowSize;
}

void QuestRenderCityMeshes(CityMesh* meshes, int count, int waterIndex, const std::vector<std::array<short, 4>>& waterCorners,
                           const CityFacadeBatch& fading, const QuestEyeLights& lights) {
    visible.clear();
    size_t waterOffset = 0;
    for (int i = 0; i < count; i++) {
        if (i == waterIndex) waterOffset = visible.size();
        visible.insert(visible.end(), meshes[i].visible.begin(), meshes[i].visible.end());
    }
    for (const auto& section : fading.sections)
        visible.push_back(section.placement);
    if (visible.empty())
        return;
    // Select from the actual eye state: lights can switch during dawn or dusk,
    // and the debug time and graphics options can change during a ride.
    const auto& selected = materialsByLight[int(QuestMaterialLightMode(lights))];
    const auto& material = selected.id ? selected : materialsByLight[int(QuestMaterialLight::mixed)];
    program = material.id; // Fading facades reuse this eye's uniforms.
    CityEyeState state;
    if (!waterCorners.empty()) {
        glBindBuffer(GL_ARRAY_BUFFER, waterGeometry);
        glBufferData(GL_ARRAY_BUFFER, waterCorners.size() * sizeof(waterCorners[0]), waterCorners.data(), GL_STREAM_DRAW);
    }
    glBindBuffer(GL_ARRAY_BUFFER, instances);
    glBufferData(GL_ARRAY_BUFFER, visible.size() * sizeof(CityInstance), visible.data(), GL_STREAM_DRAW);
    const auto f = GetPresentationLightView();
    auto setup = [&](const CityMaterial& material,int width,int height) {
        glUseProgram(material.id);
        glViewport(0,0,width,height);
        float hinges[16][4];
        const int leaves = QuestBridgePoses(hinges);
        if (leaves)
            glUniform4fv(material.bridgePoses, leaves, hinges[0]);
        glUniform1i(material.snowCover, gWeather == WEATHER_SNOW);
        glUniform1i(material.sharpGround, g_cfg_bilinearFiltering ? 0 : (gTimeOfDay == TIME_NIGHT ? 2 : 1));
        QuestSetLampUniforms(material.lampUniforms, lights);
        glUniform4fv(material.lightBounds, 1, lights.bounds);
        glUniform4fv(material.waterParams, 6, lights.water[0]);
        glUniform4fv(material.atmosphereLoc, 13, lights.air[0]);
        glUniform4fv(material.sunTransform, 4, lights.sunShadow[0]);
        if (lights.count) {
            glUniform2f(material.tileScale,float(questLightColumns)/width,float(questLightRows)/height);
            glUniform4iv(material.lightTiles, questTileUniforms, lights.tiles[0]);
            glUniform4fv(material.lightData, 4 * lights.count, lights.lights[0].position);
        }
        setMatrix(material.rotation, inv_camera_matrix);
        setMatrix(material.billboard, face_camera);
        glUniform2f(material.wind, QuestWindPhase(), QuestWindStrength());
        glUniform3f(material.camera, camera_position.vx, camera_position.vy, camera_position.vz);
        const auto depth = sceneDepth(1.f);
        glUniform2f(material.sceneDepthLoc, depth.slope, depth.offset);
        glUniform4f(material.projection, 2.f / (f.right - f.left), -2.f / (f.up - f.down), -(f.right + f.left) / (f.right - f.left),
                    -(f.up + f.down) / (f.up - f.down));
        float rgb[15][3];
        const unsigned ambient = combointensity & 255;
        const unsigned water = (ambient * 3 / 4) | ((ambient * 2 / 3) << 8) | ((ambient / 2) << 16);
        const unsigned tile = GetMapTileColour(), foliage = GetMapSpriteColour();
        const unsigned extras[] = {GetMapSceneryColour(), tile, foliage, 0x808080, water, tile, GetMapSpriteColour(true)};
        for (int i = 0; i < 15; i++) {
            unsigned colour = i < 8 ? plotContext.planeColours[i] : extras[i - 8];
            for (int ch = 0; ch < 3; ch++)
                rgb[i][ch] = float((colour >> (ch * 8)) & 255) * (2.f / 255.f);
        }
        glUniform3fv(material.shades, 15, rgb[0]);
    };
    const auto drawWater = [&] {
        QuestGpuProfile::Scope measure(QuestGpuProfile::Pass::Water);
        const auto& mesh = meshes[waterIndex];
        if (mesh.visible.empty()) return;
        glEnable(GL_CULL_FACE);
        bindInstances(waterOffset*sizeof(CityInstance));
        glEnableVertexAttribArray(5);
        glDrawArraysInstanced(GL_TRIANGLES,mesh.first,mesh.count,mesh.visible.size());
        glDisableVertexAttribArray(5);
    };
    auto drawMeshes = [&] {
        glEnable(GL_CULL_FACE);
        size_t offset = 0;
        bool doubleSided = false;
        for (int i = 0; i < count; i++) {
            const auto& mesh = meshes[i];
            if (i == waterIndex) { offset += mesh.visible.size() * sizeof(CityInstance); continue; }
            if (mesh.visible.empty())
                continue;
            if (doubleSided != mesh.tree) {
                doubleSided = mesh.tree;
                if (doubleSided) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
            }
            bindInstances(offset);
            glDrawArraysInstanced(GL_TRIANGLES, mesh.first, mesh.count, mesh.visible.size());
            offset += mesh.visible.size() * sizeof(CityInstance);
        }
    };
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    // The cache is view-dependent and is rebuilt for each eye. Smaller mirror
    // targets and wet surfaces use the direct material path.
    const bool useDiffuse = f.width>=800 && materialsByLight[diffusePass].id && materialsByLight[resolvePass].id &&
        QuestCityLampsOn() && gWeather != WEATHER_RAIN && gWeather != WEATHER_WET &&
        QuestBenchmarkSelectedEffect() != QuestBenchmarkEffect::NoLocalLights &&
        irradiance.resize((f.width+2)/3,(f.height+2)/3);
    if (useDiffuse) {
        GLint eyeFbo;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&eyeFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,irradiance.fbo);
        const GLfloat zero[4]{}, farDepth=1.f;
        glClearBufferfv(GL_COLOR,0,zero);
        glClearBufferfv(GL_COLOR,1,zero);
        glClearBufferfv(GL_DEPTH,0,&farDepth);
        setup(materialsByLight[diffusePass],irradiance.width,irradiance.height);
        drawMeshes();
        const GLenum transient = GL_DEPTH_ATTACHMENT;
        glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER,1,&transient);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,eyeFbo);
    }
    setup(material,f.width,f.height);
    const bool blended = QuestBenchmarkSelectedEffect() == QuestBenchmarkEffect::BlendedWater;
    if (blended) {
        const auto previousBlend = GR_GetBlendMode();
        GR_SetBlendMode(BM_QUEST_WATER);
        drawWater();
        GR_SetBlendMode(previousBlend);
    }
    glDisable(GL_BLEND);
    if (useDiffuse) {
        const auto& resolved = materialsByLight[resolvePass];
        setup(resolved,f.width,f.height);
        glUniform2f(resolved.screenLightScale,1.f/f.width,1.f/f.height);
    }
    {
        QuestGpuProfile::Scope measure(QuestGpuProfile::Pass::Opaque);
        drawMeshes();
    }
    glUseProgram(material.id); // Water and fading silhouettes use the direct light calculation.
    // Depth from the shore and bridges rejects hidden opaque water fragments.
    if (!blended) drawWater();
}

void QuestBlendCityFacades(const CityMesh* meshes, const CityFacadeBatch& fading) {
    if (fading.sections.empty()) return;
    CityEyeState state;
    const auto previousBlend = GR_GetBlendMode();
    GLint depthFunc;
    GLboolean depthMask, colourMask[4];
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    glGetBooleanv(GL_COLOR_WRITEMASK, colourMask);
    stageFadingFacades(meshes,fading);
    glBindBuffer(GL_ARRAY_BUFFER, instances);
    GR_SetBlendMode(BM_QUEST_WATER); // Source alpha, with depth testing.
    glEnable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    const size_t offset = visible.size() - fading.sections.size();
    auto drawGroup = [&](size_t first, size_t end, FacadeSpan span) {
        if (span.count) {
            glDrawArrays(GL_TRIANGLES,span.first,span.count);
            return;
        }
        while (first < end) {
            const int model = fading.sections[first].mesh;
            size_t next = first + 1;
            while (next < end && fading.sections[next].mesh == model) ++next;
            bindInstances((offset + first) * sizeof(CityInstance));
            glDrawArraysInstanced(GL_TRIANGLES, meshes[model].first, meshes[model].count, next-first);
            first = next;
        }
    };
    size_t first = 0;
    bool usingStream = false;
    for (size_t group = 0; group < fading.groupEnds.size(); ++group) {
        const size_t end = fading.groupEnds[group];
        const auto span = facadeSpans[group];
        if ((span.count != 0) != usingStream) {
            usingStream = span.count != 0;
            glBindVertexArray(usingStream ? facadeVao : vao);
        }
        // Find the outer surface of this one building before blending. Otherwise
        // a recessed window, inner wall or roof could show through its facade.
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LEQUAL);
        drawGroup(first, end, span);
        glColorMask(colourMask[0], colourMask[1], colourMask[2], colourMask[3]);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_EQUAL);
        drawGroup(first, end, span);
        first = end;
    }
    glDepthMask(depthMask);
    glDepthFunc(depthFunc);
    GR_SetBlendMode(previousBlend);
}

void QuestDrawSearchlightShaft() {
    const auto* beam = QuestHelicopterSearchlight();
    if (!beam || !beamProgram) return;
    auto toEye = [](const std::array<float,3>& point) {
        const float x = point[0]-camera_position.vx, y = point[1]-camera_position.vy, z = point[2]-camera_position.vz;
        std::array<float,3> eye;
        for (int i=0; i<3; ++i) {
            const auto& m = inv_camera_matrix.m[i];
            eye[i] = (m[0]*x + m[1]*y + m[2]*z)/(ONE*256.f);
        }
        return eye;
    };
    const auto source = toEye(beam->origin), end = toEye(beam->target);
    if (source[2] < -.12f && end[2] < -questSearchlightRadius) return;

    CityEyeState state;
    GLboolean depthWrite;
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite);
    const auto previousBlend = GR_GetBlendMode();
    GR_SetBlendMode(BM_QUEST_ADD);
    glEnable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glUseProgram(beamProgram);
    glBindVertexArray(0);
    const auto f = GetPresentationLightView();
    const auto depth = sceneDepth(256.f);
    glUniform2f(beamDepth, depth.slope, depth.offset);
    glUniform4f(beamProjection, 2.f/(f.right-f.left), -2.f/(f.up-f.down),
                -(f.right+f.left)/(f.right-f.left), -(f.up+f.down)/(f.up-f.down));
    glUniform3fv(beamSource,1,source.data());
    glUniform4f(beamEnd,end[0],end[1],end[2],questSearchlightRadius);
    const auto& n = beam->wallNormal;
    auto normal = [&](int i) {
        const auto& row = inv_camera_matrix.m[i];
        return (n[0]*row[0] + n[2]*row[2])/ONE;
    };
    glUniform4f(beamWall,normal(0),normal(1),normal(2),beam->wallDistance);
    glUniform1f(beamStrength,beam->strength);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,2*questBeamRings,2*questBeamSlices);
    GR_SetBlendMode(previousBlend);
    glDepthMask(depthWrite);
}
