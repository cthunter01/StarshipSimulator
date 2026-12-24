#version 450

// Trees near enough to have branches: one model per species and variant (StarshipSimulator::
// TreeModel), a run of its boughs or of its cards of leaves, instanced. What varies slowly over a
// tree -- the sun that reaches it, the air in front of it -- is worked out here, so that the
// fragments, of which leaves make a great many, stay cheap.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "clouds.glsl"
#define TREES_UNIFORM 3
#include "tree.glsl"
#include "foliage.glsl"
#include "tree_light.glsl"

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

layout(set = 0, binding = 0) uniform sampler2D heightMap;
layout(set = 0, binding = 1) uniform sampler2D profileMap;
layout(set = 0, binding = 2) uniform sampler2D arcMap;
layout(set = 0, binding = 3) uniform sampler2D cloudMap;

layout(location = 0) out vec3 outCameraRelative;
layout(location = 1) out vec3 outNormal;   // of the crown (leaves) or the bark
layout(location = 2) out vec3 outAcross;
layout(location = 3) out vec3 outAlong;
layout(location = 4) out vec2 outUv;
layout(location = 5) out vec4 outShade;    // x: open to the sky, y, z: sun through the crown, w: noise
layout(location = 6) out vec3 outInTree;   // metres, in the tree's own axes
layout(location = 7) out vec3 outTransmittance;
layout(location = 8) out vec3 outInscatter;
layout(location = 9) flat out vec4 outSun0;  // rgb, w: the beam's index
layout(location = 10) flat out vec4 outSun1;
layout(location = 11) flat out vec4 outTree;  // x: species, y: tint, z: near share, w: height (m)

void main()
{
    PlantedTree tree  = plantedTree(inPacked);
    TreePoint   point = placeTreeVertex(tree, inTree, inNormal.w > 0.5, inPosition, inAnchor,
                                        inAlong.xyz, inTraits);
    vec4 crown = trees.crowns[tree.species];
    vec3 p     = point.relative + frame.cameraPosition.xyz;

    // One set of sums per tree: all its vertices see the same sun.
    vec3      middle = point.foot + point.frame[1] * (crown.x * tree.height);
    TreeLight light  = treeLight(cloudMap, middle);
    vec2      through;
    for (int i = 0; i < 2; ++i)
    {
        if (light.beam[i] >= 0)
        {
            light.color[i] *= hillShadow(heightMap, profileMap, arcMap, point.foot, light.toward[i]);
        }
        through[i] = throughCrown(point.inCrown, transpose(point.frame) * light.toward[i], crown,
                                  leafDepth(tree.species));
    }
    Haze haze = aerialPerspective(frame.cameraPosition.xyz, p);

    outCameraRelative = point.relative;
    outNormal         = point.frame * inNormal.xyz;
    outAcross         = point.frame * inAcross.xyz;
    outAlong          = point.frame * inAlong.xyz;
    outUv             = inUv;
    outShade          = vec4(inTraits.y, through, fract(inTraits.z * 13.7 + tree.tint * 3.1));
    outInTree         = inPosition * tree.height;
    outTransmittance  = haze.transmittance;
    outInscatter      = haze.inscatter;
    outSun0           = vec4(light.color[0], float(light.beam[0]));
    outSun1           = vec4(light.color[1], float(light.beam[1]));
    outTree           = vec4(float(tree.species), tree.tint,
                             1.0 - smoothstep(trees.canopy.x - trees.canopy.y, trees.canopy.x, point.seen),
                             tree.height);
    gl_Position       = frame.viewProjection * vec4(point.relative, 1.0);
}
