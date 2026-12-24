#version 450

// Averages the ambient occlusion over the four by four pixels that shared its work, keeping to the
// surface each belongs to: 1 / distance runs straight across a flat one, whatever its slope.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "ao.glsl"

layout(location = 1) in vec2 inUv;

layout(set = 2, binding = 0) uniform sampler2D distances;
layout(set = 2, binding = 1) uniform sampler2D occlusion;

layout(location = 0) out vec4 outColor;

void main()
{
    ivec2 at   = ivec2(gl_FragCoord.xy);
    ivec2 last = textureSize(distances, 0) - 1;
    float d    = texelFetch(distances, at, 0).r;
    if (d > AO_SKY)
    {
        outColor = vec4(1.0);
        return;
    }
    float di = 1.0 / d;
    vec2  slope;
    slope.x = steadyStep(1.0 / texelFetch(distances, max(at - ivec2(1, 0), ivec2(0)), 0).r, di,
                         1.0 / texelFetch(distances, min(at + ivec2(1, 0), last), 0).r);
    slope.y = steadyStep(1.0 / texelFetch(distances, max(at - ivec2(0, 1), ivec2(0)), 0).r, di,
                         1.0 / texelFetch(distances, min(at + ivec2(0, 1), last), 0).r);
    float sum   = 0.0;
    float total = 0.0;
    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            // Five across with half weight at the ends: centred, and still exactly one of each.
            ivec2 q      = clamp(at + ivec2(x, y), ivec2(0), last);
            float weight = (abs(x) == 2 ? 0.5 : 1.0) * (abs(y) == 2 ? 0.5 : 1.0);
            float there  = 1.0 / texelFetch(distances, q, 0).r;
            float off    = abs(there - (di + dot(slope, vec2(x, y)))) * d;
            weight *= max(1.0 - off * 12.0, 0.0) + 1e-4;
            sum += weight * texelFetch(occlusion, q, 0).r;
            total += weight;
        }
    }
    outColor = vec4(sum / total);
}
