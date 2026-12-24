#version 450

// Gravel, stones, boulders and driftwood: on the beach and in the shallows, and loose along the
// gravel path. One of a few meshes each (cover_meshes.cpp), stretched, turned and bedded in the
// ground; where each lies follows from the ground alone (cover.glsl).
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "no_pixels.glsl"
#include "noise.glsl"
#include "clouds.glsl"
#include "cover.glsl"

// Must match StarshipSimulator::Vertex.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in uint inMaterial;

layout(location = 0) out vec3 outNormal;
layout(location = 1) out vec3 outCameraRelative;
layout(location = 2) out vec3 outOn;     // where on the stone, in its own axes (m)
layout(location = 3) out vec3 outPlace;  // x: how far above the ground (m), y: above the water (m),
                                         // z: how big the stone is (m)
layout(location = 4) flat out vec3 outSun;
layout(location = 5) flat out vec4 outTowardSun;
layout(location = 6) flat out vec3 outFill;
layout(location = 7) flat out vec3 outTransmittance;
layout(location = 8) flat out vec3 outInscatter;
layout(location = 9) flat out vec4 outStone;  // xyz: random numbers for its looks, w: 1 wood
layout(location = 10) flat out vec3 outUp;

void main()
{
    gl_Position = NOWHERE;

    int       kind = int(coverDraw.variant.z + 0.5);
    CoverSeed seed = coverSeed(gl_InstanceIndex);
    CoverSpot spot = coverSpot(seed.tile, seed.at, vec2(0.0));
    float presence = coverPresence(seed.rank, spot.distance);
    if (presence <= 0.0 || spot.barred || distanceToWindow(spot.p) < 34.0)
    {
        return;
    }
    vec3 pick = coverRandom(seed.key);
    vec3 more = coverRandom(seed.key + uvec3(0u, 0u, 1u));

    // Bigger stones have the lower ranks: the small ones are the first to go with distance.
    float beach  = beachEdge(spot.uv, spot.shore);
    float path   = coverDraw.extra.y > 0.5 ? pathEdge(spot.uv, spot.shore) : 10.0;
    float small  = 1.0 - seed.rank;
    float chance = 0.0;
    float size   = 0.0;
    vec3  shape  = vec3(1.0, mix(0.50, 0.85, pick.y), mix(0.66, 0.98, pick.z));
    float sunk   = mix(0.16, 0.42, more.x);  // how much of its height is in the ground
    if (kind == KIND_GRAVEL)
    {
        chance = smoothstep(-0.55, 0.35, beach) * (1.0 - smoothstep(0.30, 0.75, spot.depth));
        // Kicked off the path into its edges, and a few left lying on it.
        float edge = smoothstep(-0.42, -0.08, path) * (1.0 - smoothstep(0.10, 0.50, path));
        chance     = max(chance, path < 9.0 ? max(0.55 * edge, 0.10 * (1.0 - smoothstep(-0.2, 0.0, path))) : 0.0);
        size       = mix(0.011, 0.047, small * small);
    }
    else if (kind == KIND_COBBLES)
    {
        float heaps = valueNoise(spot.uv / 2.7 + 9.0) * 0.65 + valueNoise(spot.uv / 9.0 + 71.0) * 0.45;
        chance = smoothstep(-0.5, 0.6, beach) * smoothstep(0.34, 0.80, heaps) * (1.0 - smoothstep(0.6, 1.3, spot.depth));
        // One here and there that the path was edged with.
        chance = max(chance, path < 9.0 ? 0.10 * smoothstep(-0.12, 0.04, path) * (1.0 - smoothstep(0.12, 0.32, path)) : 0.0);
        size   = mix(0.050, 0.215, small * small * small);
    }
    else if (kind == KIND_BOULDERS)
    {
        float heaps = valueNoise(spot.uv / 14.0 + 41.0) + 0.3 * (valueNoise(spot.uv / 3.1) - 0.5);
        chance = smoothstep(-0.9, 0.4, beach) * smoothstep(0.42, 0.72, heaps) * (1.0 - smoothstep(0.7, 1.3, spot.depth));
        size   = mix(0.24, 0.85, small * small * small);
        sunk   = mix(0.22, 0.45, more.x);
    }
    else
    {
        // Left where the water last stood high.
        chance = smoothstep(0.0, 0.7, beach) * smoothstep(0.3, 1.0, spot.shore) * (1.0 - smoothstep(2.6, 4.2, spot.shore));
        size   = mix(0.55, 2.3, small * small);
        shape  = vec3(1.0);
        sunk   = 0.0;
    }
    vec4 town = coverTown(spot);
    chance *= smoothstep(0.1, 0.4, town.x);
    if (pick.x * 0.98 >= chance)
    {
        return;
    }
    size *= mix(0.4, 1.0, presence);

    // Lying as the ground lies, a little askew, turned any way.
    float turn  = fract(pick.x * 91.7 + more.y) * 2.0 * PI;
    vec3  up    = normalize(spot.normal + (kind == KIND_DRIFTWOOD ? 0.0 : 0.38) *
                                              (spot.round * (more.y - 0.5) + spot.along * (more.z - 0.5)));
    vec3  east  = normalize(cross(spot.along, up));
    vec3  north = cross(east, up);
    vec3  x     = east * cos(turn) + north * sin(turn);
    vec3  z     = cross(x, up);
    vec3  scale = shape * size;
    vec3  local = inPosition * scale;
    float lift  = kind == KIND_DRIFTWOOD ? -0.012 : scale.y * (0.5 - sunk);
    vec3  from  = x * local.x + up * local.y + z * local.z + spot.up * lift;
    vec3  n     = inNormal / shape;

    outNormal         = normalize(x * n.x + up * n.y + z * n.z);
    outCameraRelative = spot.relative + from;
    outOn             = local + more * 40.0;
    outPlace          = vec3(dot(from, spot.normal), dot(from, spot.up) - spot.depth, size);
    CoverLight light  = coverLight(spot);
    outSun            = light.sun;
    outTowardSun      = light.towardSun;
    outFill           = light.fill;
    outTransmittance  = light.transmittance;
    outInscatter      = light.inscatter;
    outStone          = vec4(more.z, fract(pick.y * 37.1 + more.x), pick.z, kind == KIND_DRIFTWOOD ? 1.0 : 0.0);
    outUp             = spot.up;
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
}
