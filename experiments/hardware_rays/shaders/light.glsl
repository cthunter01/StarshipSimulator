// The light on a surface: the simulator's sun beams and ambient, the strongest beam shaded by one
// shadow map of its own; and what there is to see where nothing of the scene is.
layout(set = 0, binding = 3) uniform sampler2DShadow shadowMap;

float shade(vec3 p, vec3 n)
{
    // Off the surface a little, or it would shade itself.
    vec4  at = test.shadowFromHabitat * vec4(p + n * 0.09, 1.0);
    vec3  s  = vec3(0.5 + 0.5 * at.xy / at.w, at.z / at.w);
    if (at.w <= 0.0 || any(lessThan(s.xy, vec2(0.0))) || any(greaterThan(s.xy, vec2(1.0))))
    {
        return 1.0;
    }
    float texel = 1.0 / float(textureSize(shadowMap, 0).x);
    float lit   = 0.0;
    for (int k = 0; k < 9; ++k)
    {
        lit += textureLod(shadowMap, vec3(s.xy + vec2(k % 3 - 1, k / 3 - 1) * 1.2 * texel, s.z - 0.00006), 0.0);
    }
    return lit / 9.0;
}

vec3 lightOn(vec3 p, vec3 n)
{
    vec3 light = ambientLight(p, n);
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3 beam = beamLight(p, n, i);
        light += i == int(test.options.y) && max(beam.r, max(beam.g, beam.b)) > 0.0 ? beam * shade(p, n) : beam;
    }
    return light;
}

// The habitat where the scene has nothing: the bright glass at its ends, and the land all round.
vec3 environment(vec3 from, vec3 dir)
{
    float R    = habitat.shape.x;
    float a    = dot(dir.xy, dir.xy);
    float b    = dot(from.xy, dir.xy);
    float c    = dot(from.xy, from.xy) - R * R;
    float t    = a > 1e-6 ? (-b + sqrt(max(b * b - a * c, 0.0))) / a : 1e6;
    float end  = dir.z > 0.0 ? habitat.strips.w : habitat.strips.z;
    float out_ = abs(dir.z) > 1e-5 ? (end - from.z) / dir.z : 1e6;
    bool  sky  = out_ > 0.0 && out_ < t;
    vec3  q    = from + dir * min(t, out_ > 0.0 ? out_ : t);
    vec3  light;
    if (sky)
    {
        light = habitat.air.y > 0.0 ? skyGlass(q, dir) : habitat.ambientUp.rgb * 0.5;
    }
    else
    {
        vec3 up = localUp(q);
        light   = mix(vec3(0.062, 0.096, 0.034), vec3(0.110, 0.115, 0.050), valueNoise3(q / 60.0)) *
                (sunlight(q, up) + ambientLight(q, up));
    }
    Haze haze = aerialPerspective(from, q);
    return light * haze.transmittance + haze.inscatter;
}

// What a surface sends back toward where it is seen from.
vec3 shaded(Paint what, vec3 p, vec3 n, vec3 view)
{
    vec3 light = what.albedo * lightOn(p, n);
    if (what.gloss > 0.0)
    {
        float facing = clamp(-dot(view, n), 0.0, 1.0);
        light += environment(p, reflect(view, n)) * what.gloss * (0.045 + 0.955 * pow(1.0 - facing, 5.0));
    }
    return light;
}
