#version 450

// Distant trees seen from the sun, for the shadow maps: each crown one square facing the light, cut
// to its outline by canopy_shadow.frag. The light's view-projection stands in for the camera's.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#define TREES_UNIFORM 2
#include "tree.glsl"

// Must match StarshipSimulator::TreeInstance: position in the habitat's frame.
layout(location = 0) in vec3 inTree;
layout(location = 1) in uint inPacked;

layout(location = 0) out vec3 outPlane;     // as in canopy.vert
layout(location = 1) flat out vec4 outTree;  // x: the trunk's half width, y: how far it is a cone,
                                             // z: a phase

void main()
{
    PlantedTree tree = plantedTree(inPacked);
    vec3        base = inTree - frame.cameraPosition.xyz;
    gl_Position      = vec4(0.0, 0.0, 0.0, 1.0);
    if (length(base) < trees.canopy.z)
    {
        return;  // near enough that its model casts instead
    }
    vec4 crown  = trees.crowns[tree.species];
    vec3 up     = localUp(inTree);
    vec3 middle = base + up * (crown.x * tree.height);
    // Depth grows the way the light goes.
    vec3 view   = -normalize(vec3(frame.viewProjection[0].z, frame.viewProjection[1].z,
                                  frame.viewProjection[2].z));
    vec3 right  = normalize(cross(up, view) + vec3(0.0, 0.0, 1e-5));
    vec3 over   = cross(view, right);

    float radius = crown.z * tree.width * tree.height;
    float half_  = crown.y * tree.height;
    float level  = dot(over, up);
    float tall   = sqrt(half_ * half_ * level * level + radius * radius * (1.0 - level * level));
    int   k      = gl_VertexIndex < 3 ? gl_VertexIndex : 6 - gl_VertexIndex;  // 0 1 2, 3 2 1
    vec2  corner = vec2(k & 1, k >> 1) * 2.0 - 1.0;
    float gap    = max(crown.x - crown.y, 0.0) * tree.height * level / max(tall, 0.01);
    corner.y     = corner.y < 0.0 ? -1.0 - gap : corner.y;
    outPlane     = vec3(corner, tall / radius);
    outTree      = vec4(0.02 / crown.z, crown.w * level, fract(tree.tint * 7.7 + tree.turn), 0.0);
    gl_Position  = frame.viewProjection *
                  vec4(middle + right * (corner.x * radius) + over * (corner.y * tall), 1.0);
}
