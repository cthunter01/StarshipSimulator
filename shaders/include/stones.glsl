// How a stone or a piece of driftwood lies: for the shader that draws it (stone.vert) and the one
// that draws its shade on the ground (contact.vert). Include cover_draw.glsl first.

struct Stone
{
    vec3  pick;   // random numbers for its looks
    vec3  more;
    vec3  shape;  // its sides, as shares of the longest
    vec3  x;      // its own axes; y is up out of the ground
    vec3  y;
    vec3  z;
    float lift;   // of its middle above the ground (m)
    float depth;  // of the ground below the water (m), negative above it
};

Stone stoneOf(int kind, CoverFoot foot)
{
    CoverInstance i    = placed[listed[gl_InstanceIndex]];
    vec2          rest = unpackHalf2x16(i.own.y);  // how much of its height is in the ground, depth
    Stone stone;
    stone.pick  = coverRandomOf(foot.who, 0u);
    stone.more  = coverRandomOf(foot.who, 1u);
    stone.depth = rest.y;
    if (kind == KIND_DRIFTWOOD)
    {
        stone.shape = vec3(1.0);
        stone.lift  = -0.012;
    }
    else
    {
        stone.shape = vec3(1.0, mix(0.40, 0.76, stone.pick.y), mix(0.62, 0.96, stone.pick.z));
        stone.lift  = stone.shape.y * foot.size * (0.5 - rest.x);
    }
    // Turned any way.
    float turn  = fract(stone.pick.x * 91.7 + stone.more.y) * 2.0 * PI;
    stone.y     = unpackUnit(i.own.x);
    vec3  east  = normalize(cross(foot.along, stone.y));
    vec3  north = cross(east, stone.y);
    stone.x     = east * cos(turn) + north * sin(turn);
    stone.z     = cross(stone.x, stone.y);
    return stone;
}
