// Noise laid out by the distance round the habitat that closes up on itself there. What goes by that
// distance as it is has a seam where it starts again from nothing: a straight line across the whole
// habitat, and somebody always stands there. uv: metres round and along; size: how wide a cell is
// (m; stretched a little, for a whole number of them to go round). Include landscape.glsl and
// noise.glsl first.
#ifndef RING_NOISE_GLSL
#define RING_NOISE_GLSL

// The whole number of cells that go round, and where among them uv is.
int ringCells(vec2 uv, float size, out vec2 at)
{
    float round_ = 2.0 * PI * landscape.heights.w;
    float cells  = max(floor(round_ / size + 0.5), 1.0);
    at           = vec2(uv.x * cells / round_, uv.y / size);
    return int(cells);
}

// The values at a cell's four corners: (0, 0), (1, 0), (0, 1), (1, 1).
vec4 ringCorners(ivec2 i, int cells, int seed)
{
    int left  = i.x - cells * int(floor(float(i.x) / float(cells))) + 977 * seed;
    int right = left + 1 - 977 * seed == cells ? 977 * seed : left + 1;
    return vec4(cellValue(ivec2(left, i.y)), cellValue(ivec2(right, i.y)), cellValue(ivec2(left, i.y + 1)),
                cellValue(ivec2(right, i.y + 1)));
}

// Like evenNoise: 0 .. 1.
float ringNoise(vec2 uv, float size, int seed)
{
    vec2  at;
    int   cells = ringCells(uv, size, at);
    ivec2 i     = ivec2(floor(at));
    vec2  f     = at - vec2(i);
    vec2  u     = f * f * (3.0 - 2.0 * f);
    vec4  v     = ringCorners(i, cells, seed);
    return mix(mix(v.x, v.y, u.x), mix(v.z, v.w, u.x), u.y);
}

// Like evenGradient: x: about -0.7 .. 0.7, yz: its slope, per cell.
vec3 ringGradient(vec2 uv, float size, int seed)
{
    vec2  at;
    int   cells = ringCells(uv, size, at);
    ivec2 i     = ivec2(floor(at));
    return gradientFrom(ringCorners(i, cells, seed), at - vec2(i));
}

#endif
