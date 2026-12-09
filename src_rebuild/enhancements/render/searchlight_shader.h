#pragma once

// Slice the shaft lengthwise for a side view and across its axis for an end view.
// Integrate the haze in the vertices; the pixel shader only feathers the cross-section.
constexpr int questBeamSlices = 5, questBeamRings = 7;
constexpr const char* questBeamVertex = R"(#version 300 es
precision highp float;
uniform vec3 source;
uniform vec4 endAndRadius, projection, wall;
uniform float slices, strength;
uniform vec2 sceneDepth;
out mediump vec3 crossSection;
out mediump float energy, wallClearance;
void main() {
    vec3 delta = endAndRadius.xyz-source;
    float lengthM = max(length(delta),.01);
    vec3 axis = delta/lengthM;
    vec3 lateral = axis*dot(source,axis)-source;
    if (dot(lateral,lateral)<.0001)
        lateral = cross(axis, abs(axis.x)<.9 ? vec3(1,0,0) : vec3(0,1,0));
    lateral = normalize(lateral);
    vec3 across = cross(axis,lateral);

    // All slices share one blend between side and end views. Drop the unused
    // stack before rasterization, particularly when looking up from the car.
    vec3 middle = source + .5*delta;
    float alignment = abs(dot(middle,axis))*inversesqrt(max(.001,dot(middle,middle)));
    float endView = smoothstep(.58,.86,alignment);
    bool axial = gl_InstanceID >= int(slices);
    float blend = axial ? endView : 1.-endView;
    if (blend < .002) {
        gl_Position = vec4(0.,0.,2.,1.);
        return;
    }

    const float rings[7] = float[7](0.,.035,.16,.40,.67,.90,1.);
    int row = gl_VertexID >> 1;
    float slice = (float(gl_InstanceID % int(slices))+.5)/slices;
    float t = axial ? slice : rings[row];
    float radius = mix(.12,endAndRadius.w,t);
    float flank = float(gl_VertexID & 1)*2.-1.;
    vec2 xy = axial ? vec2(flank,float(row)/3.-1.)
                    : vec2(2.*slice-1.,flank*sqrt(4.*slice*(1.-slice)));
    vec3 local = axis*(t*lengthM) + radius*(lateral*xy.x + across*xy.y);
    vec3 eye = source + local;
    float stepM = axial ? min(lengthM,16.)/max(.5,alignment)
                        : 2.*radius*inversesqrt(max(.20,1.-alignment*alignment));
    energy = strength * blend * stepM/slices * (.078/(1.+radius*.85))
           * smoothstep(0.,.025,t) * (1.-smoothstep(.90,1.,t));
    wallClearance = wall.w > 0. ? wall.w-dot(local,wall.xyz) : 1.;
    // Interpolate metric offsets so the narrow end gets the same soft edge.
    crossSection = vec3(xy*radius,radius);
    gl_Position = vec4(eye.xy*projection.xy + eye.z*projection.zw, sceneDepth.x*eye.z-sceneDepth.y, eye.z);
})";

constexpr const char* questBeamFragment = R"(#version 300 es
precision mediump float;
in vec3 crossSection;
in float energy, wallClearance;
out vec4 colour;
void main() {
    vec2 uv = crossSection.xy/crossSection.z;
    float profile = max(0.,1.-dot(uv,uv));
    float haze = energy * profile*profile * smoothstep(-.10,.10,wallClearance);
    colour = vec4(vec3(.92,.95,1.)*haze,0.);
})";
