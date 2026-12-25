// The colours of leaves and bark, and the light on them. Linear albedos, dry; the shaders darken
// and gloss them by habitat.weather.z. Include habitat.glsl and tree.glsl first.

// What a leaf sends back of the light that falls on it, by species.
vec3 leafAlbedo(int species, float tint)
{
    vec3 green;
    if (species == CONIFER)
    {
        // Conifers keep their needles: only a little darker in the cold half of the year.
        green = mix(vec3(0.028, 0.047, 0.021), vec3(0.043, 0.066, 0.028), tint);
        return green * (1.0 - 0.15 * habitat.season.y);
    }
    if (species == PINE)
    {
        green = mix(vec3(0.034, 0.052, 0.027), vec3(0.047, 0.066, 0.034), tint);
        return green * (1.0 - 0.10 * habitat.season.y);
    }
    if (species == BROADLEAF)   green = mix(vec3(0.047, 0.076, 0.028), vec3(0.071, 0.104, 0.039), tint);
    else if (species == POPLAR) green = mix(vec3(0.050, 0.079, 0.031), vec3(0.067, 0.098, 0.040), tint);
    else if (species == BIRCH)  green = mix(vec3(0.060, 0.087, 0.033), vec3(0.079, 0.108, 0.043), tint);
    else if (species == WILLOW) green = mix(vec3(0.056, 0.083, 0.040), vec3(0.072, 0.100, 0.049), tint);
    else if (species == ALDER)  green = mix(vec3(0.035, 0.058, 0.024), vec3(0.049, 0.074, 0.031), tint);
    else                        green = mix(vec3(0.044, 0.069, 0.027), vec3(0.069, 0.094, 0.037), tint);
    // Broadleaves turn gold and russet in autumn and some blossom in spring, each at its own pace,
    // so a wood is never all one colour.
    float turn    = clamp(habitat.season.y * (0.25 + 1.5 * tint), 0.0, 1.0);
    vec3  autumn  = mix(vec3(0.260, 0.130, 0.022), vec3(0.340, 0.200, 0.030), tint);
    vec3  blossom = mix(vec3(0.340, 0.235, 0.250), vec3(0.420, 0.320, 0.330), tint);
    float flowers = (species == BROADLEAF || species == BUSH) ? habitat.season.z * 0.7 * step(0.6, tint) : 0.0;
    return mix(mix(green, autumn, turn), blossom, flowers);
}

// How one spray of leaves differs from the next on the same tree, about 1 on average. pick: its own
// random number, 0..1; open: how much of the sky it sees. Leaves grown in the sun are paler and
// yellower than those grown in the shade.
vec3 leafVariety(float pick, float open)
{
    vec3 hue   = mix(vec3(0.89, 0.95, 1.08), vec3(1.12, 1.05, 0.90), pick);
    vec3 grown = mix(vec3(0.88, 0.93, 1.00), vec3(1.10, 1.06, 1.00), open);
    return hue * grown;
}

// What it lets through: light that has crossed a leaf comes out yellower and more saturated.
vec3 leafThrough(vec3 albedo) { return albedo * vec3(1.46, 1.42, 0.46); }

// The soft light in a crown against what falls on its outside: less of it the deeper inside, and
// what there is has come off and through other leaves, so it is green.
vec3 crownFill(float open) { return mix(vec3(0.72, 0.86, 0.58), vec3(1.26), open); }

float leafDepth(int species)  // how thick with leaves a crown is, for throughCrown
{
    if (species == CONIFER) return 1.05;
    if (species == PINE)    return 0.65;
    if (species == BIRCH)   return 0.55;
    if (species == POPLAR)  return 0.8;
    return 0.8;
}

// How open to the sky a part of a crown is, for trees drawn as solids: `up` from -1 at the crown's
// foot to 1 at its top.
float crownOpen(float up) { return smoothstep(-1.1, 0.9, up); }

// A trunk too far away to show its bark: the radius of its foot as a share of the tree's height,
// and its colour.
float trunkGirth(int species)
{
    return species == BIRCH || species == PINE ? 0.011 : (species == CONIFER ? 0.013 : 0.020);
}
vec3 trunkColor(int species)
{
    vec3 dry = species == BIRCH ? vec3(0.30, 0.29, 0.26)
                                : (species == PINE ? vec3(0.115, 0.070, 0.046) : vec3(0.075, 0.063, 0.050));
    return dry * (1.0 - 0.45 * habitat.weather.z);
}
