// The look of bare rock (rock.glsl), pixel by pixel: the normal its ledges and joints give it, and
// what has settled on it. Include rock.glsl, terrain_colors.glsl and land.glsl first.

// One size of block and how it leans the surface. outward: the way the ground falls, on its plan;
// steep: how fast. Returns the slopes of how far the rock stands out, along the slope's foot (x)
// and outward (y), per metre of plan.
vec2 rockLean(vec3 q, vec2 outward, float steep, float size, float footprint, out RockBlock here)
{
    float run  = 1.0 / max(steep, 0.6);
    float step = max(1.4 * footprint, 0.018);
    float down = step / sqrt(1.0 + steep * steep);
    here       = rockBlock(q, run, size, 1.6 * footprint);
    vec2      side   = vec2(-outward.y, outward.x);
    RockBlock beside = rockBlock(q + vec3(side * step, 0.0), run, size, 1.6 * footprint);
    RockBlock below  = rockBlock(q + vec3(outward, -steep) * down, run, size, 1.6 * footprint);
    // Over the edge of a block is another one: a step, which the joint's shade shows, not a slope.
    return vec2(abs(beside.pick - here.pick) < 1e-4 ? (beside.stands - here.stands) / step : 0.0,
                abs(below.pick - here.pick) < 1e-4 ? (below.stands - here.stands) / down : 0.0);
}

// How much of the light from one way reaches rock in the shade of its own ledges. light: toward it,
// (round, along, up). The ray is followed over the slope as it is without them.
float rockShadow(vec3 q, vec2 slope, vec3 light)
{
    float steep   = max(length(slope), 1e-3);
    vec2  outward = -slope / steep;
    vec2  side    = vec2(-outward.y, outward.x);
    float run     = 1.0 / max(steep, 0.6);
    float start   = rockShape(q, steep).stands;
    float along   = dot(light.xy, side);
    float leaving = dot(light.xy, outward) + light.z * run;  // how fast it gets clear of the slope
    float lit     = 1.0;
    float t       = 0.05;
    for (int i = 0; i < 6; ++i)
    {
        vec3  at    = q + vec3(side * along * t - outward * run * light.z * t, light.z * t);
        float under = rockShape(at, steep).stands - (start + leaving * t);
        lit         = min(lit, 1.0 - smoothstep(-0.02, 0.05 + 0.22 * t, under));
        t *= 1.75;
    }
    return lit;
}

