#version 450

// The ragged outline of a distant crown in the shadow map, with gaps for the light to get through.
#include "noise.glsl"

layout(location = 0) in vec3 inPlane;
layout(location = 1) flat in vec4 inTree;

void main()
{
    float aside = mix(1.0, clamp(0.5 - 0.5 * inPlane.y, 0.02, 1.0) * 1.15, inTree.y);
    vec2  q     = vec2(inPlane.x / aside, inPlane.y * mix(1.0, 0.72, inTree.y));
    vec2  grain = inPlane.xy * vec2(2.3, 2.3 * inPlane.z) + inTree.z * 57.0;
    float lumps = (valueNoise(grain) - 0.5) + 0.6 * (valueNoise(grain * 2.4) - 0.5);
    bool  crown = 1.0 - length(q) + lumps * 0.42 > 0.0 && valueNoise(grain * 3.1 + 5.0) > 0.16;
    bool  trunk = inPlane.y < 0.0 && abs(inPlane.x) < inTree.x;
    if (!crown && !trunk)
    {
        discard;
    }
}
