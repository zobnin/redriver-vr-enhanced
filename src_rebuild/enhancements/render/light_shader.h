#pragma once

#include "light_gpu.h"

// Tile masks and the uniform layout are shared with QuestPrepareEyeLights.
static_assert(questMaxLights == 24 && questLightColumns == 12 && questLightRows == 8 && questTileUniforms == 96);
static_assert(questDepthSlices == 4 && questSliceDepths[0] == 6 && questSliceDepths[1] == 16 && questSliceDepths[2] == 36);
static_assert(sizeof(QuestLightPacket) == 16 * sizeof(float));
constexpr char questLightFragment[] = R"glsl(
uniform highp vec4 u_lights[96];
uniform highp ivec4 u_tiles[96];
uniform highp vec2 u_tileScale;
uniform bool u_wetSurfaces;

uniform highp usampler2D lampCells;
uniform highp sampler2D lampBulbs;
uniform highp sampler2D lampField, lampGround;
uniform highp ivec4 lampGrid;
uniform highp vec4 lampWorldY;
uniform highp vec4 lampStyles[3];
#ifdef QUEST_NO_STREET_LAMPS
#define lampGrid ivec4(0)
#endif

uniform highp sampler2DArrayShadow u_sunDepth;
uniform highp usampler2D u_carOwners;
uniform highp vec4 u_eyeToSun[4];
uniform highp vec4 u_sunCover;

vec3 treeLeafColour(vec3 albedo, int tint) {
    // Some disc textures contain both fronds and bark on one polygon.
    float green = albedo.g - max(albedo.r, albedo.b);
    float leaves = smoothstep(0.0, .10 * max(.12, albedo.g), green);
    vec3 shift = tint == 1 ? vec3(1.09, .98, .88) : vec3(.90, 1.02, 1.10);
    return albedo * mix(vec3(1.0), shift, leaves);
}

float staticSunVisibility(vec2 uv, float layer, float depth, bool building, vec2 depthPerTexel) {
    if (!building) return texture(u_sunDepth, vec4(uv, layer, depth));
    float texel = u_eyeToSun[3].w;
    // A separable 1:2:1 tent over the hardware's bilinear depth comparisons.
    // Pair adjacent texels so the full filter needs only four lookups.
    vec2 f = fract(uv / texel - .5);
    vec2 left = 3.0 - 2.0*f, right = 1.0 + 2.0*f;
    vec2 lo = (2.0-f)/left - 1.0 - f, hi = f/right + 1.0 - f;
    vec2 a = uv + lo*texel, b = uv + hi*texel;
    vec2 da = lo*depthPerTexel, db = hi*depthPerTexel;
    float v00 = texture(u_sunDepth, vec4(a, layer, depth + da.x + da.y));
    float v10 = texture(u_sunDepth, vec4(b.x, a.y, layer, depth + db.x + da.y));
    float v01 = texture(u_sunDepth, vec4(a.x, b.y, layer, depth + da.x + db.y));
    float v11 = texture(u_sunDepth, vec4(b, layer, depth + db.x + db.y));
    return dot(vec2(v00*left.x + v10*right.x, v01*left.x + v11*right.x), vec2(left.y,right.y)) / 16.0;
}

float movingSunTap(highp ivec2 pixel, bool skipFirst, float depth, float texel) {
    vec2 uv = (vec2(pixel) + .5) * texel;
    float behind = texture(u_sunDepth, vec4(uv, 1.0, depth));
    if (skipFirst) return behind;
    return min(behind, texture(u_sunDepth, vec4(uv, 3.0, depth)));
}

