// The ground close up and from four kilometres away: meadows, fields that fit the land they are on,
// mountainsides, and the stony shore, gravel path and puddles round a drawn lake. Include
// habitat.glsl, landscape.glsl, noise.glsl and terrain_colors.glsl first.

// What a piece of ground is made of, for lighting.
struct Ground
{
    vec3  albedo;
    vec2  slope;   // small-scale relief: d(height) / d(uv), for the normal
    float gloss;   // 0 matt .. 1 a film of water
    float puddle;  // 1 where water lies on it, flat and mirror-like
    float shade;   // light that small-scale relief keeps out (1: none)
};

// June after rain: greens that lean toward yellow or blue, some hay and barley, little bare soil.
vec3 farmColor(float pick, float shade)
{
    const vec3 PASTURE = vec3(0.098, 0.148, 0.046);
    const vec3 HAY     = vec3(0.150, 0.172, 0.062);
    const vec3 CLOVER  = vec3(0.072, 0.130, 0.048);
    const vec3 BARLEY  = vec3(0.225, 0.198, 0.092);
    const vec3 MAIZE   = vec3(0.084, 0.138, 0.042);
    const vec3 EARTH   = vec3(0.092, 0.068, 0.046);
    const vec3 STUBBLE = vec3(0.150, 0.126, 0.074);
    vec3 color = pick < 0.34   ? PASTURE
                 : pick < 0.52 ? HAY
                 : pick < 0.66 ? CLOVER
                 : pick < 0.78 ? BARLEY
                 : pick < 0.88 ? MAIZE
                 : pick < 0.94 ? EARTH
                               : STUBBLE;
    return color * (0.86 + 0.28 * shade);
}

// Fields of many sizes: big blocks of land split again and again at uneven places, the way farms
// are inherited. Returns the field's random number (x), another one (y), the distance to its nearest
// edge in metres (z) and to the nearest edge of the whole block, where the lanes run (w).
vec4 fieldAt(vec2 p, float round, out float along)
{
    const vec2 BLOCK = vec2(430.0, 390.0);
    vec2  size  = BLOCK;
    float count = max(floor(round / BLOCK.x + 0.5), 1.0);
    if (round > 0.0)
    {
        size.x = round / count;  // a whole number of blocks round the axis
    }
    // Each row of blocks is shifted, so no lane runs on for ever.
    vec2  cell = p / size;
    float row  = floor(cell.y);
    cell.x += hash12(vec2(row, 4.7));
    vec2  id    = floor(cell);
    vec2  local = fract(cell) * size;
    id.x        = round > 0.0 ? mod(id.x, count) : id.x;
    vec2  low   = vec2(0.0);
    vec2  high  = size;
    float lane  = min(min(local.x, size.x - local.x), min(local.y, size.y - local.y));
    float edge  = lane;
    float seed  = hash12(id + 0.5);
    bool  tall  = seed < 0.5;
    for (int i = 0; i < 4; ++i)
    {
        vec2 span = high - low;
        // Split the longer side, not always, and never into strips too thin to turn a tractor in.
        tall = span.x > span.y * 1.25 ? true : (span.y > span.x * 1.25 ? false : !tall);
        float length = tall ? span.x : span.y;
        if (length < 120.0 || (i > 1 && hash12(vec2(seed * 91.7, float(i))) < 0.35))
        {
            break;
        }
        float cut = (tall ? low.x : low.y) + length * mix(0.32, 0.68, hash12(vec2(seed * 37.3, float(i) + 0.5)));
        float at  = tall ? local.x : local.y;
        edge      = min(edge, abs(at - cut));
        bool over = at > cut;
        if (tall)
        {
            low.x  = over ? cut : low.x;
            high.x = over ? high.x : cut;
        }
        else
        {
            low.y  = over ? cut : low.y;
            high.y = over ? high.y : cut;
        }
        seed = hash12(vec2(seed * 53.1 + (over ? 0.37 : 0.11), float(i) + 2.5));
    }
    along = (high.x - low.x) > (high.y - low.y) ? 0.0 : 1.0;  // which way it is ploughed
    return vec4(seed, hash12(vec2(seed * 71.9, 3.1)), edge, lane);
}

