// What a town lays on its ground: lawns, setts in the streets, flagstones on the squares. Stones and
// stains both close up on themselves round the habitat (ring_noise.glsl). Include landscape.glsl,
// noise.glsl and terrain_colors.glsl first.
#include "ring_noise.glsl"

// How much of a pixel lies in a joint of half this width (m), gap metres from its edge.
float jointed(float gap, float halfWide, float footprint)
{
    float blur = max(footprint, 0.003);
    return (1.0 - smoothstep(-0.5 * blur, 0.5 * blur, gap)) * min(1.0, 2.0 * halfWide / blur);
}

// Stones laid by hand in rows: flags on the squares, setts in the streets. size: of the largest
// (m); least: the shortest, as a share of it; joint: half the width between two (m). Returns the
// stone's own three random numbers and, in w, how much of the pixel is joint. from: where in the
// stone, -1 .. 1; gap: how far from its nearest edge (m), which lies the way of toward.
vec4 laidStone(vec2 uv, vec2 size, float least, float joint, float footprint, out vec2 from, out float gap, out vec2 toward)
{
    float row     = floor(uv.y / size.y);
    float lengthM = size.x * mix(least, 1.0, hash12(vec2(row, 3.7)));  // every row has its own
    float round_  = 2.0 * PI * landscape.heights.w;                    // a whole number of them go round
    float count   = max(floor(round_ / lengthM + 0.5), 1.0);
    lengthM       = round_ / count;
    float at      = uv.x / lengthM + 5.0 * hash12(vec2(row, 8.1));
    from          = 2.0 * vec2(fract(at), uv.y / size.y - row) - 1.0;
    vec2  edges   = (0.5 - 0.5 * abs(from)) * vec2(lengthM, size.y);
    toward        = edges.x < edges.y ? vec2(sign(from.x), 0.0) : vec2(0.0, sign(from.y));
    // Edges have been chipped and worn, none of them is a ruled line.
    gap = min(edges.x, edges.y) - joint;
    gap += footprint < 0.03 ? 0.35 * joint * (2.0 * evenNoise(uv / 0.031) - 1.0) : 0.0;
    float own = hash12(vec2(mod(floor(at), count), row));
    return vec4(own, fract(own * 17.3), fract(own * 91.7), jointed(gap, joint, footprint));
}

// The squares: slabs of one quarry but not of one bed, trodden, stained and swept, moss in the
// joints where nobody walks. edge: how far inside the paving (m). lean: how the surface slopes.
vec3 flagstones(vec2 uv, float edge, float footprint, out vec2 lean)
{
    vec2  from;
    vec2  toward;
    float gap;
    vec4  slab  = laidStone(uv, vec2(1.10, 0.60), 0.62, 0.0055, footprint, from, gap, toward);
    vec3  own   = mix(vec3(0.5), slab.xyz, detail(footprint, 0.8));
    float fine  = detail(footprint, 0.012);
    float pores = detail(footprint, 0.07);
    float worn  = ringNoise(uv, 2.7, 3);
    float spots = ringNoise(uv, 0.52, 9);
    vec3  waves = pores > 0.0 ? ringGradient(uv, 0.19, 11 + int(31.0 * slab.x)) : vec3(0.0);
    float tone  = 0.985 + 0.22 * (own.x - 0.5) + 0.26 * (worn - 0.5) * detail(footprint, 2.7) + 0.20 * (spots - 0.5) * detail(footprint, 0.5) + 0.10 * pores * waves.x;
    tone += pores > 0.0 ? 0.22 * pores * (evenNoise(uv / 0.045 + 7.0) - 0.5) : 0.0;
    tone += fine > 0.0 ? 0.30 * fine * (evenNoise(uv / 0.0085) - 0.5) : 0.0;
    // Dirt gathers toward the joints and along the walls.
    tone *= 1.0 - 0.17 * detail(footprint, 0.09) * exp(-max(gap, 0.0) / 0.028);
    tone *= 1.0 - 0.14 * exp(-max(edge, 0.0) / 0.45);
    vec3  stone = FLAGS * mix(vec3(1.05, 1.0, 0.92), vec3(0.95, 1.0, 1.06), own.y) * tone;
    float mossy = smoothstep(0.52, 0.74, worn + 0.35 * (spots - 0.5) + 0.25 * exp(-max(edge, 0.0) / 0.8));
    vec3  filled = mix(vec3(0.088, 0.078, 0.062), vec3(0.052, 0.064, 0.026), mossy);
    // None lies quite level, and all are rounded where feet and frost have been at their edges.
    float arris = detail(footprint, 0.035) * (1.0 - smoothstep(0.0, 0.016, gap));
    lean = 0.024 * (own.yz - 0.5) * detail(footprint, 0.3) + 0.022 * pores * waves.yz -
           0.30 * arris * toward;
    return mix(stone, filled, 0.85 * slab.w);
}

