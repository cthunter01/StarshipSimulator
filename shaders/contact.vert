#version 450

// The shade that stones and driftwood throw on the ground beside them, which is too small for the
// shadow map: a patch of ground from under the stone out to where its shadow ends. No vertex
// buffer: four corners from gl_VertexIndex.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "cover_instance.glsl"
#include "cover_draw.glsl"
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
    int       kind  = int(coverDraw.what.x + 0.5);
    CoverFoot foot  = coverFoot(gl_InstanceIndex);
    Stone     stone = stoneOf(kind, foot);
    float     fade  = 1.0 - smoothstep(0.55, 0.9, foot.distance / coverDraw.what.w);
    bool      wood  = kind == KIND_DRIFTWOOD;
    vec3  toward     = foot.towardSun.xyz;
    vec3  away       = -(toward - foot.normal * dot(toward, foot.normal));
    float level      = length(away);
    away             = level > 1e-3 ? away / level : foot.round;
    vec3  across     = cross(foot.normal, away);
    float steep      = max(dot(toward, foot.normal), 0.12);
    float high       = wood ? 0.075 * foot.size : stone.lift + 0.42 * stone.shape.y * foot.size;
    float reach      = clamp(high * level / steep, 0.0, 2.2 * foot.size);
    float halfLong   = 0.5 * foot.size * (wood ? 0.94 : 0.92);
    float halfWide   = 0.5 * foot.size * (wood ? 0.075 : 0.92 * stone.shape.z);

    vec2  corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    float margin = halfLong + 0.32 * (wood ? 0.3 : 1.0) * foot.size;
    vec2  at     = vec2(mix(-margin, margin + reach, corner.x), mix(-margin, margin, corner.y));

    outCameraRelative = foot.relative + away * at.x + across * at.y + foot.normal * 0.004;
    outAt             = at;
    outShade          = vec4(halfWide, reach, halfLong, fade);
    outTurned         = vec4(dot(stone.x, away), dot(stone.x, across), 0.0, 0.0);
    outSun            = foot.sun * max(dot(foot.normal, toward), 0.0);
    outRest           = ambientLight(foot.p, foot.normal) + foot.fill;
    outNormal         = vec4(foot.normal, foot.towardSun.w);
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
    gl_Position.z *= 1.004;  // the nearer by a few millimetres in the metre, so the ground lets it show
}