// Pebbles of about `size` metres: rounded stones jumbled together. x: height above the bed (in
// stone heights), y: a random number for the stone's colour, zw: the slope of its surface.
vec4 pebbles(vec2 uv, float size)
{
    vec2  p     = uv / size;
    vec2  cell  = floor(p);
    vec2  f     = p - cell;
    float best  = 0.0;
    float pick  = 0.0;
    vec2  slope = vec2(0.0);
    for (int j = -1; j <= 1; ++j)
    {
        for (int i = -1; i <= 1; ++i)
        {
            vec2  g      = vec2(float(i), float(j));
            vec2  id     = cell + g;
            float a      = hash12(id + 0.71);
            float b      = hash12(id + 5.37);
            float c      = hash12(id + 9.13);
            vec2  centre = g + 0.5 + 0.38 * (vec2(a, b) - 0.5) * 2.0;
            vec2  d      = f - centre;
            float turn   = c * PI;
            vec2  e      = vec2(cos(turn) * d.x + sin(turn) * d.y, cos(turn) * d.y - sin(turn) * d.x);
            vec2  radii  = vec2(0.40 + 0.26 * a, 0.30 + 0.20 * b);
            vec2  q      = e / radii;
            float inside = 1.0 - dot(q, q);
            if (inside <= 0.0)
            {
                continue;
            }
            float height = sqrt(inside) * (0.55 + 0.45 * c);
            if (height > best)
            {
                best       = height;
                pick       = fract(a * 7.3 + b * 3.1 + c);
                vec2 local = -q / radii * (0.55 + 0.45 * c) / max(sqrt(inside), 0.22) * 0.5;
                slope      = vec2(cos(turn) * local.x - sin(turn) * local.y,
                                  sin(turn) * local.x + cos(turn) * local.y);
            }
        }
    }
    return vec4(best, pick, slope);
}

// Stones washed out of the hills: greys, a few browns, now and then a pale one.
vec3 stoneColor(float pick)
{
    vec3 grey = mix(vec3(0.150, 0.148, 0.142), vec3(0.265, 0.258, 0.242), fract(pick * 5.7));
    vec3 warm = vec3(0.205, 0.168, 0.128);
    vec3 pale = vec3(0.400, 0.390, 0.365);
    return pick < 0.72 ? grey : (pick < 0.93 ? mix(warm, grey, fract(pick * 17.0)) : pale);
}

// Loose stones over a finer bed, at two sizes, filtered away as they shrink under a pixel.
void stony(vec2 uv, float footprint, float big, vec3 bed, inout Ground ground, float amount)
{
    vec3  color = mix(bed, vec3(0.185, 0.178, 0.165), 0.6);
    vec2  slope = vec2(0.0);
    float shade = 0.86;
    float fine  = detail(footprint, 0.055);
    if (fine > 0.0)
    {
        vec4 grit = pebbles(uv + 11.0, 0.036);
        color     = mix(color, mix(bed * 0.55, stoneColor(grit.y), smoothstep(0.0, 0.25, grit.x)), fine);
        slope += grit.zw * 0.45 * fine;
        shade = mix(shade, 0.45 + 0.55 * smoothstep(0.0, 0.6, grit.x), fine);
    }
    float coarse = detail(footprint, 0.30);
    if (coarse > 0.0 && big > 0.0)
    {
        vec4  stone = pebbles(uv, 0.17);
        // Not every place has a big stone in it.
        float here  = step(1.0 - big, fract(stone.y * 13.7)) * smoothstep(0.05, 0.22, stone.x) * coarse;
        color       = mix(color, stoneColor(stone.y), here);
        slope       = mix(slope, stone.zw * 0.8, here);
        shade       = mix(shade, 0.60 + 0.40 * smoothstep(0.0, 0.5, stone.x), here);
    }
    ground.albedo = mix(ground.albedo, color, amount);
    ground.slope  = mix(ground.slope, slope, amount);
    ground.shade  = mix(ground.shade, shade, amount);
}

