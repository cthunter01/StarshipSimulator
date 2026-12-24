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
#include "stones.glsl"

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
    StonePlace stone = stonePlace(kind, seed, spot);
    if (!stone.here)
    {
        return;
    }
    vec3 local = inPosition * stone.shape * stone.size;
    vec3 from  = stone.x * local.x + stone.y * local.y + stone.z * local.z + spot.up * stone.lift;
    vec3 n     = inNormal / stone.shape;

    outNormal         = normalize(stone.x * n.x + stone.y * n.y + stone.z * n.z);
    outCameraRelative = spot.relative + from;
    outOn             = local + stone.more * 40.0;
    outPlace          = vec3(dot(from, spot.normal), dot(from, spot.up) - spot.depth, stone.size);
    CoverLight light  = coverLight(spot);
    outSun            = light.sun;
    outTowardSun      = light.towardSun;
    outFill           = light.fill;
    outTransmittance  = light.transmittance;
    outInscatter      = light.inscatter;
    outStone          = vec4(stone.more.z, fract(stone.pick.y * 37.1 + stone.more.x), stone.pick.z,
                             kind == KIND_DRIFTWOOD ? 1.0 : 0.0);
    outUp             = spot.up;
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
}
