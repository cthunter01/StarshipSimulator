#version 460
#extension GL_GOOGLE_include_directive : require

// The scene as the rasteriser draws it: its colour through the air, and how far off it is.
#define HAS_PIXELS
#include "scene.glsl"
#include "paint.glsl"
#include "light.glsl"

layout(location = 0) in vec3 inRelative;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in vec3 inAt;
layout(location = 4) in vec3 inLocal;
layout(location = 5) flat in uint inMaterial;
layout(location = 6) flat in uint inTint;

layout(location = 0) out vec4 outColor;
layout(location = 1) out float outDistance;

void main()
{
    vec3  p        = inRelative + frame.cameraPosition.xyz;
    float distance = length(inRelative);
    vec3  view     = inRelative / distance;
    vec3  n        = normalize(inNormal);
    n              = dot(n, view) > 0.0 ? -n : n;
    Paint what     = paint(inMaterial, inUv, n, localUp(p), p, inAt, inLocal, inTint, distance * test.options.z);
    Haze  haze     = aerialPerspective(frame.cameraPosition.xyz, p);
    outColor       = vec4(shaded(what, p, n, view) * haze.transmittance + haze.inscatter, 1.0);
    outDistance    = distance;
}
