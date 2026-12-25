// The look of bare rock (rock.glsl), pixel by pixel: the normal its ledges and joints give it, and
// what has settled on it. Include rock.glsl, terrain_colors.glsl and land.glsl first.

// The small blocks do not lie as the big ones do: what turns q for them.
const mat3 ROCK_SMALL = mat3(0.0, 1.0, 0.6, 0.8, 0.0, 0.0, 0.6, 0.6, 1.3);

// One size of block and how it leans the surface. frame: how q is turned for it; outward: the way
// the ground falls, on its plan; steep: how fast. Returns the slopes of how far the rock stands out,
// along the slope's foot (x) and outward (y), per metre of plan.
vec2 rockLean(vec3 q, mat3 turn, vec3 offset, vec2 outward, float steep, float size, float footprint, out RockBlock here)
{
    float run    = 1.0 / max(steep, 0.6);
    float step   = max(1.4 * footprint, 0.018);
    float down   = step / sqrt(1.0 + steep * steep);
    float soft   = 1.6 * footprint;
    vec2  side   = vec2(-outward.y, outward.x);
    vec2  jointed = rockJointed(turn, outward, steep);
    here             = rockBlock(turn * q + offset, run, size, soft, jointed);
    RockBlock beside = rockBlock(turn * (q + vec3(side * step, 0.0)) + offset, run, size, soft, jointed);
    RockBlock below  = rockBlock(turn * (q + vec3(outward, -steep) * down) + offset, run, size, soft, jointed);
    // Over the edge of a block is another one: a step, which the joint's shade shows, not a slope.
    return vec2(abs(beside.pick - here.pick) < 1e-4 ? (beside.stands - here.stands) / step : 0.0,
                abs(below.pick - here.pick) < 1e-4 ? (below.stands - here.stands) / down : 0.0);
}

// Lichen grows in round crusts with scalloped edges, a colony at a time. size: across the largest (m).
// Returns how much of this spot one covers, and a random number for its kind.
vec2 rockLichen(vec3 q, float size, float many)
{
    vec3  at    = q / size;
    vec3  cell  = floor(at);
    float kind  = hash13(cell + 5.0);
    float here  = hash13(cell + 71.0);
    vec3  heart = 0.36 + 0.28 * vec3(here, fract(here * 17.3), fract(here * 41.9));
    float reach = (0.16 + 0.20 * fract(kind * 9.7)) * step(kind, many);
    float edge  = distance(at - cell, heart) + 0.16 * (valueNoise3(q / (0.11 * size)) - 0.5);
    float rim   = smoothstep(reach, reach - 0.05, edge);
    return vec2(rim * (0.62 + 0.38 * smoothstep(0.0, reach, edge)), fract(kind * 31.0));
}

// How much of the light from one way reaches rock in the shade of its own ledges. light: toward it,
// (round, along, up); stands: how far the small one of its blocks stands out here (rockGround). The
// ray is followed over the slope as it is without them.
float rockShadow(vec3 q, vec2 slope, vec3 light, float stands)
{
    float steep   = max(length(slope), 1e-3);
    vec2  outward = -slope / steep;
    vec2  side    = vec2(-outward.y, outward.x);
    float run     = 1.0 / max(steep, 0.6);
    q             = rockPlace(q);
    vec2  jointed = rockJointed(mat3(1.0), outward, steep);
    float back    = 0.62 * rockBlock(q + 63.0, run, 2.9, 0.06, jointed).stands;  // the buttress under it
    float start   = max(stands + back, -0.28);
    float along   = dot(light.xy, side);
    float leaving = dot(light.xy, outward) + light.z * run;  // how fast it gets clear of the slope
    float lit     = 1.0;
    float t       = 0.06;
    for (int i = 0; i < 4 && lit > 0.0; ++i)
    {
        vec3  at    = q + vec3(side * along * t - outward * run * light.z * t, light.z * t);
        // (Within a hand's breadth it is the same buttress.)
        back        = i < 2 ? back : 0.62 * rockBlock(at + 63.0, run, 2.9, 0.06, jointed).stands;
        float under = max(rockBlock(at, run, 0.95, 0.06, jointed).stands + back, -0.28) - (start + leaving * t);
        lit         = min(lit, 1.0 - smoothstep(-0.02, 0.05 + 0.22 * t, under));
        t *= 2.4;
    }
    return lit;
}

