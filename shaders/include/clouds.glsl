// The clouds as everything else sees them: the shade they throw. Include habitat.glsl first.
//
// The clouds themselves live in cloud_field.glsl, which only the cloud passes need. Once a frame
// cloud_shade.frag follows the sunbeams through the deck and writes down, for every place on the
// deck's underside, how much of the light comes out there. That is the map every surface shader is
// given as its cloudMap, so the shade lies exactly where the cloud you can see puts it.
//   r: light getting through along the brightest beam (of two suns, the one beyond +z)
//   g: the same along the beam from beyond -z, where there are two
//   b: how wet the passing shower has left the ground below, 1 where it is raining now
//   a: how much cloud there is overhead, whatever the light: for reflections

// Where that map is read for a point in the habitat.
vec2 shadeUv(vec3 p)
{
    float along = max(habitat.strips.w - habitat.strips.z, 1.0);
    return vec2(atan(p.y, p.x) / (2.0 * PI), clamp((p.z - habitat.strips.z) / along, 0.001, 0.999));
}

// How much of a sunbeam reaches a point: 1 in the open, a tenth or so under a thick cloud.
float cloudShade(sampler2D cloudMap, vec3 p, vec3 towardSun)
{
    if (habitat.cloud.z <= 0.001)
    {
        return 1.0;
    }
    // Follow the beam to where it comes out of the deck's underside: the nearer crossing of that
    // cylinder. (The further one is the deck over the far side of the habitat.)
    float base = habitat.cloud.y;
    float r    = length(p.xy);
    vec3  exit = p;
    if (r > base)
    {
        float a    = dot(towardSun.xy, towardSun.xy);
        float b    = dot(p.xy, towardSun.xy);
        float c    = dot(p.xy, p.xy) - (base * base);
        float disc = (b * b) - (a * c);
        if (a < 1e-8 || disc <= 0.0 || b >= 0.0)
        {
            return 1.0;
        }
        exit = p + (towardSun * ((-b - sqrt(disc)) / a));
    }
    vec2  through = textureLod(cloudMap, shadeUv(exit), 0.0).rg;
    float shade   = pointImages() && towardSun.z < 0.0 ? through.g : through.r;
    // A mountain standing up into the deck has less and less of it in the way.
    return mix(1.0, shade, smoothstep(habitat.cloud.x, base, r));
}

// How wet the ground is at a point, 0..1: the habitat's wetness, more where the shower is or has
// just been, less where the sun has been on it.
float groundWetness(sampler2D cloudMap, vec3 p)
{
    if (habitat.cloud.z <= 0.001)
    {
        return habitat.weather.z;
    }
    float rained = textureLod(cloudMap, shadeUv(p), 0.0).b;
    return clamp(habitat.weather.z * mix(0.55, 1.18, rained), 0.0, 1.0);
}
