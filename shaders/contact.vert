#version 450

// The shade that stones and driftwood throw on the ground beside them, which is too small for the
// shadow map: a patch of ground from under the stone out to where its shadow ends. No vertex
// buffer: six corners from gl_VertexIndex.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "no_pixels.glsl"
#include "noise.glsl"
#include "clouds.glsl"
#include "cover.glsl"
#include "stones.glsl"

layout(location = 0) out vec3 outCameraRelative;
layout(location = 1) out vec2 outAt;           // on the ground from the stone's foot (m): away from
                                               // the sun, and across
layout(location = 2) flat out vec4 outShade;   // x: half the stone's width, y: how far its shadow
                                               // goes, z: half its length, w: how dark, 0 .. 1
layout(location = 3) flat out vec4 outTurned;  // xy: its long side, in the same axes
layout(location = 4) flat out vec3 outSun;     // direct light on the ground, and all the rest
layout(location = 5) flat out vec3 outRest;
layout(location = 6) flat out vec4 outNormal;  // w: the beam

void main()
{
    gl_Position = NOWHERE;

    int        kind  = int(coverDraw.variant.z + 0.5);
    CoverSeed  seed  = coverSeed(gl_InstanceIndex);
    CoverSpot  spot  = coverSpot(seed.tile, seed.at, vec2(0.0));
    StonePlace stone = stonePlace(kind, seed, spot);
    float      fade  = 1.0 - smoothstep(0.55, 0.9, spot.distance / coverDraw.thin.w);
    if (!stone.here || fade <= 0.0 || 2.0 * stone.size < pixelSize(spot.distance))
    {
        return;
    }
    CoverLight light = coverLight(spot);
    bool       wood  = kind == KIND_DRIFTWOOD;
    vec3  toward     = light.towardSun.xyz;
    vec3  away       = -(toward - spot.normal * dot(toward, spot.normal));
    float level      = length(away);
    away             = level > 1e-3 ? away / level : spot.round;
    vec3  across     = cross(spot.normal, away);
    float steep      = max(dot(toward, spot.normal), 0.12);
    float high       = wood ? 0.075 * stone.size : stone.lift + 0.42 * stone.shape.y * stone.size;
    float reach      = clamp(high * level / steep, 0.0, 2.2 * stone.size);
    float halfLong   = 0.5 * stone.size * (wood ? 0.94 : 0.92);
    float halfWide   = 0.5 * stone.size * (wood ? 0.075 : 0.92 * stone.shape.z);

    const vec2 CORNERS[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 1), vec2(1, 0), vec2(1, 1));
    vec2  corner = CORNERS[gl_VertexIndex];
    float margin = halfLong * (wood ? 1.0 : 1.0) + 0.32 * (wood ? 0.3 : 1.0) * stone.size;
    vec2  at     = vec2(mix(-margin, margin + reach, corner.x), mix(-margin, margin, corner.y));

    outCameraRelative = spot.relative + away * at.x + across * at.y + spot.normal * 0.004;
    outAt             = at;
    outShade          = vec4(halfWide, reach, halfLong, fade);
    outTurned         = vec4(dot(stone.x, away), dot(stone.x, across), 0.0, 0.0);
    outSun            = light.sun * max(dot(spot.normal, toward), 0.0);
    outRest           = ambientLight(spot.p, spot.normal) + light.fill;
    outNormal         = vec4(spot.normal, light.towardSun.w);
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
    gl_Position.z *= 1.004;  // the nearer by a few millimetres in the metre, so the ground lets it show
}