// The land's surface. n: its normal; height: above the datum (m); shore: signed distance to the
// nearest shore (m); depth: how far below the water level it lies (m).
// The promenade along the windows: flagstones in staggered rows with a darker course now and then,
// and a kerb where the grass begins. How much of it there is here, 0 to 1.
float promenade(vec2 uv, float fromGlass, float footprint, inout vec3 albedo)
{
    float wide  = promenadeWidth();
    float paved = clamp((wide - fromGlass) / max(footprint, 0.03) + 0.5, 0.0, 1.0);
    if (paved <= 0.0)
    {
        return 0.0;
    }
    vec2  slabs = uv / vec2(1.05, 1.6);
    slabs.y += 0.43 * mod(floor(slabs.x), 2.0) + 0.11 * hash12(vec2(floor(slabs.x), 3.0));
    vec2  cell  = floor(slabs);
    vec2  in_   = fract(slabs) * vec2(1.05, 1.6);
    float edge  = min(min(in_.x, 1.05 - in_.x), min(in_.y, 1.6 - in_.y));
    float joint = detail(footprint, 0.5) * (1.0 - smoothstep(0.006, 0.006 + max(footprint, 0.012), edge));
    float tone  = mix(0.5, hash12(cell), detail(footprint, 1.3));
    float grain = mix(0.5, valueNoise(uv * 23.0), detail(footprint, 0.06)) +
                  0.5 * (mix(0.5, valueNoise(uv / 0.31), detail(footprint, 0.4)) - 0.5);
    vec3  stone = STONE * (0.74 + 0.22 * tone + 0.16 * (grain - 0.5)) * (1.0 - 0.55 * joint);
    // The darker course, every ninth row, and the kerb.
    float course = step(8.0, mod(cell.x, 9.0)) * detail(footprint, 2.0);
    stone *= 1.0 - 0.30 * course;
    stone *= 1.0 - 0.22 * smoothstep(wide - 0.32, wide - 0.28, fromGlass) * detail(footprint, 0.4);
    albedo = mix(albedo, stone, paved);
    return paved;
}

// How much ground a pixel covers, for features that are not too fine for it when it is seen aslant.
// Along the line of sight a pixel then covers many times what it does across it, and going by the
// longer way leaves a meadow a hundred paces off as smooth as paint.
float aslant(vec2 uv)
{
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    return max(sqrt(abs(dx.x * dy.y - dx.y * dy.x)), 0.22 * length(fwidth(uv)));
}

// What grows in a meadow, stand by stand: tall grass gone to seed, clover, damp dark tufts, thin
// dry patches. Returns the colour to multiply by; relief: how the stands' tops lean the light.
vec3 meadowStands(vec2 uv, float footprint, out vec2 relief)
{
    vec3  wide  = gradientNoise(uv / 3.7 + 1.7);
    vec3  close = gradientNoise(uv / 1.45 + 9.1);
    float a     = detail(footprint, 3.6);
    float b     = detail(footprint, 1.4);
    relief      = 0.34 / 3.7 * a * wide.yz + 0.17 / 1.45 * b * close.yz;
    float tall  = a * wide.x + 0.55 * b * close.x;                                 // about -1 .. 1
    float kind  = a * gradientNoise(uv.yx / vec2(5.3, 4.1) + 23.0).x;              // seed heads or clover
    vec3  tint  = mix(vec3(1.0), vec3(1.20, 1.05, 1.02), smoothstep(0.08, 0.42, kind));
    tint        = mix(tint, vec3(0.80, 0.92, 0.92), smoothstep(0.08, 0.42, -kind));
    return tint * (1.0 + 0.40 * tall);
}