float movingSunVisibility(vec2 uv, float depth, int receiver) {
    float behind = texture(u_sunDepth, vec4(uv, 1.0, depth));
    if (behind == 0.0) return 0.0;
    float first = texture(u_sunDepth, vec4(uv, 3.0, depth));
    if (first == 1.0) return behind;
    if (receiver == 0 && (behind == 1.0 || first == 0.0)) return first;
    // Filter the union per texel at silhouettes. Filtering owner IDs would
    // let part of a car's own shadow leak back onto its curved surfaces.
    float texel = u_eyeToSun[3].w;
    vec2 p = uv / texel - .5;
    highp ivec2 a = ivec2(floor(p)), last = textureSize(u_carOwners, 0) - 1;
    highp ivec2 lo = clamp(a, ivec2(0), last), hi = clamp(a+1, ivec2(0), last);
    highp ivec2 lr = ivec2(hi.x,lo.y), ul = ivec2(lo.x,hi.y);
    bvec4 own = bvec4(false);
    if (receiver != 0) {
        own = equal(uvec4(texelFetch(u_carOwners, lo, 0).r, texelFetch(u_carOwners, lr, 0).r,
                          texelFetch(u_carOwners, ul, 0).r, texelFetch(u_carOwners, hi, 0).r),
                    uvec4(uint(receiver)));
        if (all(own)) return behind;
        if (!any(own) && (behind == 1.0 || first == 0.0)) return first;
    }
    vec2 f = fract(p);
    return mix(mix(movingSunTap(lo, own.x, depth, texel), movingSunTap(lr, own.y, depth, texel), f.x),
               mix(movingSunTap(ul, own.z, depth, texel), movingSunTap(hi, own.w, depth, texel), f.x), f.y);
}

bool belowCeiling(vec3 sunPoint) {
    float depthScale = u_sunCover.z;
    if (depthScale == 0.0) return false;
    // Layer 4 projects the same area straight down. Undo the sun ray's slope.
    float depth = sunPoint.z + 2.0*depthScale;
    vec2 uv = sunPoint.xy + (depth-.5)*u_sunCover.xy;
    if (max(abs(uv.x-.5),abs(uv.y-.5)) >= .5) return false;
    // Test just in front of a wall so the exterior side of a portal stays outdoors.
    vec3 normal = surfaceNormalToEye();
    uv += vec2(dot(normal,u_water[0].xyz),dot(normal,u_water[1].xyz)) * u_sunCover.w;
    if (max(abs(uv.x-.5),abs(uv.y-.5)) >= .5) return false;
    float bias = 8.0*depthScale;
    if (texture(u_sunDepth,vec4(uv,4.0,depth-bias)) < .5) return true;
    // The underside can share a plane with the sunlit top. Preserve the top's shadows.
    if (texture(u_sunDepth,vec4(uv,4.0,depth+bias)) >= .5) return false;
    vec3 down = cross(u_water[1].xyz,u_water[0].xyz);
    return dot(normal,down) > .3;
}

float sunVisibility(bool movingCasters, int receiver) {
#ifdef QUEST_NO_SUN_SHADOWS
    return 1.;
#endif
    if (u_lightBounds.w == 0.0) return 1.0;
    vec4 p = vec4(v_eyeMetres.xyz, 1.0);
    vec3 q = vec3(dot(p,u_eyeToSun[0]),dot(p,u_eyeToSun[1]),dot(p,u_eyeToSun[2]));
    if (belowCeiling(q)) return 1.0 - u_lightBounds.w;
    bool building = v_eyeMetres.w > 1.5;
    vec2 depthPerTexel = vec2(0.0);
    float wallSun = 1.0;
    if (building) {
        vec3 normal = surfaceNormalToEye();
        vec3 sun = u_air[11].xyz;
        float facing = dot(normal, sun);
        // A wall parallel to the sun collapses to a line in the shadow map.
        // Fade in the depth comparison over the first few degrees of incidence.
        wallSun = smoothstep(.015,.08,facing);
        if (wallSun == 0.) return 1.0 - u_lightBounds.w;
        // Slopes of the receiver in shadow UV, from its eye-space plane.
        // Differencing projected UVs loses the sign on nearly edge-on walls.
        vec3 worldX = u_water[0].xyz, worldZ = u_water[1].xyz;
        float depthScale = dot(u_eyeToSun[2].xyz,sun) / dot(u_eyeToSun[0].xyz,worldX);
        depthPerTexel = -vec2(dot(normal,worldX),dot(normal,worldZ)) * (u_eyeToSun[3].w*depthScale/facing);
        depthPerTexel = clamp(depthPerTexel, vec2(-.001), vec2(.001));
    }
    float edge = max(abs(q.x-.5),abs(q.y-.5));
    if (v_eyeMetres.w < .99 || q.z <= 0.0 || q.z >= 1.0) return 1.0;
    float farLight = 1.0;
    if (edge > .42) {
        vec2 farUV = u_eyeToSun[3].xy + (q.xy-.5)*u_eyeToSun[3].z;
        float farEdge = max(abs(farUV.x-.5), abs(farUV.y-.5));
        if (farEdge < .5) {
            farLight = mix(staticSunVisibility(farUV, 2.0, q.z, building, depthPerTexel/u_eyeToSun[3].z),
                           1.0, smoothstep(.48,.5,farEdge));
            if (farLight < 1.) {
                highp uint group = texture(u_farGroups,farUV).r;
                farLight = mix(1.,farLight,facadeCoverage(group));
            }
        }
    }
    if (edge >= .5) return mix(1.0, farLight*wallSun, u_lightBounds.w);
    float staticLight = staticSunVisibility(q.xy, 0.0, q.z, building, depthPerTexel);
    float movingLight = movingCasters && staticLight > 0.0 ? movingSunVisibility(q.xy, q.z, receiver) : 1.0;
    float visibility = mix(min(staticLight, movingLight), farLight, smoothstep(.42,.5,edge));
    return mix(1.0, visibility*wallSun, u_lightBounds.w);
}

