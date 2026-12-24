// Where the stones and the driftwood lie: shared by the shader that draws them (stone.vert) and the
// one that draws their shadows on the ground (contact.vert). Include cover.glsl first.

struct StonePlace
{
    bool  here;
    vec3  pick;    // random numbers for its looks
    vec3  more;
    float size;    // its longest side (m)
    vec3  shape;   // its sides as shares of that
    vec3  x;       // its own axes; y is up out of the ground
    vec3  y;
    vec3  z;
    float lift;    // of its middle above the ground (m)
};

StonePlace stonePlace(int kind, CoverSeed seed, CoverSpot spot)
{
    StonePlace stone;
    stone.here     = false;
    float presence = coverPresence(seed.rank, spot.distance);
    if (presence <= 0.0 || spot.barred || distanceToWindow(spot.p) < 34.0)
    {
        return stone;
    }
    vec3 pick = coverRandom(seed.key);
    vec3 more = coverRandom(seed.key + uvec3(0u, 0u, 1u));

    // Bigger stones have the lower ranks: the small ones are the first to go with distance.
    float beach  = beachEdge(spot.uv, spot.shore);
    float path   = coverDraw.extra.y > 0.5 ? pathEdge(spot.uv, spot.shore) : 10.0;
    float small  = 1.0 - seed.rank;
    float chance = 0.0;
    float size   = 0.0;
    vec3  shape  = vec3(1.0, mix(0.40, 0.76, pick.y), mix(0.62, 0.96, pick.z));
    float sunk   = mix(0.18, 0.46, more.x);  // how much of its height is in the ground
    if (kind == KIND_GRAVEL)
    {
        chance = smoothstep(-0.55, 0.35, beach) * (1.0 - smoothstep(0.30, 0.75, spot.depth));
        // Kicked off the path into its edges, and a few left lying on it.
        float edge = smoothstep(-0.42, -0.08, path) * (1.0 - smoothstep(-0.02, 0.26, path));
        chance     = max(chance, path < 9.0 ? max(0.50 * edge, 0.20 * (1.0 - smoothstep(-0.2, 0.0, path))) : 0.0);
        size       = mix(0.011, 0.050, small * small);
    }
    else if (kind == KIND_COBBLES)
    {
        // Washed into drifts, big ones and small ones together.
        float heaps = valueNoise(spot.uv / 2.7 + 9.0) * 0.6 + valueNoise(spot.uv / 9.0 + 71.0) * 0.5;
        chance = smoothstep(-0.5, 0.6, beach) * smoothstep(0.30, 0.85, heaps) * (1.0 - smoothstep(0.6, 1.3, spot.depth));
        // One here and there that the path was edged with.
        chance = max(chance, path < 9.0 ? 0.05 * smoothstep(-0.12, 0.04, path) * (1.0 - smoothstep(0.12, 0.32, path)) : 0.0);
        size   = 0.034 + 0.185 * pow(small, 7.0);
    }
    else if (kind == KIND_BOULDERS)
    {
        float heaps = valueNoise(spot.uv / 14.0 + 41.0) + 0.3 * (valueNoise(spot.uv / 3.1) - 0.5);
        chance = smoothstep(-0.9, 0.4, beach) * smoothstep(0.42, 0.72, heaps) * (1.0 - smoothstep(0.7, 1.3, spot.depth));
        size   = mix(0.24, 0.85, small * small * small);
        sunk   = mix(0.22, 0.45, more.x);
    }
    else
    {
        // Left where the water last stood high.
        chance = smoothstep(0.0, 0.7, beach) * smoothstep(0.3, 1.0, spot.shore) * (1.0 - smoothstep(2.6, 4.2, spot.shore));
        size   = mix(0.55, 2.3, small * small);
        shape  = vec3(1.0);
        sunk   = 0.0;
    }
    chance *= smoothstep(0.1, 0.4, coverTown(spot).x);
    if (pick.x * 0.98 >= chance)
    {
        return stone;
    }

    // Lying as the ground lies, a little askew, turned any way.
    float turn = fract(pick.x * 91.7 + more.y) * 2.0 * PI;
    vec3  up   = normalize(spot.normal + (kind == KIND_DRIFTWOOD ? 0.0 : 0.38) *
                                             (spot.round * (more.y - 0.5) + spot.along * (more.z - 0.5)));
    vec3 east  = normalize(cross(spot.along, up));
    vec3 north = cross(east, up);
    stone.here  = true;
    stone.pick  = pick;
    stone.more  = more;
    stone.size  = size * mix(0.4, 1.0, presence);
    stone.shape = shape;
    stone.x     = east * cos(turn) + north * sin(turn);
    stone.y     = up;
    stone.z     = cross(stone.x, up);
    stone.lift  = kind == KIND_DRIFTWOOD ? -0.012 : shape.y * stone.size * (0.5 - sunk);
    return stone;
}
