#version 450

// Near trees seen from the sun, for the shadow map: the same boughs and cards as tree.vert draws,
// swaying with them.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#define TREES_UNIFORM 2
#include "tree.glsl"

// Must match StarshipSimulator::TreeVertex.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inAnchor;
layout(location = 2) in vec4 inNormal;
layout(location = 3) in vec4 inAcross;
layout(location = 4) in vec4 inAlong;
layout(location = 5) in vec2 inUv;
layout(location = 6) in vec4 inTraits;
// Must match StarshipSimulator::TreeInstance, but relative to the camera.
layout(location = 7) in vec3 inTree;
layout(location = 8) in uint inPacked;

layout(location = 0) out vec2 outUv;

void main()
{
    TreePoint point = placeTreeVertex(plantedTree(inPacked), inTree, inNormal.w > 0.5, inPosition,
                                      inAnchor, inAlong.xyz, inTraits);
    outUv       = inUv;
    gl_Position = frame.viewProjection * vec4(point.relative, 1.0);
}
