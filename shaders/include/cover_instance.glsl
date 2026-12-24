// One thing that grows or lies on the ground near by, as cover.comp works it out and the vertex
// shaders draw it. Include frame.glsl first.

// Must match StarshipSimulator::CoverKind.
const int KIND_GRASS     = 0;
const int KIND_FLOWERS   = 1;
const int KIND_REEDS     = 2;
const int KIND_SEDGE     = 3;
const int KIND_FERNS     = 4;
const int KIND_GRAVEL    = 5;
const int KIND_COBBLES   = 6;
const int KIND_BOULDERS  = 7;
const int KIND_DRIFTWOOD = 8;
const int KIND_LITTER    = 9;

// Must match StarshipSimulator::GpuGroundCover::kInstanceBytes. Numbers in pairs are half floats.
struct CoverInstance
{
    vec4  foot;   // xyz: from the camera, w: how tall it is, or a stone's longest side (m)
    uvec4 who;    // xy: what its random numbers grow from, z: the ground's normal, w: its colour
    uvec4 light;  // the sun's light and which beam it is; light from any other beams, and how much
                  // of the thing is there (it shrinks away with distance)
    uvec4 air;    // transmittance, and the wind's push; what the air adds, and how far it has gone
                  // over into the ground it stands on, 0 .. 1
    uvec4 own;    // eight numbers of its kind's own
};

// Three random numbers in [0, 1) (Jarzynski and Olano's pcg3d): the same on every machine.
vec3 coverRandom(uvec3 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return vec3(v >> 8u) / 16777216.0;
}

// The random numbers of an instance: its own, then more of them.
vec3 coverRandomOf(uvec2 who, uint more) { return coverRandom(uvec3(who.x & 0xFFFFu, who.x >> 16u, who.y + more)); }

// Unit vectors in 32 bits (octahedral).
uint packUnit(vec3 v)
{
    vec2 p = v.xy / (abs(v.x) + abs(v.y) + abs(v.z));
    p      = v.z >= 0.0 ? p : (1.0 - abs(p.yx)) * vec2(p.x >= 0.0 ? 1.0 : -1.0, p.y >= 0.0 ? 1.0 : -1.0);
    return packSnorm2x16(p);
}

vec3 unpackUnit(uint packed_)
{
    vec2 p = unpackSnorm2x16(packed_);
    vec3 v = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    v.xy   = v.z >= 0.0 ? v.xy : (1.0 - abs(v.yx)) * vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
    return normalize(v);
}

// Colours 0 .. 1 in 32 bits, finer in the dark.
uint packColor(vec3 color)
{
    uvec3 c = uvec3(sqrt(clamp(color, 0.0, 1.0)) * vec3(1023.0) + 0.5);
    return c.r | (c.g << 10u) | (c.b << 20u);
}

vec3 unpackColor(uint packed_)
{
    vec3 c = vec3(packed_ & 1023u, (packed_ >> 10u) & 1023u, (packed_ >> 20u) & 1023u) / 1023.0;
    return c * c;
}

uvec2 packFour(vec4 v) { return uvec2(packHalf2x16(v.xy), packHalf2x16(v.zw)); }
vec4  unpackFour(uvec2 v) { return vec4(unpackHalf2x16(v.x), unpackHalf2x16(v.y)); }

// Metres a pixel covers at a distance.
float pixelSize(float distance)
{
    float tangent = 1.0 / length(vec3(frame.viewProjection[0].y, frame.viewProjection[1].y,
                                      frame.viewProjection[2].y));
    return 2.0 * tangent * distance * frame.viewport.w;
}