Ground landGround(vec2 uv, vec3 p, vec3 n, float height, float woods, float wetness, float shore,
                  float depth)
{
    float footprint = length(fwidth(uv));
    float steep     = 1.0 - clamp(dot(n, localUp(p)), 0.0, 1.0);
    float slope     = sqrt(max(1.0 / max((1.0 - steep) * (1.0 - steep), 1e-3) - 1.0, 0.0));  // rise / run
    float broad     = landNoise(uv, p, 260.0);
    float middling  = landNoise(uv, p, 31.0);
    float small     = landNoise(uv, p, 6.5);

    // Grass that nobody ploughs: greener in the hollows, yellower on dry backs.
    const vec3 GRASS = vec3(0.088, 0.132, 0.045);
    const vec3 DRY   = vec3(0.142, 0.148, 0.064);
    const vec3 DAMP  = vec3(0.062, 0.104, 0.036);
    vec3 grass = mix(GRASS, DRY, smoothstep(0.35, 0.8, 0.6 * broad + 0.4 * middling));
    grass      = mix(grass, DAMP, smoothstep(0.5, 0.95, wetness) * (0.4 + 0.5 * middling));
    grass *= 0.86 + 0.28 * small;
    vec2 stands;
    grass *= meadowStands(uv, aslant(uv), stands);

    // Fields on the gentle land, gently out of true with the grid they were measured on.
    vec2  warp   = landRunsRound() ? vec2(fbm3(p / 700.0), fbm3(p / 700.0 + 7.3))
                                   : vec2(fbm2(uv / 700.0), fbm2(uv / 700.0 + 7.3));
    vec2  warped = uv + 190.0 * (warp - 0.5) + 5.0 * (vec2(middling, landNoise(uv, p + 91.0, 37.0)) - 0.5);
    float ploughed;
    vec4  field  = fieldAt(warped, landRunsRound() ? habitat.band.y : 0.0, ploughed);
    vec3  crop   = farmColor(field.x, field.y);
    crop *= 0.90 + 0.20 * landNoise(uv, p, 17.0);
    crop *= 0.94 + 0.12 * small;
    if (field.x > 0.66)
    {
        float across = ploughed > 0.5 ? warped.x : warped.y;
        float rows   = 0.5 + 0.5 * sin(across * (2.0 * PI / 0.9));
        crop *= 1.0 - 0.22 * detail(footprint, 0.9) * rows;
        // Tramlines, where the machines go.
        float tram = abs(fract(across / 21.0) - 0.5) * 21.0;
        crop *= 1.0 - 0.22 * detail(footprint, 2.4) * (1.0 - smoothstep(0.3, 0.9, abs(tram - 0.9)));
    }
    float tilled = (1.0 - smoothstep(0.16, 0.27, slope + 0.05 * (middling - 0.5))) *
                   (1.0 - smoothstep(48.0, 80.0, height + 24.0 * (broad - 0.5))) *
                   smoothstep(34.0, 58.0, shore + 14.0 * (middling - 0.5));
    // Between fields: grass banks, hedges on some, and gravel lanes round the blocks.
    float hedged = smoothstep(0.42, 0.5, landNoise(uv, p + 37.0, 120.0));
    float width  = 1.5 + 1.6 * small;
    float cover  = clamp((width - field.z) / max(footprint, 0.4) + 0.5, 0.0, 1.0) *
                  min(1.0, 2.0 * width / max(footprint, 1e-3));
    crop         = mix(crop, mix(grass, HEDGE * vec3(1.05, 1.0, 1.0), hedged), cover);
    float laneAt = abs(field.w - 4.2);
    float lane   = clamp((1.5 - laneAt) / max(footprint, 0.3) + 0.5, 0.0, 1.0) *
                 min(1.0, 3.0 / max(footprint, 1e-3)) * step(0.35, hash12(floor(warped / 700.0)));
    crop         = mix(crop, vec3(0.195, 0.180, 0.150), lane * 0.75);
    vec3 color   = mix(grass, crop, tilled);

    // Mountainsides: pasture thinning into scree and rock where it is steep.
    float high  = smoothstep(90.0, 230.0, height + 70.0 * (broad - 0.5));
    vec3  alp   = mix(grass, vec3(0.092, 0.100, 0.052), high);
    color       = mix(color, alp, (1.0 - tilled) * high);
    // (A floor that leans by itself, a sphere's or a torus's, keeps its turf on it.)
    float bare  = rockBare(slope - 0.75 * floorLean(p) + 0.10 * high, p);
    if (bare > 0.0)
    {
        float strata = valueNoise3(vec3(p.xy / 60.0, p.z / 60.0) + vec3(0.0, 0.0, length(p.xy) / 5.5));
        float crack  = fbm3(p / 9.0);
        vec3  rock   = mix(vec3(0.098, 0.094, 0.088), vec3(0.205, 0.196, 0.178), strata) * (0.62 + 0.76 * crack);
        rock         = mix(rock, vec3(0.060, 0.072, 0.034), 0.45 * smoothstep(0.55, 0.75, middling));  // moss
        color        = mix(color, rock, bare);
    }

    // Woods: the floor under them close by, their canopy from far away.
    float forest = smoothstep(0.3, 0.7, woods);
    vec3  canopy = FOREST * vec3(0.92, 0.86, 0.80) * (0.62 + 0.76 * mix(0.5, landNoise(uv, p, 10.0), detail(footprint, 10.0)));
    vec3  floorColor = mix(vec3(0.052, 0.042, 0.026), vec3(0.036, 0.056, 0.022), smoothstep(0.35, 0.7, small));
    color        = mix(color, mix(floorColor, canopy, smoothstep(0.35, 2.2, footprint)), forest);

    Ground ground;
    ground.albedo = seasoned(color);
    ground.slope  = stands * (1.0 - tilled) * (1.0 - bare) * (1.0 - forest);
    ground.gloss  = 0.0;
    ground.puddle = 0.0;
    ground.shade  = 1.0;

    // Uneven turf, clump by clump.
    float paved = promenade(uv, distanceToWindow(p), footprint, ground.albedo);
    float turf  = detail(footprint, 0.7) * (1.0 - bare) * (1.0 - paved);
    if (turf > 0.0)
    {
        vec3 clump   = gradientNoise(uv / 0.62);
        vec3 tuft    = gradientNoise(uv / 0.21 + 5.3);
        float fine   = detail(footprint, 0.25);
        ground.slope += turf * (0.13 / 0.62 * clump.yz + fine * 0.035 / 0.21 * tuft.yz);
        ground.albedo *= 1.0 + turf * 0.42 * clump.x + fine * 0.40 * tuft.x;
        ground.shade   = 1.0 - turf * 0.16 * (1.0 - clump.x) ;
    }
    return ground;
}

