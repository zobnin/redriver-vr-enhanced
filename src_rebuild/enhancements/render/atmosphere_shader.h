#pragma once

// u_air[0..7] is the authored panorama sampled clockwise from world +X.
// Distances use horizontal metres about the same camera that admits city groups.
constexpr char questAtmosphereDistance[] = R"glsl(
uniform highp vec4 u_air[13];
vec3 horizonColour(vec2 ray) {
    float sector = 2.0 * abs(ray.y) / max(.0001,abs(ray.x)+abs(ray.y));
    if (ray.x < 0.) sector = 4.0-sector;
    if (ray.y < 0.) sector = 8.0-sector;
    highp int i = int(sector);
    return mix(u_air[i & 7].rgb,u_air[(i+1) & 7].rgb,fract(sector));
}
float airOpacity(float distance, float rise) {
    if (u_air[12].w < 0.) return 0.;
    float far = u_air[9].w;
    float middle = smoothstep(u_air[8].w,far*.85,distance)*u_air[12].w;
    middle *= 1. - u_air[1].w*smoothstep(5.,55.,rise);
    return mix(middle,1.0,smoothstep(far*.73,far-2.,distance));
}
)glsl";

constexpr char questAtmosphereFragment[] = R"glsl(
uniform highp usampler2D u_farGroups;
vec2 airRay(vec3 eye) {
    return vec2(dot(u_water[0].xyz,eye), dot(u_water[1].xyz,eye)) + u_air[10].xy;
}
vec3 throughAir(vec3 colour, vec2 ray) {
    float d2 = dot(ray,ray);
    if (d2 <= u_air[8].w*u_air[8].w) return colour;
    return mix(colour,horizonColour(ray),airOpacity(sqrt(d2),u_air[3].w-dot(cross(u_water[1].xyz,u_water[0].xyz),v_eyeMetres.xyz)));
}
vec3 surfaceNormalToEye() {
    vec3 normal = cross(dFdx(v_eyeMetres.xyz),dFdy(v_eyeMetres.xyz));
    return faceforward(normal,v_eyeMetres.xyz,normal) * inversesqrt(max(dot(normal,normal),1.e-14));
}
// Car paint interpolates its corners' normals, so a low-polygon body is lit across
// its smoothed edges instead of triangle by triangle. Everything else is flat.
vec3 shadingNormal() {
    vec3 face = surfaceNormalToEye();
    if (dot(v_paintNormal,v_paintNormal) < 1.e-4) return face;
    vec3 normal = normalize(v_paintNormal);
    // At a silhouette the interpolated normal can turn away from the eye.
    vec3 toEye = -normalize(v_eyeMetres.xyz);
    float facing = dot(normal,toEye);
    return facing >= .05 ? normal : normalize(normal + toEye*(.05-facing));
}
uniform highp sampler2D u_paintSky;
vec3 skyInCarPaint(vec3 paint, float fade) {
    if (u_water[5].w == 0.) return paint;
    vec3 normal = shadingNormal();
    vec3 view = normalize(v_eyeMetres.xyz);
    vec3 ray = reflect(view, normal);
    float up = -dot(cross(u_water[1].xyz,u_water[0].xyz), ray);
    if (up <= 0.) return paint;
    vec2 horizontal = vec2(dot(u_water[0].xyz,ray), dot(u_water[1].xyz,ray));
    float azimuth = atan(horizontal.y, horizontal.x + 1.e-8) / 6.2831853;
    vec3 brightness = vec3(u_air[5].w, u_air[6].w, u_air[7].w);
    vec3 sky = texture(u_paintSky, vec2(azimuth, up)).rgb * brightness * u_air[12].rgb + u_air[4].w;
    float grazing = 1. - clamp(dot(-view, normal), 0., 1.);
    return mix(paint, sky, (.07 + .22*grazing*grazing)*smoothstep(0.,.08,up)*fade);
}
vec3 outdoorLight(vec3 base, float shadow) {
    if (u_air[11].w == 0.) return base*u_air[9].rgb;
    float facing = dot(shadingNormal(),u_air[11].xyz);
    float visible = u_lightBounds.w > .001 ? clamp((shadow-1.)/max(.001,u_lightBounds.w)+1.,0.,1.) : 1.;
    float direct = smoothstep(.015,.62,facing) * visible * u_air[11].w;
    return base * shadow * mix(u_air[9].rgb,u_air[8].rgb,direct);
}
float worldThreshold(vec3 eye) {
    vec3 cell = floor(2.*vec3(airRay(eye)+u_air[10].zw,
        dot(cross(u_water[1].xyz,u_water[0].xyz),eye)+u_air[2].w-u_air[3].w));
    vec3 h = fract(cell*.1031);
    h += dot(h,h.yzx+33.33);
    return fract((h.x+h.y)*h.z);
}
// A fine angular mask about the centre of the stereo pair. Both eyes evaluate the
// same ray for the same surface point, including when the headset leans or turns.
float actorThreshold(vec3 eye) {
    vec2 h = airRay(eye);
    float vertical = dot(cross(u_water[1].xyz,u_water[0].xyz),eye)-u_air[3].w;
    vec3 ray = vec3(h.x,vertical,h.y);
    vec3 a = abs(ray);
    vec2 plane = a.y > max(a.x,a.z) ? ray.xz : (a.x > a.z ? ray.zy : ray.xy);
    vec2 pixel = floor(900. * plane / max(.01,max(a.y,max(a.x,a.z))));
    return fract(52.9829189 * fract(dot(pixel,vec2(.06711056,.00583715))));
}
float facadeCoverage(highp uint group) {
    if (group == 0u) return 1.;
    vec2 centre = vec2(float(group & 4095u),float((group>>12) & 4095u));
    vec2 delta = mod(centre-u_air[10].zw+2048.,4096.)-2048.;
    float inset = u_air[9].w - 2.*(float(group>>24)-1.) - length(delta);
    return smoothstep(1.,24.,inset);
}
)glsl";
