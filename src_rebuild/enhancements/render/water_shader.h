#pragma once

void QuestSetWaterSampler(unsigned program);
void QuestReleaseWaterTexture();

// Use the same world-space swell on the map geometry and the open sea.
// The 32-cell texture travels two complete periods every 4096 game ticks.
constexpr char questWaterFragment[] = R"glsl(
uniform highp sampler2D u_waterWaves;
vec2 swellUV(vec2 world) {
    return vec2(dot(world,vec2(.118,.061)),dot(world,vec2(-.15,.39))) / 32.
         + vec2(0.,2.*u_water[2].w);
}
vec4 shadeWater(vec3 texel) {
    if (u_water[5].z == 0.) return vec4(texel*u_air[9].rgb, 1.);
    vec3 eye = v_eyeMetres.xyz;
    vec2 ray = vec2(dot(u_water[0].xyz,eye), dot(u_water[1].xyz,eye));
    vec2 world = ray + vec2(u_water[0].w,u_water[1].w);
    float swell = texture(u_waterWaves,swellUV(world)).r;
    vec2 fine = vec2(dot(world,vec2(.48,-.18)),dot(world,vec2(.76,2.2)) + .9*swell);
    vec2 drift = vec2(2.,-2.) * u_water[2].w;
    float grain = texture(u_waterWaves,fine/32. + drift).r;
    float slope = .57*swell + .43*grain;
    float crest = smoothstep(.61,.76,slope);
    vec3 up = cross(u_water[1].xyz,u_water[0].xyz);
    float grazing = 1.0 - clamp(abs(dot(up,eye))/max(1.0,length(eye)),0.0,1.0);
    vec3 deep = u_water[2].rgb * u_air[9].rgb;
    vec3 sky = mix(u_water[3].rgb,horizonColour(ray),.65);
    sky = max(sky,deep+vec3(.04,.05,.06));
    float reflection = .035 + .10*grazing + .16*slope + .22*crest;
    vec3 water = mix(deep,sky,reflection) * (.86 + .27*dot(texel,vec3(.3,.5,.2)));
    // Crests remain legible when the sky and the water are close in colour.
    // Unresolved waves fade to the mean colour at the horizon.
    water += (slope - .5) * (deep + vec3(.07,.09,.10)) * .72;
    float distanceOnWater = length(ray);
    float alignment = dot(ray/max(.01,distanceOnWater),u_water[4].xy);
    float glint = smoothstep(.72,.84,slope) * smoothstep(.83,.985,alignment);
    // The reflected panorama ends 28 degrees below the horizon in all four cities.
    // Fade into the body colour before its lower edge enters view.
    float panorama = smoothstep(.57,.96,grazing);
    // Beyond the visible wave detail the disc panorama continues across the lake.
    float surface = mix(.56,.74,crest) * (1.0 - smoothstep(60.0,150.0,distanceOnWater));
    float opacity = mix(1.0,surface,panorama);
    return vec4(water + u_air[8].rgb*vec3(.24,.22,.18)*glint*u_water[3].w, opacity);
}

vec3 distantWaterColour() {
    vec3 deep = u_water[2].rgb*u_air[9].rgb;
    return mix(deep,max(u_water[3].rgb,deep+vec3(.04,.05,.06)),.21);
}

vec3 shadeReflectedHorizon(vec3 skyline) {
    if (u_water[5].z == 0.) return distantWaterColour();
    vec3 down = cross(u_water[1].xyz,u_water[0].xyz);
    float angle = dot(down,normalize(v_eyeMetres.xyz));
    // Only a subdued reflection survives at grazing angles; it meets the
    // solid water colour before the lower edge of the authored sky mesh.
    vec2 ray = airRay(v_eyeMetres.xyz);
    vec3 reflected = mix(distantWaterColour(),skyline*u_air[12].rgb,.32*(1.0-smoothstep(.14,.43,angle)));
    float distance = max(.5,u_water[5].y)/max(.001,angle);
    return mix(reflected,horizonColour(ray),airOpacity(distance,0.));
}

vec3 oceanBackdrop(vec3 backdrop) {
    if (u_water[5].z == 0. || u_water[5].x <= 0.0 || u_water[5].y <= 0.0) return backdrop;
    // Project the broad swell onto the sea plane. The reflected skyline
    // already supplies the background colour and the small chop is unresolved.
    vec3 direction = normalize(v_eyeMetres.xyz);
    float down = dot(cross(u_water[1].xyz,u_water[0].xyz),direction);
    float distance = u_water[5].y / max(.001,down);
    vec2 ray = vec2(dot(u_water[0].xyz,direction),dot(u_water[1].xyz,direction));
    vec2 world = vec2(u_water[0].w,u_water[1].w) + ray * min(distance,280.);
    vec2 uv = swellUV(world);
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    if (down <= 0. || distance >= 270.) return backdrop;
    float coverage = u_water[5].x * smoothstep(.0,.015,down) * (1.-smoothstep(120.,270.,distance));
    float ripple = textureGrad(u_waterWaves,uv,dx,dy).r - .5;
    vec3 tint = u_water[2].rgb*u_air[9].rgb + vec3(.07,.09,.10);
    return backdrop + (.52 * coverage * ripple)*tint;
}
)glsl";