// Round a drawn lake: the stony beach, wet where the waves reach, the lake bed, and the gravel
// path with puddles in its hollows. rough: the depth from the height map; shore as above.
void shoreGround(vec2 uv, vec3 p, float shore, float depth, float path, inout Ground ground)
{
    float footprint = length(fwidth(uv));
    float wander    = valueNoise(uv / 9.0) + 0.5 * valueNoise(uv / 2.3);  // 0 .. 1.5
    // The beach: a strip whose width comes and goes, stones first, then grit, then turf.
    float width = mix(0.9, 5.2, smoothstep(0.35, 1.15, wander));
    // Waves wash stones along a shore, not up a bank: nothing of it lies high over the water.
    float low   = 1.0 - smoothstep(0.75, 1.35, -depth + 0.5 * (wander - 0.75));
    float edge  = width - shore + 0.8 * (valueNoise(uv / 0.45) - 0.5);
    float beach = smoothstep(-0.25, 0.45, edge) * low;
    if (beach > 0.0)
    {
        vec3 bed  = mix(vec3(0.150, 0.136, 0.108), vec3(0.075, 0.074, 0.052), smoothstep(0.3, 2.6, depth));
        float big = mix(0.35, 0.75, smoothstep(0.4, 1.0, valueNoise(uv / 3.1)));
        stony(uv, footprint, big * (1.0 - smoothstep(1.0, 3.5, depth)), bed, ground, beach);
        float silt    = smoothstep(0.9, 3.2, depth);
        ground.albedo = mix(ground.albedo, bed * (0.8 + 0.4 * valueNoise(uv / 2.2)), silt);
        // Algae on what is always under water.
        ground.albedo = mix(ground.albedo, ground.albedo * vec3(0.62, 0.70, 0.42), smoothstep(0.05, 0.6, depth));
    }
    // Soaked by the lake itself: dark and shining to just above the waterline.
    float lap    = 0.45 + 0.35 * valueNoise(uv / 1.7);
    float soaked = (1.0 - smoothstep(0.0, lap, shore)) * beach;

    if (path > 0.0)
    {
        float across = shore - SHORE_PATH;
        float ragged = 0.35 * (valueNoise(uv / 0.8) - 0.5) + 0.22 * (valueNoise(uv / 0.23) - 0.5);
        float on     = 1.0 - smoothstep(-0.16, 0.16, abs(across) + ragged - SHORE_PATH_HALF_WIDTH);
        on *= path * min(1.0, 2.0 * SHORE_PATH_HALF_WIDTH / max(footprint, 1e-3));
        if (on > 0.0)
        {
            // Worn into two hollows by feet and barrows, with a grassy spine here and there.
            float hollow = smoothstep(0.42, 0.10, abs(abs(across) - 0.42));
            stony(uv, footprint, 0.10, vec3(0.170, 0.152, 0.122), ground, on);
            float spine   = smoothstep(0.62, 0.8, valueNoise(uv / 1.9)) * (1.0 - smoothstep(0.05, 0.22, abs(across)));
            ground.albedo = mix(ground.albedo, vec3(0.084, 0.130, 0.042), 0.8 * spine * on);
            float low     = 0.62 * valueNoise(uv / 1.35 + 3.7) + 0.26 * valueNoise(uv / 0.42) + 0.30 * hollow;
            float full    = 1.02 - 0.34 * habitat.weather.z;
            ground.puddle = smoothstep(full, full + 0.035, low) * on * detail(footprint, 0.6) *
                            smoothstep(0.3, 0.6, habitat.weather.z);
            soaked        = max(soaked, smoothstep(full - 0.16, full, low) * on);
        }
    }
    ground.gloss = max(ground.gloss, soaked);
}

// Rain on all of it: darker, for ground that soaks water up, and with a film on what does not.
void wetGround(float forest, inout Ground ground)
{
    float wet     = max(habitat.weather.z, ground.gloss);
    // Soil and stone drink the water and darken; leaves shed it and hardly change.
    float leafy   = smoothstep(1.15, 1.45, ground.albedo.g / max(ground.albedo.r, 1e-4));
    float porous  = 1.0 - mix(0.42, 0.14, leafy) * wet;
    ground.albedo = pow(max(ground.albedo, vec3(1e-4)), vec3(1.0 + 0.10 * wet)) * porous;
    ground.albedo = mix(ground.albedo, ground.albedo * vec3(0.52, 0.50, 0.46), ground.puddle);
    ground.gloss  = max(ground.gloss, 0.14 * habitat.weather.z * (1.0 - forest));
    ground.slope *= 1.0 - ground.puddle;
    ground.shade  = mix(ground.shade, 1.0, ground.puddle);
}
