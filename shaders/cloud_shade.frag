#version 450

// The light that gets through the cloud deck, and the rain that comes out of it, as a map of the
// deck's underside once round the habitat and once along it: see clouds.glsl, which reads it for
// every surface in the habitat.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "cloud_uniforms.glsl"
#include "cloud_field.glsl"

layout(set = 2, binding = 0) uniform sampler2D cloudMap;
layout(set = 2, binding = 1) uniform sampler3D cloudDepth;  // cloud_light.frag

layout(location = 1) in vec2 inUv;

layout(location = 0) out vec4 outColor;

const float DARKEST = 0.07;  // what comes through the thickest cloud, scattered on the way
const float SOFT_M  = 38.0;  // the shade's edge: the sun is a disc, and the light spreads

float through(float depth) { return mix(DARKEST, 1.0, exp(-0.55 * depth)); }

void main()
{
    float along  = habitat.strips.w - habitat.strips.z;
    vec2  uv     = inUv;
    vec3  p      = vec3(habitat.cloud.y * cos(uv.x * 2.0 * PI), habitat.cloud.y * sin(uv.x * 2.0 * PI),
                        habitat.strips.z + (uv.y * along));
    vec2  middle = cloudUv(p);
    vec2  metre  = vec2(1.0 / (2.0 * PI * habitat.cloud.y), 1.0 / along) * SOFT_M * deckScale();
    float lowest = 0.5 / float(textureSize(cloudDepth, 0).z);
    vec2  light  = vec2(0.0);
    float cloud  = 0.0;
    for (int j = -1; j <= 1; ++j)
    {
        for (int i = -1; i <= 1; ++i)
        {
            vec2 depth = textureLod(cloudDepth, vec3(middle + (vec2(i, j) * metre), lowest), 0.0).rg;
            light += vec2(through(depth.r), through(depth.g));
        }
    }
    CloudColumn column = cloudColumn(cloudMap, p, 2.0);
    cloud              = smoothstep(-20.0, 60.0, column.inside / deckScale());

    // Where it rains, and where it has rained: the shower came from upwind, and what it left dries
    // over the next few kilometres of its track.
    float rained = 0.0;
    if (clouds.shower.z > 1.0)
    {
        float du   = fract(middle.x - (clouds.shower.x / (2.0 * PI)) + 0.5) - 0.5;
        float dv   = fract(middle.y - ((clouds.shower.y - habitat.strips.z) / along) + 0.5) - 0.5;
        vec2  gap  = vec2(du * 2.0 * PI * habitat.cloud.y, dv * along);
        vec2  wind = landRunsRound() ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
        float past = -dot(gap, wind);
        float side = abs(dot(gap, wind.yx));
        float now  = 1.0 - smoothstep(0.6, 1.1, length(gap) / clouds.shower.z);
        float wake = past > 0.0 ? exp(-past / 2400.0) * (1.0 - smoothstep(0.7, 1.5, side / clouds.shower.z))
                                : 0.0;
        rained     = max(now, wake);
    }
    outColor     = vec4(light / 9.0, rained, cloud);
}
