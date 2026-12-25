#version 450

// How far along the light's way a hill can still stand between the sun and the ground, for every
// place on the floor: beyond it the way is clear, with room to spare for the Sun's disc. Drawn as
// depth into a quarter of the shadow maps' last layer (hillReach in shadow.glsl), so that the ground
// need not follow every ray to the far end of the habitat (terrainShadow in landscape.glsl). Only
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
    vec4 params;  // x: the beam, y: unused here, z: a texel's size on the floor (m)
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
    float theta  = inUv.x * 2.0 * PI;
    float z      = mix(landscape.extent.x, landscape.extent.y, inUv.y);
    float radius = groundRadius(theta, z);
    vec3  p      = vec3(radius * cos(theta), radius * sin(theta), z);
    vec3  toward = beamDirection(p, int(hill.params.x + 0.5));
    float slack  = 0.05 + 0.08 * hill.params.z;  // for the ground between one texel and the next
    float reach  = 0.0;
    float t      = 0.4;
    for (int k = 0; k < 80 && t < SHADOW_MARCH; ++k)
    {
        vec3 q = p + toward * t;
        if (q.z <= landscape.extent.x || q.z >= landscape.extent.y || (torusTube() && !inTube(q)) ||
            pastAxis(q, toward))
        {
            break;
        }
        float clearance = groundRadius(atan(q.y, q.x), q.z) - length(q.xy);
        // terrainShadow's own measure of "not in the way", with half as wide a sun again.
        bool  clear     = clearance > 1.5 * t * SUN_ANGULAR_RADIUS + 0.15 + slack;
        t               = t * 1.12 + 0.3;
        reach           = clear ? reach : t;
    }
    gl_FragDepth = clamp(reach / SHADOW_MARCH, 0.0, 1.0);
}
