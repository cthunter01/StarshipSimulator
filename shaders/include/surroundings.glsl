// What a mirror on the ground sees: the land curving up and over, the far side through its air, and
// the bright ends. Cheap enough for water and puddles. Include frame, habitat, landscape, noise,
// terrain_colors, clouds and sky_glass first.

// The same inside a torus's tube: the land rising ahead along the ring, the ceiling's windows, and its
// panels to either side of them.
vec3 tubeSurroundings(sampler2D coverMap, sampler2D arcMap, vec3 p, vec3 dir, float blur)
{
    // Marched: no step is longer than the room there is to the wall.
    float a = habitat.band.w;
    float s = 0.0;
    for (int i = 0; i < 18; ++i)
    {
        vec3  at   = p + dir * s;
        float t    = length(at.xy) - habitat.light.z;
        float room = a - sqrt(t * t + at.z * at.z);
        if (room < 0.4 && i > 0)
        {
            break;
        }
        s += max(room, 0.5);
    }
    vec3  q      = p + dir * s;
    float t      = length(q.xy) - habitat.light.z;
    float psi    = abs(atan(q.z, -t));  // round the tube from its innermost line
    vec3  sky    = skyGlass(q, dir);
    float soft   = max(blur, 0.02) + 0.02;
    float window = 1.0 - smoothstep(habitat.shape.w - soft, habitat.shape.w + soft, psi);
    vec3  panel  = 0.6 * sky + 0.4 * habitat.ambientUp.rgb;
    float u      = textureLod(arcMap, vec2((q.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
    vec2  uv     = heightUv(vec2(atan(q.y, q.x) / landscape.grid.w, u / landscape.grid.z));
    float cover  = textureLod(coverMap, uv, 3.0).r;
    vec3  up     = localUp(q);
    vec3  land   = mix(vec3(0.080, 0.110, 0.040), FOREST * 0.9, smoothstep(0.25, 0.75, cover)) *
                (sunlight(q, up) + ambientLight(q, up));
    vec3  light  = mix(mix(panel, sky, window), land, smoothstep(1.45, 1.75, psi));
    Haze  haze   = aerialPerspective(p, q);
    return light * haze.transmittance + haze.inscatter;
}

// What a piece of land looks like from afar, or in a rippled mirror: the colours land.glsl paints, on
// average, with fields too coarse to matter. dir: the way one looks; n: its normal; spread: how much of
// it is seen (m).
vec3 landLight(sampler2D coverMap, sampler2D shoreMap, sampler2D cloudMap, vec3 q, vec3 dir, vec3 n, vec2 uv, float spread)
{
    float lod    = clamp(log2(max(spread, 1.0) / (2.0 * landscape.grid.z)), 0.0, 8.0);
    vec4  cover  = textureLod(coverMap, uv, lod);
    float shore  = textureLod(shoreMap, uv, lod).r * SHORE_REACH;
    float patch_ = valueNoise3(q / 210.0);
    vec3  land   = mix(vec3(0.062, 0.096, 0.034), vec3(0.120, 0.120, 0.054), smoothstep(0.3, 0.8, patch_));
    // Rock where it is steep, and the pale stones of a beach.
    land         = mix(land, vec3(0.170, 0.160, 0.142), smoothstep(0.86, 0.66, dot(n, localUp(q))));
    land         = mix(land, vec3(0.150, 0.138, 0.114), smoothstep(4.0 + spread, 1.0, shore) * habitat.air.z);
    land         = mix(land, FOREST * 0.9, smoothstep(0.25, 0.75, cover.r)) * (1.0 - 0.4 * habitat.weather.z);
    vec3  direct = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        direct += beamLight(q, n, i) * cloudShade(cloudMap, q, beamDirection(q, i));
    }
    land *= direct + ambientLight(q, n);
    // Other water, itself a mirror: looked along, of the land behind it; looked down on, of the sky.
    float along  = pow(max(1.0 - abs(dot(dir, localUp(q))), 0.0), 5.0);
    vec3  water  = mix(habitat.ambientUp.rgb * 0.10 + skyGlassOpacity() * vec3(0.010, 0.018, 0.030), 0.85 * land, along);
    return mix(water, land, smoothstep(-2.0 - spread, 2.0 + spread, shore));
}

// How high (m) the woods stand at a spot, clumped into crowns.
float canopy(float cover, vec3 q)
{
    return cover > 0.3 ? 11.0 * smoothstep(0.3, 0.6, cover) * (0.45 + 0.75 * valueNoise3(q / 5.5)) : 0.0;
}

// The near land in a mirror: the far bank, the hill behind it and the woods on both, by marching the
// ray over the height map. rgb: their light, a: how much of the (blurred) ray they stop; away: how
// far off (m). What lies farther than a few hundred metres is surroundings()'s.
vec4 landMet(sampler2D heightMap, sampler2D profileMap, sampler2D coverMap, sampler2D shoreMap, sampler2D arcMap,
             sampler2D cloudMap, vec3 p, vec3 dir, float blur, out float away)
{
    away = 1e6;
    if (torusTube())
    {
        return vec4(0.0);  // tubeSurroundings has all of it
    }
    float stopped = 0.0;
    float met     = 0.0;
    float last    = 0.0;
    float t       = 1.2;
    int   homing  = 0;
    float low     = 0.0;
    float high    = 0.0;
    for (int i = 0; i < 20; ++i)
    {
        vec3 q = p + dir * t;
        if (q.z <= landscape.extent.x || q.z >= landscape.extent.y)
        {
            if (homing == 0)
            {
                break;
            }
        }
        float u       = textureLod(arcMap, vec2((q.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
        vec2  cell    = vec2(atan(q.y, q.x) / landscape.grid.w, u / landscape.grid.z);
        vec2  uv      = heightUv(cell);
        float woods   = textureLod(coverMap, uv, 0.0).r;
        float ground  = decodeHeight(textureLod(heightMap, uv, 0.0).r);
        float above   = textureLod(profileMap, profileUv(cell.y), 0.0).y - length(q.xy) - ground;
        float clear   = above - canopy(woods, q);
        if (homing > 0)
        {
            // Between the last step and this one it went in: close in on where.
            low  = clear > 0.0 ? t : low;
            high = clear > 0.0 ? high : t;
            met  = high;
            if (++homing > 5)
            {
                break;
            }
            t = 0.5 * (low + high);
            continue;
        }
        float part = clamp(0.5 - clear / (2.0 * t * blur + 0.25), 0.0, 1.0);
        if (part > stopped)
        {
            stopped = part;
            met     = t;
        }
        if (clear <= 0.0)
        {
            stopped = 1.0;
            homing  = 1;
            low     = last;
            high    = t;
            t       = 0.5 * (low + high);
            continue;
        }
        if (above > 90.0)
        {
            break;  // over everything there is
        }
        last = t;
        t    = t * 1.38 + 0.9;
    }
    if (stopped <= 0.0)
    {
        return vec4(0.0);
    }
    vec3  q     = p + dir * met;
    float u     = textureLod(arcMap, vec2((q.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
    vec2  cell  = vec2(atan(q.y, q.x) / landscape.grid.w, u / landscape.grid.z);
    float woods = textureLod(coverMap, heightUv(cell), 0.0).r;
    // Which way the ground faces there; crowns are round, and face every way.
    float reach = 1.5;
    float round_ = decodeHeight(textureLod(heightMap, heightUv(cell + vec2(reach, 0.0)), 0.0).r) -
                   decodeHeight(textureLod(heightMap, heightUv(cell - vec2(reach, 0.0)), 0.0).r);
    float along = decodeHeight(textureLod(heightMap, heightUv(cell + vec2(0.0, reach)), 0.0).r) -
                  decodeHeight(textureLod(heightMap, heightUv(cell - vec2(0.0, reach)), 0.0).r);
    vec3  up    = localUp(q);
    vec3  n     = normalize(up - vec3(up.y, -up.x, 0.0) * (round_ / (2.0 * reach * landscape.heights.w * landscape.grid.w)) -
                         vec3(0.0, 0.0, 1.0) * (along / (2.0 * reach * landscape.grid.z)));
    n           = normalize(mix(n, normalize(up - 0.8 * dir), smoothstep(0.3, 0.6, woods)));
    vec3  light = landLight(coverMap, shoreMap, cloudMap, q, dir, n, heightUv(cell), met * blur);
    light *= mix(1.0, 0.55 + 0.75 * valueNoise3(q / 1.9), smoothstep(0.3, 0.6, woods) * (1.0 - smoothstep(0.4, 1.6, met * blur)));
    Haze haze = aerialPerspective(p, q);
    away      = met;
    return vec4(light * haze.transmittance + haze.inscatter, stopped);
}

// Radiance arriving at p along dir from the habitat itself (no clouds, trees or houses: what is
// near is reflected in screen space). blur: the reflection's spread (radians).
vec3 surroundings(sampler2D coverMap, sampler2D shoreMap, sampler2D arcMap, sampler2D cloudMap,
                  vec3 p, vec3 dir, float blur)
{
    if (torusTube())
    {
        return tubeSurroundings(coverMap, arcMap, p, dir, blur);
    }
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
    if (sphericalHull())
    {
        // Out of a sphere there is one way, and it is a window where it lies beyond the rim.
        float along  = dot(p, dir);
        t            = max(-along + sqrt(max(along * along - dot(p, p) + R * R, 0.0)), 1.0);
        float beyond = abs(p.z + dir.z * t) - habitat.strips.w;
        outside      = smoothstep(-1.0, 1.0, beyond / (max(blur, 0.02) * t + 1.0));
        out_         = t;
    }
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
        float u    = textureLod(arcMap, vec2((q.z - landscape.extent.x) / (landscape.extent.y - landscape.extent.x), 0.5), 0.0).r;
        vec2  uv   = heightUv(vec2(atan(q.y, q.x) / landscape.grid.w, u / landscape.grid.z));
        light += (1.0 - outside) * landLight(coverMap, shoreMap, cloudMap, q, dir, localUp(q), uv, t * blur);
    }
    Haze haze = aerialPerspective(p, q);
    return light * haze.transmittance + haze.inscatter;
}
