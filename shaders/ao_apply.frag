#version 450

// Multiplies the scene by the ambient occlusion, brought back to full size. A pixel only takes it
// from places as far away as itself; one that finds none (an edge, half of it near and half far)
// is left alone, so nothing wears a dark or a bright rim.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "ao.glsl"

layout(location = 1) in vec2 inUv;

layout(set = 2, binding = 0) uniform sampler2D distances;
layout(set = 2, binding = 1) uniform sampler2D occlusion;
layout(set = 2, binding = 2) uniform sampler2D solid;

layout(location = 0) out vec4 outColor;

void main()
{
    float d  = texelFetch(solid, ivec2(gl_FragCoord.xy), 0).a;
    outColor = vec4(1.0);
    if (d > AO_SKY)
    {
        return;
    }
    vec2  size  = vec2(textureSize(distances, 0));
    vec2  at    = gl_FragCoord.xy * 0.5 - 0.5;
    ivec2 base  = ivec2(floor(at));
    vec2  f     = at - floor(at);
    float sum   = 0.0;
    float total = 0.0;
    float best  = 0.0;
    for (int k = 0; k < 4; ++k)
    {
        ivec2 o      = ivec2(k & 1, k >> 1);
        ivec2 q      = clamp(base + o, ivec2(0), ivec2(size) - 1);
        float there  = texelFetch(distances, q, 0).r;
        float off    = abs(there - d) / min(there, d);
        float near   = 1.0 - smoothstep(0.06, 0.25, off);
        float weight = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
        weight       = (weight + 0.02) * (near + 1e-3);
        sum += weight * texelFetch(occlusion, q, 0).r;
        total += weight;
        best = max(best, near);
    }
    outColor = vec4(mix(1.0, sum / total, best));
}
