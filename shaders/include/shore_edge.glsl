// Where a lake's stony beach and its gravel path end. The ground is painted by these and the plants
// and stones are set out by them, so that nothing grows on the stones or lies on the turf.
#ifndef SHORE_EDGE_GLSL
#define SHORE_EDGE_GLSL
#include "ring_noise.glsl"

// How far inside the stony beach a point is (m), negative on the turf behind it. shore: how far
// from the water's edge; depth: of the water there, negative above it.
float insideBeach(vec2 uv, float shore, float depth)
{
    float wander = ringNoise(uv, 9.0, 0) + 0.5 * ringNoise(uv, 2.3, 0);  // 0 .. 1.5
    float width  = mix(0.9, 5.2, smoothstep(0.35, 1.15, wander));
    // Waves wash stones along a shore, not up a bank: nothing of it lies high over the water.
    float high   = smoothstep(0.75, 1.35, -depth + 0.5 * (wander - 0.75));
    return width - shore + 0.8 * (ringNoise(uv, 0.45, 0) - 0.5) - 9.0 * high;
}

// How far the path's edges wander out and in (m).
float pathRagged(vec2 uv) { return 0.35 * (ringNoise(uv, 0.8, 0) - 0.5) + 0.22 * (ringNoise(uv, 0.23, 0) - 0.5); }

// Where the water has thrown cobbles up in drifts, 0 .. 1.
float cobbleHeaps(vec2 uv) { return 0.55 * ringNoise(uv, 2.7, 9) + 0.45 * ringNoise(uv, 9.0, 71); }

#endif