vec3 lightResponse(vec3 albedo, vec3 normal, vec3 L, vec3 viewDir) {
    vec3 diffuse = .13+.52*albedo;
#ifdef DIFFUSE_PASS
    return diffuse;
#endif
    if (!u_wetSurfaces && v_paintStrength <= 0. && !WATER_RECEIVER) return diffuse;
    mediump vec3 halfway = L + viewDir;
    mediump float nh = clamp(dot(normal, halfway) * inversesqrt(max(.0001,dot(halfway,halfway))), 0., 1.);
    mediump float h2 = nh*nh, h4 = h2*h2, h8 = h4*h4;
    mediump float gloss = h8*h8*(.08+.55*v_paintStrength);
    return diffuse+gloss;
}

highp ivec2 lampTexel(highp int i) { return ivec2(i & 1023, i >> 10); }

vec3 indexedLampLighting(vec3 albedo, vec3 normal, vec3 viewDir) {
    if (lampGrid.z == 0) return vec3(0.);
    // Both the city atlas and the PSX primitives supply the same eye-space metres.
    // A cell is only a lookup accelerator: it contains every bulb whose radius overlaps it.
    mat3 worldToEye = mat3(u_water[0].xyz, lampWorldY.xyz, u_water[1].xyz);
    vec3 world = v_eyeMetres.xyz * worldToEye + vec3(u_water[0].w,lampWorldY.w,u_water[1].w);
    highp ivec2 cell = ivec2(floor(world.xz/16.0)) - lampGrid.xy;
    if (any(lessThan(cell,ivec2(0))) || any(greaterThanEqual(cell,lampGrid.zw))) return vec3(0.);
    highp int i = cell.y*lampGrid.z + cell.x;
    highp uvec4 entry = texelFetch(lampCells,lampTexel(i),0);
    if (entry.x == 0u) return vec3(0.);
    vec3 worldNormal = normal * worldToEye;
    if (entry.z != 0u && entry.w == 0u && worldNormal.y < -.9998 &&
        !u_wetSurfaces && !WATER_RECEIVER && v_paintStrength == 0.) {
        int patchIndex = int(entry.z)-1;
        vec2 pixel = vec2(patchIndex%64,patchIndex/64)*17.+mod(world.xz,16.)+.5;
        vec4 irradiance = textureLod(lampGround,pixel/vec2(textureSize(lampGround,0)),0.);
        if (abs(world.y-irradiance.a) < .12) return irradiance.rgb*(.13+.52*albedo);
    }
    vec3 worldView = viewDir * worldToEye;
    vec3 sum = vec3(0.);
    do {
        vec4 bulb = texelFetch(lampBulbs,lampTexel(int(entry.x)-1),0);
        int kind = int(bulb.w)/2;
        vec4 style = lampStyles[kind];
        vec3 delta = (bulb.xyz-world)/style.w;
        float facing = dot(worldNormal,delta);
        float d2 = dot(delta,delta);
        if (d2 < 1. && facing > 0.) {
            float invDistance = inversesqrt(max(d2,.0001/(style.w*style.w)));
            float gain;
            if (d2 < .01) {
                // Immediately next to the socket its direction changes within a texel.
                float cone = smoothstep(-.12,kind==2 ? .60 : .63,-delta.y*invDistance);
                gain = cone*(1.-d2)*(1.-d2)*invDistance;
            } else {
                vec2 uv = (vec2(length(delta.xz),1.-delta.y)*64.+.5)/vec2(65.,129.);
                vec2 field = textureLod(lampField,uv,0.).rg;
                gain = kind == 2 ? field.g : field.r;
            }
            float brightness = bulb.w-float(2*kind);
            sum += style.rgb * (brightness*facing*gain) * lightResponse(albedo,worldNormal,delta*invDistance,worldView);
        }
        if (entry.y == 0u) break;
        entry = texelFetch(lampCells,lampTexel(int(entry.y)),0);
    } while (true);
    return sum;
}

