#version 450

// Trees too far away to have branches, out to the far side of the habitat: each crown one square
// facing the eye, sized to the outline its solid shape shows from here (canopy.frag shades it as
// that solid). A wood of them has the lumpy, sunlit and shadowed surface of a real one.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "clouds.glsl"
#define TREES_UNIFORM 3
#include "tree.glsl"
#include "foliage.glsl"
#include "tree_light.glsl"

// Must match StarshipSimulator::TreeInstance: position in the habitat's frame.
layout(location = 0) in vec3 inTree;
layout(location = 1) in uint inPacked;

layout(set = 0, binding = 0) uniform sampler2D heightMap;
layout(set = 0, binding = 1) uniform sampler2D profileMap;
layout(set = 0, binding = 2) uniform sampler2D arcMap;
layout(set = 0, binding = 3) uniform sampler2D cloudMap;

layout(location = 0) out vec3 outPlane;  // -1..1 across the crown's outline, lower at the trunk;
                                         // z: how much taller than wide the outline is
layout(location = 1) out vec3 outCameraRelative;
layout(location = 2) flat out vec3 outRight;  // of the square, in the crown's unit ball
layout(location = 3) flat out vec3 outOver;
layout(location = 4) flat out vec3 outNear;   // toward the eye, likewise
layout(location = 5) flat out vec4 outTree;   // x: species, y: tint, z: canopy share, w: a phase
layout(location = 6) flat out vec3 outToward0;  // the suns, likewise
layout(location = 7) flat out vec3 outToward1;
layout(location = 8) flat out vec4 outSun0;     // rgb, w: how thick the leaves are
layout(location = 9) flat out vec4 outSun1;
layout(location = 10) flat out vec3 outAbove;   // light from above and from below
layout(location = 11) flat out vec3 outBelow;
layout(location = 12) flat out vec3 outTransmittance;
layout(location = 13) flat out vec3 outInscatter;

void main()
{
    PlantedTree tree   = plantedTree(inPacked);
    vec3        base   = inTree - frame.cameraPosition.xyz;
    float       seen   = length(base) * trees.view.x;
    float       share  = smoothstep(trees.canopy.x - trees.canopy.y, trees.canopy.x, seen);
    gl_Position        = vec4(0.0, 0.0, 0.0, 1.0);
    if (share <= 0.0)
    {
        return;  // still drawn as a model
    }
    // Where crowns are only a few pixels wide some shrink away, and those left grow to cover what
    // they all did.
    float kept = treesKept(seen, trees.canopy.w);
    float stay = clamp((kept - treeRank(inPacked)) / (0.2 * kept), 0.0, 1.0);
    if (stay <= 0.0)
    {
        return;
    }
    float grown = inversesqrt(min(0.9 * kept, 1.0));
    tree.width  *= pow(grown, 0.6);
    tree.height *= pow(grown, 0.4) * stay;
    vec4 crown  = trees.crowns[tree.species];
    vec3 up     = localUp(inTree);
    // A trunk too thin to be seen would leave its crown hanging in the air against the sky, so the
    // crown settles as the trunk goes.
    float clear  = max(crown.x - crown.y, 0.0) * tree.height;
    float settle = 0.85 * smoothstep(450.0, 1500.0, seen);
    vec3  middle = base + up * (crown.x * tree.height - clear * settle);
    vec3 view   = normalize(-middle);
    vec3 right  = normalize(cross(up, view) + vec3(0.0, 0.0, 1e-5));
    vec3 over   = cross(view, right);

    // The outline of an ellipsoid of these half-axes, seen from here.
    float radius = crown.z * tree.width * tree.height;
    float half_  = crown.y * tree.height;
    float level  = dot(over, up);  // 1 seen from the side, 0 from above
    float tall   = sqrt(half_ * half_ * level * level + radius * radius * (1.0 - level * level));
    int   k      = gl_VertexIndex < 3 ? gl_VertexIndex : 6 - gl_VertexIndex;  // 0 1 2, 3 2 1
    vec2  corner = vec2(k & 1, k >> 1) * 2.0 - 1.0;
    // Down to the ground, for the trunk.
    float gap = clear * (1.0 - settle) * level / max(tall, 0.01);
    corner.y  = corner.y < 0.0 ? -1.0 - gap : corner.y;
    vec3  relative = middle + right * (corner.x * radius) + over * (corner.y * tall);

    TreeLight light = treeLight(cloudMap, middle + frame.cameraPosition.xyz);
    for (int i = 0; i < 2; ++i)
    {
        if (light.beam[i] >= 0)
        {
            light.color[i] *= hillShadow(heightMap, profileMap, arcMap, inTree, light.toward[i]);
        }
    }
    Haze haze = aerialPerspective(frame.cameraPosition.xyz, middle + frame.cameraPosition.xyz);

    // Into the crown's own frame, where it is a ball: x east, y up, z the rest.
    vec3 east     = normalize(cross(up, vec3(0.0, 0.0, 1.0)));
    mat3 toCrown  = transpose(mat3(east, up, cross(east, up)));
    vec3 size     = vec3(radius, half_, radius);
    outPlane          = vec3(corner, tall / radius);
    outCameraRelative = relative;
    outRight          = toCrown * right;
    outOver           = toCrown * over * (tall / size);
    outNear           = normalize(toCrown * view * size);
    outTree           = vec4(float(tree.species), tree.tint, share, fract(tree.tint * 7.7 + tree.turn));
    outToward0        = toCrown * light.toward[0];
    outToward1        = toCrown * light.toward[1];
    outSun0           = vec4(light.color[0], leafDepth(tree.species));
    outSun1           = vec4(light.color[1], tree.height);
    outAbove          = ambientLight(inTree, up);
    outBelow          = ambientLight(inTree, -up);
    outTransmittance  = haze.transmittance;
    outInscatter      = haze.inscatter;
    gl_Position       = frame.viewProjection * vec4(relative, 1.0);
}