// q: metres round, along and up; slope: d(height) / d(round, along); bare: how much of this is rock;
// above: over the water (m). Paints the ground and returns its normal, (round, along, up).
vec3 rockGround(vec3 q, vec3 p, vec2 slope, float bare, float above, float footprint, inout Ground ground)
{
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
        lean += showBig * rockLean(q, outward, steep, 0.95, footprint, big);
    }
    if (showSmall > 0.0)
    {
        lean += 0.55 * showSmall * rockLean(q.yxz * vec3(0.8, 1.0, 1.3) + 0.6 * q.zzx + 40.0, outward.yx, steep, 0.24, footprint, small);
    }
    // Weathering: rough to the touch, in three dimensions like the rest.
    float showGrain = detail(footprint, 0.10);
    float grain     = 0.5;
    float speckle   = 0.5;
    if (showGrain > 0.0)
    {
        vec3  g = q / 0.055;
        grain   = mix(0.5, valueNoise3(g), showGrain);
        speckle = mix(0.5, valueNoise3(q / 0.013 + 3.0), detail(footprint, 0.024));
        lean += showGrain * 0.34 * (vec2(valueNoise3(g + vec3(side, 0.0) * 0.5), valueNoise3(g + vec3(outward, -steep) * 0.5)) - valueNoise3(g));
    }
    lean = clamp(lean, vec2(-1.6), vec2(1.6));
    float rise   = max(1.0 + lean.y, -0.30);
    vec3  normal = normalize(vec3(outward * steep - side * lean.x * steep, rise));

    // Grey stone in warmer and colder beds, rust along the joints, pale and black lichen, and dark
    // streaks where water comes down over it.
    float patches = valueNoise3(q / 2.7);
    float bed     = mix(0.5, big.bed, showBig);
    vec3  stone   = mix(vec3(0.070, 0.070, 0.070), vec3(0.178, 0.166, 0.145), clamp(0.28 + 0.70 * (bed - 0.5) + 0.70 * (patches - 0.25), 0.0, 1.2));
    stone *= 1.0 + 0.70 * showBig * (big.pick - 0.5) + 0.20 * showSmall * (small.pick - 0.5) + 0.55 * (grain - 0.5) + 0.35 * (speckle - 0.5);
    float rust    = pow(1.0 - big.crack, 3.0) * showBig * smoothstep(0.5, 0.8, valueNoise3(q / 1.9 + 5.0));
    stone         = mix(stone, vec3(0.200, 0.135, 0.078), 0.55 * rust);
    float along   = dot(q.xy, side);
    float seep    = smoothstep(0.60, 0.78, valueNoise(vec2(along / 0.8, q.z / 7.0))) * smoothstep(0.45, 0.65, valueNoise(vec2(along / 5.5 + 3.0, 1.5)));
    float lichen  = smoothstep(0.60, 0.74, valueNoise3(q / 0.34 + 9.0) * 0.6 + valueNoise3(q / 1.3) * 0.4) * detail(footprint, 0.6);
    stone         = mix(stone, vec3(0.235, 0.240, 0.198), 0.42 * lichen * (1.0 - seep));
    stone         = mix(stone, stone * vec3(0.40, 0.39, 0.36), 0.75 * seep);

    // Shade in the joints and under the ledges: the sky does not reach in there.
    float hollow = mix(1.0, 0.62 + 0.38 * smoothstep(0.05, 0.55, big.pick), showBig) * mix(1.0, 0.22 + 0.78 * big.crack, showBig) * mix(1.0, 0.52 + 0.48 * big.foot, showBig) *
                   mix(1.0, 0.62 + 0.38 * small.crack, showSmall);
    hollow       = max(hollow, 0.24);

    // Soil, moss and turf on the ledges, wherever it is level enough to hold them; more of it where
    // the slope is easier.
    float level  = clamp(normal.z, 0.0, 1.0);
    float damp   = 1.0 - smoothstep(0.6, 4.0, above);
    float hold   = smoothstep(0.62, 0.90, 0.55 * level + 0.50 * mix(level, big.tread, showBig) + 0.55 * (valueNoise3(q / 0.45) - 0.5) + 0.35 * (valueNoise3(q / 1.7 + 8.0) - 0.62));
    float far    = 1.0 - showBig;  // where the ledges are too small to see, their share of it
    float green  = 0.92 * mix(hold, 0.34, far) * smoothstep(0.10, 0.45, above + 0.3 * patches);
    vec3  moss   = seasoned(mix(vec3(0.036, 0.046, 0.016), vec3(0.074, 0.094, 0.030), valueNoise3(q / 0.23)));
    vec3  soil   = vec3(0.078, 0.062, 0.043);
    float turfy  = valueNoise3(q / 0.31 + 2.0);
    vec3  growth = mix(soil, mix(moss, seasoned(vec3(0.084, 0.112, 0.040)), 0.45 * turfy), smoothstep(0.30, 0.75, 0.6 * patches + 0.5 * turfy + 0.3 * damp));
    // Moss creeps down the damp faces near the water too.
    float creep  = damp * smoothstep(0.55, 0.75, valueNoise3(q / 0.9 + 21.0)) * smoothstep(0.15, 0.6, above) * 0.40;
    stone        = mix(stone, growth, max(green, creep));

    // The river's mark: dark and wet to just above the water, slimy below it.
    float wet    = 1.0 - smoothstep(0.04, 0.34, above + 0.16 * (valueNoise(vec2(along / 0.7, 4.0)) - 0.5));
    stone        = mix(stone, stone * vec3(0.46, 0.46, 0.42), wet);
    stone        = mix(stone, vec3(0.050, 0.058, 0.032), 0.55 * (1.0 - smoothstep(-0.5, 0.05, above)));

    ground.albedo = mix(ground.albedo, stone, bare);
    ground.slope *= 1.0 - bare;
    ground.shade  = mix(ground.shade, hollow, bare);
    ground.gloss  = mix(ground.gloss, max(0.75 * wet, 0.40 * seep * (1.0 - green)), bare);
    ground.puddle *= 1.0 - bare;
    return normalize(mix(normalize(vec3(-slope, 1.0)), normal, bare));
}