// q: metres round, along and up; slope: d(height) / d(round, along); bare: how much of this is rock;
// above: over the water (m). Paints the ground and returns its normal, (round, along, up).
// stands: how far the block here stands out (m).
vec3 rockGround(vec3 q, vec3 p, vec2 slope, float bare, float above, float footprint, inout Ground ground, out float stands)
{
    q             = rockPlace(q);
    float steep   = max(length(slope), 1e-3);
    vec2  outward = -slope / steep;
    vec2  side    = vec2(-outward.y, outward.x);

    RockBlock big;
    RockBlock small;
    float     showBig   = detail(footprint, 1.6);
    float     showSmall = detail(footprint, 0.24);
    vec2      lean      = vec2(0.0);
    big   = RockBlock(0.0, 0.25, 1.0, 1.0, 0.5, 0.5);
    small = big;
    if (showBig > 0.0)
    {
        lean += showBig * rockLean(q, mat3(1.0), vec3(0.0), outward, steep, 0.95, footprint, big);
    }
    if (showSmall > 0.0)
    {
        lean += 0.55 * showSmall * rockLean(q, ROCK_SMALL, vec3(40.0), outward, steep, 0.24, footprint, small);
    }
    stands = big.stands;
    // Weathering: rough to the touch, in three dimensions like the rest. Pits and grains of three
    // sizes, and hairlines where frost has begun on it.
    float showGrain = detail(footprint, 0.12);
    float grain     = 0.5;
    float speckle   = 0.5;
    float hairline  = 0.0;
    if (showGrain > 0.0)
    {
        vec3  worn = q + 0.05 * vec3(valueNoise3(q / 0.21), valueNoise3(q / 0.21 + 7.0), valueNoise3(q / 0.21 + 13.0));
        vec3  g    = worn / 0.047;
        float fine = detail(footprint, 0.04);
        float pits = valueNoise3(g);
        float dust = mix(0.5, valueNoise3(worn / 0.0165 + 5.0), fine);
        speckle    = mix(0.5, valueNoise3(q / 0.0068 + 3.0), detail(footprint, 0.014));
        grain      = mix(0.5, 0.40 * valueNoise3(worn / 0.145 + 3.0) + 0.32 * pits + 0.28 * dust, showGrain);
        float vein = abs(valueNoise3(worn / vec3(0.34, 0.34, 0.21) + 40.0) - 0.5) + 0.35 * abs(dust - 0.5);
        hairline   = fine * (1.0 - smoothstep(0.004, 0.020 + 1.2 * footprint, vein));
        lean += showGrain * 0.42 * (vec2(valueNoise3(g + vec3(side, 0.0) * 0.5), valueNoise3(g + vec3(outward, -steep) * 0.5)) - pits);
    }
    lean = clamp(lean, vec2(-1.6), vec2(1.6));
    float rise   = max(1.0 + lean.y, -0.30);
    vec3  normal = normalize(vec3(outward * steep - side * lean.x * steep, rise));

    // Grey stone in warmer and colder beds, rust along the joints, pale and black lichen, and dark
    // streaks where water comes down over it.
    float patches = valueNoise3(q / 2.7);
    float bed     = mix(0.5, big.bed, showBig);
    vec3  stone   = mix(vec3(0.070, 0.070, 0.070), vec3(0.160, 0.150, 0.132), clamp(0.30 + 0.30 * (bed - 0.5) + 0.95 * (patches - 0.30), 0.0, 1.2));
    stone *= 1.0 + 0.16 * showBig * (big.pick - 0.5) + 0.16 * showSmall * (small.pick - 0.5) + 1.10 * (grain - 0.5) + 0.55 * (speckle - 0.5);
    stone *= 1.0 - 0.55 * hairline;
    // (Most of what follows is found only here and there: it is looked for only where it can be.)
    float rust    = pow(1.0 - big.crack, 3.0) * showBig;
    if (rust > 0.02)
    {
        stone = mix(stone, vec3(0.200, 0.135, 0.078), 0.55 * rust * smoothstep(0.5, 0.8, valueNoise3(q / 1.9 + 5.0)));
    }
    float seep    = smoothstep(0.45, 0.65, valueNoise3(vec3(q.xy / 5.5 + 3.0, q.z / 30.0)));
    seep          = seep > 0.0 ? seep * smoothstep(0.58, 0.74, valueNoise3(vec3(q.xy / 0.8, q.z / 7.0))) : 0.0;
    // Lichen: pale grey-green crusts, some white, some black, here and there an orange one.
    float crusts  = detail(footprint, 0.05);
    float colony  = smoothstep(0.42, 0.72, valueNoise3(q / 1.5 + 9.0)) * (1.0 - seep);
    float covered = 0.0;
    float sort    = 0.5;
    if (crusts > 0.0 && colony > 0.0)
    {
        vec2 large = rockLichen(q, 0.27, 0.75 * colony);
        vec2 tiny  = rockLichen(q + 7.7, 0.095, 0.62 * colony);
        covered    = large.x > tiny.x ? large.x : tiny.x;
        sort       = large.x > tiny.x ? 0.72 * large.y : tiny.y;
    }
    vec3 kind = sort > 0.94 ? vec3(0.250, 0.150, 0.045) : (sort > 0.70 ? stone * 0.42 : mix(vec3(0.190, 0.200, 0.150), vec3(0.255, 0.250, 0.225), sort / 0.7));
    stone     = mix(stone, kind * (0.70 + 0.60 * speckle), 0.62 * covered * crusts);
    stone     = mix(stone, vec3(0.190, 0.192, 0.162), 0.20 * colony * (1.0 - 0.6 * crusts));
    stone         = mix(stone, stone * vec3(0.44, 0.43, 0.40), 0.62 * seep);

    // Shade in the joints and under the ledges, where the sky does not reach in: what is too fine for
    // the occlusion pass (ao.frag), which does the rest.
    float hollow = mix(1.0, 0.86 + 0.14 * smoothstep(0.05, 0.55, big.pick), showBig) * mix(1.0, 0.22 + 0.78 * big.crack, showBig) * mix(1.0, 0.58 + 0.42 * big.foot, showBig) *
                   mix(1.0, 0.62 + 0.38 * small.crack, showSmall);
    hollow       = max(hollow, 0.36);

    // Soil, moss and turf on the ledges, wherever it is level enough to hold them; more of it where
    // the slope is easier.
    float level  = clamp(normal.z, 0.0, 1.0);
    float damp   = 1.0 - smoothstep(0.6, 4.0, above);
    float ledge  = 0.55 * level + 0.50 * mix(level, big.tread, showBig);
    float hold   = 0.0;
    if (ledge > 0.215)  // or no noise can bring it to where anything holds
    {
        hold = smoothstep(0.62, 0.90, ledge + 0.55 * (valueNoise3(q / 0.45) - 0.5) + 0.35 * (valueNoise3(q / 1.7 + 8.0) - 0.62));
    }
    if (hold > 0.0)
    {
        // Not on every ledge, nor all along one: rain sweeps some of them clean.
        float settled = smoothstep(0.34, 0.56, valueNoise3(q * vec3(0.55, 0.55, 0.9) + 31.0) + 0.25 * (valueNoise3(q / 0.38 + 4.0) - 0.5));
        hold *= mix(0.12, 1.0, settled);
    }
    float far    = 1.0 - showBig;  // where the ledges are too small to see, their share of it
    float green  = 0.92 * mix(hold, 0.24, far) * smoothstep(0.10, 0.45, above + 0.3 * patches);
    // Moss creeps down the damp faces near the water too.
    float creep  = damp > 0.0 ? damp * smoothstep(0.55, 0.75, valueNoise3(q / 0.9 + 21.0)) * smoothstep(0.15, 0.6, above) * 0.40 : 0.0;
    if (max(green, creep) > 0.0)
    {
        vec3  moss   = seasoned(mix(vec3(0.036, 0.046, 0.016), vec3(0.074, 0.094, 0.030), valueNoise3(q / 0.23)));
        vec3  soil   = vec3(0.078, 0.062, 0.043);
        float turfy  = valueNoise3(q / 0.31 + 2.0);
        vec3  growth = mix(soil, mix(moss, seasoned(vec3(0.098, 0.102, 0.046)), 0.45 * turfy), smoothstep(0.30, 0.75, 0.6 * patches + 0.5 * turfy + 0.3 * damp));
        growth *= 0.10 + 0.95 * grain + 0.45 * speckle;  // cushions and crumbs
        stone = mix(stone, growth, max(green, creep));
    }

    // The river's mark: dark and wet to just above the water, slimy below it.
    float wet    = above < 0.42 ? 1.0 - smoothstep(0.04, 0.34, above + 0.16 * (valueNoise3(q / vec3(0.7, 0.7, 3.0)) - 0.5)) : 0.0;
    stone        = mix(stone, stone * vec3(0.46, 0.46, 0.42), wet);
    stone        = mix(stone, vec3(0.050, 0.058, 0.032), 0.55 * (1.0 - smoothstep(-0.5, 0.05, above)));

    ground.albedo = mix(ground.albedo, stone, bare);
    ground.slope *= 1.0 - bare;
    ground.shade  = mix(ground.shade, hollow, bare);
    ground.gloss  = mix(ground.gloss, max(0.75 * wet, 0.40 * seep * (1.0 - green)), bare);
    ground.puddle *= 1.0 - bare;
    return normalize(mix(normalize(vec3(-slope, 1.0)), normal, bare));
}
