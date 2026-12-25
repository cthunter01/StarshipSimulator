// What every shader of the test shares: the simulator's own camera, habitat and noise, and the
// scene's geometry as buffers, for whoever knows a triangle's number and nothing else.
// Must match ReflectionTest.cpp's descriptor sets.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#ifndef HAS_PIXELS
#include "no_pixels.glsl"
#endif
#include "noise.glsl"
#include "sky_glass.glsl"

layout(std140, set = 1, binding = 2) uniform Test
{
    mat4 shadowFromHabitat;  // to the shadow map's picture, seen from the sun's image
    vec4 water;              // x: how far its surface is from the axis, y, z: its range of z, w: wind
    vec4 options;            // x: exposure, y: the beam the shadow map is for, z: a pixel (radians),
                             // w: every how many pixels a ray is written down for checking
}
test;

struct Instance
{
    mat4  model;  // to the habitat frame
    uvec4 mesh;   // x: its first index, y: its first vertex, z: tint
};
layout(std430, set = 0, binding = 5) readonly buffer Vertices { float words[]; } vertices;
layout(std430, set = 0, binding = 6) readonly buffer Indices { uint of[]; } indices;
layout(std430, set = 0, binding = 7) readonly buffer Instances { Instance at[]; } instances;

const uint VERTEX_WORDS = 9u;  // StarshipSimulator::Vertex: position, normal, uv, material

struct Corner
{
    vec3 position;
    vec3 normal;
    vec2 uv;
    uint material;
};

Corner corner(uint number)
{
    uint at = number * VERTEX_WORDS;
    return Corner(vec3(vertices.words[at], vertices.words[at + 1u], vertices.words[at + 2u]),
                  vec3(vertices.words[at + 3u], vertices.words[at + 4u], vertices.words[at + 5u]),
                  vec2(vertices.words[at + 6u], vertices.words[at + 7u]),
                  floatBitsToUint(vertices.words[at + 8u]));
}
