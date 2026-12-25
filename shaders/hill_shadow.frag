#version 450

// How high the hills' shade reaches over every place on the floor, drawn as depth into a layer of
// its own beside the shadow maps (see hillShade in shadow.glsl): across is the angle round the
// axis, down is z. Stored as a radius: nearer the axis than that, one stands in the light. Only
// worked out again when the light has moved.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"

layout(location = 1) in vec2 inUv;

layout(set = 2, binding = 0) uniform sampler2D heightMap;
layout(set = 2, binding = 1) uniform sampler2D profileMap;
layout(set = 2, binding = 2) uniform sampler2D arcMap;

layout(std140, set = 3, binding = 3) uniform HillShadow
{
    vec4 params;  // x: the beam, y: the radius to store as 1
}
hill;

float groundRadius(float theta, float z)
{
    float u = textureLod(arcMap, vec2((z - landscape.extent.x) /
                                          (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
    float row = u / landscape.grid.z;
    return textureLod(profileMap, profileUv(row), 0.0).y -
           decodeHeight(textureLod(heightMap, heightUv(vec2(theta / landscape.grid.w, row)), 0.0).r);
}

void main()
{
    int   beam     = int(hill.params.x + 0.5);
    float theta    = inUv.x * 2.0 * PI;
    float z        = mix(landscape.extent.x, landscape.extent.y, inUv.y);
    float radius   = groundRadius(theta, z);
    vec3  p        = vec3(radius * cos(theta), radius * sin(theta), z);
    vec3  toward   = beamDirection(p, beam);
    float distance = pointImages() ? length(habitat.beams[beam].xyz - p) : 1e9;
    // Climb the ray toward the sun: wherever the ground stands above it, one would have to stand
    // that much higher here to see over (a little more, where the sun itself is not far off).
    float shade = 0.0;
    float t     = 6.0;
    for (int k = 0; k < 72 && t < 0.98 * distance; ++k)
    {
        vec3 q = p + toward * t;
        if (q.z <= landscape.extent.x || q.z >= landscape.extent.y || (torusTube() && !inTube(q)) ||
            pastAxis(q, toward))
        {
            break;
        }
        float above = length(q.xy) - groundRadius(atan(q.y, q.x), q.z);
        shade       = max(shade, above / (1.0 - t / distance));
        t           = t * 1.075 + 3.0;
    }
    gl_FragDepth = clamp((radius - shade) / hill.params.y, 0.0, 1.0);
}
