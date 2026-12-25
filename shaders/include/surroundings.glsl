// What a mirror on the ground sees: the land curving up and over, the far side through its air, and
// the bright ends. Cheap enough for water and puddles. Include frame, habitat, landscape, noise,
// terrain_colors, clouds and sky_glass first.

// Radiance arriving at p along dir from the habitat itself (no clouds, trees or houses: what is
// near is reflected in screen space). blur: the reflection's spread (radians).
vec3 surroundings(sampler2D coverMap, sampler2D shoreMap, sampler2D arcMap, sampler2D cloudMap,
                  vec3 p, vec3 dir, float blur)
{
    float R = habitat.shape.x;
    float a = dot(dir.xy, dir.xy);
    float b = dot(p.xy, dir.xy);
    float c = dot(p.xy, p.xy) - R * R;
    float t = a > 1e-6 ? (-b + sqrt(max(b * b - a * c, 0.0))) / a : 1e6;
    // Out through an end first?
    float end = dir.z > 0.0 ? habitat.strips.w : habitat.strips.z;
    float out_ = abs(dir.z) > 1e-5 ? (end - p.z) / dir.z : 1e6;
    // How much of the (blurred) reflection goes out through the end rather than onto the land.
    float outside = out_ > 0.0 ? smoothstep(-1.0, 1.0, (t - out_) / (max(blur, 0.02) * min(t, out_) + 1.0)) : 0.0;
    vec3  light   = vec3(0.0);
    vec3  q       = p + dir * min(t, out_ > 0.0 ? out_ : t);
    bool  sky     = habitat.air.y > 0.0;
    if (sky && !pointImages())
    {
        // The end walls are land and rock; the sky is the windows between the valleys.
        float spread = max(blur, 0.02) * t + 1.0;
        float window = 1.0 - smoothstep(-spread, spread, windowEdge(q));
        light        = outside * habitat.ambientUp.rgb * 0.5 + (1.0 - outside) * window * skyGlass(q, dir);
        outside      = outside + (1.0 - outside) * window;
    }
    else if (outside > 0.0)
    {
        light = outside * (sky ? skyGlass(q, dir) : habitat.ambientUp.rgb * 0.5);
    }
    if (outside < 1.0)
    {
        float u      = textureLod(arcMap, vec2((q.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
        vec2  uv     = heightUv(vec2(atan(q.y, q.x) / landscape.grid.w, u / landscape.grid.z));
        float lod    = clamp(log2(max(t * blur, 1.0) / (2.0 * landscape.grid.z)), 0.0, 8.0);
        vec4  cover  = textureLod(coverMap, uv, lod);
        float shore  = textureLod(shoreMap, uv, lod).r * SHORE_REACH;
        // The colours land.glsl paints, on average, with fields too coarse to matter.
        float patch_ = valueNoise3(q / 210.0);
        vec3  land   = mix(vec3(0.062, 0.096, 0.034), vec3(0.120, 0.120, 0.054), smoothstep(0.3, 0.8, patch_));
        land         = mix(land, FOREST * 0.9, smoothstep(0.25, 0.75, cover.r)) * (1.0 - 0.4 * habitat.weather.z);
        vec3  up     = localUp(q);
        vec3  direct = vec3(0.0);
        for (int i = 0; i < beamCount(); ++i)
        {
            direct += beamLight(q, up, i) * cloudShade(cloudMap, q, beamDirection(q, i));
        }
        vec3 water = habitat.ambientUp.rgb * 0.10 + skyGlassOpacity() * vec3(0.010, 0.018, 0.030);
        light += (1.0 - outside) *
                 mix(water, land * (direct + ambientLight(q, up)), smoothstep(-2.0 - t * blur, 2.0 + t * blur, shore));
    }
    Haze haze = aerialPerspective(p, q);
    return light * haze.transmittance + haze.inscatter;
}