vec3 localLighting(vec3 albedo) {
#ifdef QUEST_NO_LOCAL_LIGHTS
    return vec3(0.);
#endif
    if (u_lightBounds.z <= 0. && lampGrid.z == 0) return vec3(0.);
    vec3 surfaceNormal = cross(dFdx(v_eyeMetres.xyz), dFdy(v_eyeMetres.xyz));
    bool local = u_lightBounds.z > 0. && v_eyeMetres.z <= u_lightBounds.z;
    if (v_eyeMetres.w < .99) return vec3(0.);
    highp uint mask = 0u;
    if (local) {
        ivec2 tile = clamp(ivec2(gl_FragCoord.xy * u_tileScale), ivec2(0), ivec2(11,7));
        float depth = v_eyeMetres.z;
        int slice = int(depth >= 6.) + int(depth >= 16.) + int(depth >= 36.);
        int index = slice*96 + tile.y*12 + tile.x;
        mask = uint(u_tiles[index/4][index%4]);
    }
    if (lampGrid.z == 0 && mask == 0u) return vec3(0.);
    mediump vec3 normal = normalize(surfaceNormal);
    normal = faceforward(normal, v_eyeMetres.xyz, normal);
    mediump vec3 viewDir = -normalize(v_eyeMetres.xyz);
    mediump vec3 result = indexedLampLighting(albedo,normal,viewDir);
    while (mask != 0u) {
        // In ES 3.0 a single power of two has an exact float exponent.
        highp uint bit = mask & (~mask + 1u);
        int base = 4 * ((floatBitsToInt(float(bit)) >> 23) - 127);
        mask &= mask - 1u;
        vec4 source = u_lights[base];
        vec3 ray = source.xyz - v_eyeMetres.xyz;
        float dist2 = dot(ray,ray);
        float falloff = 1. - dist2*source.w;
        if (falloff <= 0.) continue;
        mediump vec3 L = ray * inversesqrt(max(.0001,dist2));
        mediump float facing = max(0.,dot(normal,L));
        if (facing <= 0.) continue;
        mediump vec4 colour = u_lights[base+1];
        mediump float intensity = falloff * falloff;
        if (colour.w > -1.) {
            mediump vec4 dir = u_lights[base+2];
            mediump float cone = clamp((dot(-L,dir.xyz)-colour.w)*dir.w, 0., 1.);
            if (cone == 0.) continue;
            intensity *= cone*cone*(3.-2.*cone);
            mediump vec4 up = u_lights[base+3];
            if (up.w > .5) {
                float elevation = dot(-L,up.xyz);
                if (elevation >= .08) continue;
                // A dipped beam puts more light down the road, feathering both edges.
                intensity *= mix(.28, 1.95, smoothstep(-.42,-.055,elevation));
                intensity *= 1. - smoothstep(-.025,.08,elevation);
                // Preserve the albedo of a wall or car in the overlap of the two beams.
                facing /= 1. + 3.7 * facing * intensity;
            } else if (up.w < 0.) {
                // The patrol light strikes this facade. Feather the cutoff just beyond its surface.
                intensity *= clamp(1. + (dot(ray,up.xyz)-up.w)*4.,0.,1.);
            }
        }
        result += colour.rgb * (lightResponse(albedo,normal,L,viewDir) * facing * intensity);
    }
    return result;
}
)glsl";
