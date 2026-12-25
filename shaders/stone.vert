#version 450

// Gravel, stones, boulders and driftwood: on the beach and in the shallows, and loose along the
// gravel path. One of a few meshes each (cover_meshes.cpp), stretched, turned and bedded in the
// ground; where each lies comes from cover.comp.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "cover_instance.glsl"
#include "cover_draw.glsl"
#include "stones.glsl"

// Must match StarshipSimulator::Vertex.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in uint inMaterial;

layout(location = 0) out vec3 outNormal;
layout(location = 1) out vec3 outCameraRelative;
layout(location = 2) out vec3 outOn;     // where on the stone (m)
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
    int       kind  = int(coverDraw.what.x + 0.5);
    CoverFoot foot  = coverFoot(gl_InstanceIndex);
    Stone     stone = stoneOf(kind, foot);
    vec3      local = inPosition * stone.shape * foot.size;
    vec3      from  = stone.x * local.x + stone.y * local.y + stone.z * local.z + foot.up * stone.lift;
    vec3      n     = inNormal / stone.shape;

    outNormal         = normalize(stone.x * n.x + stone.y * n.y + stone.z * n.z);
    outCameraRelative = foot.relative + from;
    // Wood by its own grain; stones by the habitat's axes, in which the relief leans their normals.
    outOn             = (kind == KIND_DRIFTWOOD ? local : from) + stone.more * 9.0;
    outPlace          = vec3(dot(from, foot.normal), dot(from, foot.up) - stone.depth, foot.size);
    outSun            = foot.sun;
    outTowardSun      = foot.towardSun;
    outFill           = foot.fill;
    outTransmittance  = foot.transmittance;
    outInscatter      = foot.inscatter;
    outStone          = vec4(stone.more.z * (kind == KIND_BOULDERS ? 0.955 : 1.0), fract(stone.pick.y * 37.1 + stone.more.x), stone.pick.z,
                             kind == KIND_DRIFTWOOD ? 1.0 : 0.0);
    outUp             = foot.up;
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
}