// The streets: small stones with round heads, in rows that wander a little.
vec3 setts(vec2 uv, float footprint, out vec2 lean)
{
    vec2  from;
    vec2  toward;
    float gap;
    vec2  laid  = uv + 0.05 * (vec2(ringNoise(uv, 1.7, 5), ringNoise(uv, 1.7, 6)) - 0.5);
    vec4  sett  = laidStone(laid, vec2(0.24, 0.17), 0.70, 0.007, footprint, from, gap, toward);
    vec3  own   = mix(vec3(0.5), sett.xyz, detail(footprint, 0.22));
    float fine  = detail(footprint, 0.012);
    float worn  = ringNoise(uv, 2.3, 14);
    float tone  = 1.0 + 0.44 * (own.x - 0.5) + 0.26 * (worn - 0.5) * detail(footprint, 2.3);
    tone += fine > 0.0 ? 0.34 * fine * (evenNoise(uv / 0.0085) - 0.5) : 0.0;
    tone *= 1.0 - 0.25 * detail(footprint, 0.06) * exp(-max(gap, 0.0) / 0.014);
    vec3  stone = COBBLE * mix(vec3(1.05, 0.995, 0.93), vec3(0.965, 1.0, 1.04), own.y) * tone;
    vec3  filled = mix(vec3(0.075, 0.066, 0.052), vec3(0.046, 0.055, 0.024), smoothstep(0.60, 0.80, worn));
    float round_ = detail(footprint, 0.09);
    lean = round_ * (0.05 * (own.yz - 0.5) - 0.42 * from * from * from);
    return mix(stone, filled, 0.85 * sett.w);
}

// footprint: metres per pixel (length(fwidth(uv)), taken in uniform control flow). lean: how the
// paving's own relief slopes, along uv (m per m).
// town: from townGround() (town_ground.glsl).
vec3 townAlbedo(vec3 land, vec2 uv, vec4 town, float footprint, out vec2 lean)
{
    lean = vec2(0.0);
    vec3  lawn      = LAWN * (0.85 + 0.3 * ringNoise(uv, 7.0, 7)) *
                (1.0 + 0.25 * detail(footprint, 0.5) * (valueNoise(uv / 0.4) - 0.5));
    // Close by a lawn is blades and tufts, with the old thatch showing between them.
    float close = detail(footprint, 0.055) * smoothstep(0.15, 0.3, town.z);
    if (close > 0.0)
    {
        float blades = valueNoise(uv * vec2(61.0, 97.0)) + valueNoise(uv.yx * vec2(53.0, 89.0) + 9.0);
        float tufts  = valueNoise(uv / 0.13 + 5.3) + valueNoise(uv / 0.31 + 2.1);
        lawn *= mix(vec3(1.0), vec3(0.95, 0.86, 0.80) * (0.40 + 0.38 * blades + 0.22 * tufts), close);
    }
    vec3 color = mix(land, weathered(lawn), smoothstep(0.15, 0.7, town.z));

    float edge  = max(0.05, 0.75 * footprint);
    float paved = 1.0 - smoothstep(-edge, edge, town.x);
    if (paved <= 0.0)
    {
        return color;
    }
    // Setts in the streets, flagstones on the squares and the river front.
    float square = smoothstep(0.3, 0.7, town.y);
    vec2  leans  = vec2(0.0);
    vec3  paving = vec3(0.0);
    if (square < 1.0)
    {
        paving = setts(uv, footprint, lean);
    }
    if (square > 0.0)
    {
        paving = mix(paving, flagstones(uv, -town.x, footprint, leans), square);
        lean   = mix(lean, leans, square);
    }
    // A kerb along street edges.
    paving *= 1.0 - 0.3 * (1.0 - smoothstep(0.3, 0.7, town.y)) * smoothstep(-0.45, -0.15, town.x);
    // Wet paving is darker and shinier than wet grass.
    paving *= 1.0 - (0.45 * habitat.weather.z);
    lean *= paved;
    return mix(color, paving, paved);
}

vec3 townAlbedo(vec3 land, vec2 uv, vec4 town, float footprint)
{
    vec2 lean;
    return townAlbedo(land, uv, town, footprint, lean);
}
