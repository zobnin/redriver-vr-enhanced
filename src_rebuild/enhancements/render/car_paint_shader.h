#pragma once

constexpr char questCarPaintFragment[] = R"glsl(
vec3 skyInCarPaint(vec3 paint, vec3 normal, vec3 view, float fade) {
    if (u_water[5].w == 0.) return paint;
    vec3 ray = reflect(view, normal);
    float up = -dot(cross(u_water[1].xyz,u_water[0].xyz), ray);
    if (up <= 0.) return paint;
    vec2 horizontal = vec2(dot(u_water[0].xyz,ray), dot(u_water[1].xyz,ray));
    float azimuth = atan(horizontal.y, horizontal.x + 1.e-8) / 6.2831853;
    vec3 brightness = vec3(u_air[5].w, u_air[6].w, u_air[7].w);
    vec3 sky = texture(u_paintSky, vec2(azimuth, up)).rgb * brightness * u_air[12].rgb + u_air[4].w;
    float grazing = 1. - clamp(dot(-view, normal), 0., 1.);
    float reflection = u_air[11].w == 0. ? .07 + .22*grazing*grazing : .04 + .14*grazing*grazing;
    return mix(paint, sky, reflection*smoothstep(0.,.08,up)*fade);
}

vec3 carPaint(vec3 base, float shadow) {
    vec3 normal = shadingNormal();
    vec3 view = normalize(v_eyeMetres.xyz);
    if (u_air[11].w == 0.) {
        // Night packets already carry the original vertex lighting.
        if (v_paintStrength > 0.) base = skyInCarPaint(base,normal,view,v_paintStrength);
        return base*u_air[9].rgb;
    }

    // The disc textures already contain panel shading. Reserve part of the
    // daylight for the sun, leaving the rest as diffuse sky light in shade.
    float visible = directSunVisibility(shadow);
    float facing = max(0.,dot(normal,u_air[11].xyz));
    float sky = max(0.,dot(normal,cross(u_water[0].xyz,u_water[1].xyz)));
    float ambient = mix(.76,.54,u_air[11].w) + .08*sky;
    float direct = visible*u_air[11].w;
    vec3 tint = mix(u_air[14].rgb,u_air[13].rgb,smoothstep(.015,.62,facing)*direct);
    vec3 paint = base*tint*(ambient + .38*facing*direct);
    if (v_paintStrength <= 0.) return paint;

    paint = skyInCarPaint(paint,normal,view,v_paintStrength*shadow);
    float sun = u_water[3].w*visible*smoothstep(0.,.25,facing);
    if (sun <= 0.) return paint;
    vec3 halfway = u_air[11].xyz-view;
    float h = clamp(dot(normal,halfway)*inversesqrt(max(.0001,dot(halfway,halfway))),0.,1.);
    float h2 = h*h, h4 = h2*h2, h8 = h4*h4, h16 = h8*h8, h32 = h16*h16;
    float gloss = (.06*h16 + .25*h32*h32)*sun*v_paintStrength;
    // Only the remaining range can brighten. The sky and sun are already tinted.
    return paint + max(vec3(0.),1.-paint)*u_air[8].rgb*vec3(1.,.94,.82)*gloss;
}
)glsl";
