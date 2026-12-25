// A railway's viaduct and the train on it, met by a ray: for the water, which reflects them after
// they have left the picture. Not the meshes themselves but a wall of round arches along a gentle
// curve, as StarshipSimulator::gpu::imageViaducts lays it out, one row of a texture for each.
// Include habitat.glsl, noise.glsl and clouds.glsl first.

// Must match kViaductHeader and kViaductSamples.
const float VIADUCT_HEADER  = 8.0;
const float VIADUCT_SAMPLES = 64.0;
// Must match railway.h.
const float VIADUCT_HALF = 2.15;
const float ARCH_PIER    = 1.9;
const float ARCH_CROWN   = 1.35;
const float VIADUCT_TOP  = 0.27;  // of the parapet's coping, above the rail head
const float TRAIN_HALF   = 1.35;

// How far a point `u` metres from an arch's middle line and `h` above the rail is inside its opening.
float insideArch(float u, float h, float radius)
{
    float spring = -ARCH_CROWN - radius;
    return h > spring ? radius - length(vec2(u, h - spring)) : radius - abs(u);
}

// The track over a point x along the chord: its z and y, how far along the bridge that is, dz/dx.
vec4 trackOver(sampler2D viaducts, float row, float x, float halfSpan)
{
    float at = clamp((x + halfSpan) / (2.0 * halfSpan), 0.0, 1.0) * (VIADUCT_SAMPLES - 1.0);
    vec2  size = vec2(textureSize(viaducts, 0));
    return textureLod(viaducts, vec2(VIADUCT_HEADER + at + 0.5, row + 0.5) / size, 0.0);
}

// What a ray from p meets of it: its colour, and in alpha how much of the (blurred) ray it stops.
// row: which one; trainAt: where the train's middle is along it (m); away: how far that was (m).
vec4 viaductMet(sampler2D viaducts, sampler2D cloudMap, float row, float trainAt, vec3 p, vec3 dir, float blur, out float away)
{
    away = 1e6;
    if (row < -0.5)
    {
        return vec4(0.0);
    }
    int  y       = int(row + 0.5);
    vec4 middle  = texelFetch(viaducts, ivec2(0, y), 0);
    vec4 axisX   = texelFetch(viaducts, ivec2(1, y), 0);
    vec4 axisY   = texelFetch(viaducts, ivec2(2, y), 0);
    vec4 axisZ   = texelFetch(viaducts, ivec2(3, y), 0);
    vec3 from    = p - middle.xyz;
    vec3 o       = vec3(dot(from, axisX.xyz), dot(from, axisY.xyz), dot(from, axisZ.xyz));
    vec3 d       = vec3(dot(dir, axisX.xyz), dot(dir, axisY.xyz), dot(dir, axisZ.xyz));
    float halfSpan = middle.w;
    float pitch  = axisX.w;
    float length_ = axisY.w;

    // Which side of it the water is on; the ray must be going the other way. (Under it: the inside
    // of the far face is met instead, which looks the same from below.)
    vec4  here   = trackOver(viaducts, row, o.x, halfSpan);
    float off    = (o.z - here.x) / sqrt(1.0 + here.w * here.w);
    float side   = abs(off) > VIADUCT_HALF ? sign(off) : -sign(d.z - here.w * d.x);
    // Newton's method on the distance to the near face: the curve is so gentle that this settles at once.
    float t      = 0.0;
    vec4  track  = here;
    float slope  = d.z - here.w * d.x;
    for (int i = 0; i < 4; ++i)
    {
        slope = d.z - track.w * d.x;
        if (abs(slope) < 1e-3)
        {
            return vec4(0.0);
        }
        float face = side * VIADUCT_HALF * sqrt(1.0 + track.w * track.w);
        t += (track.x + face - (o.z + d.z * t)) / slope;
        track = trackOver(viaducts, row, clamp(o.x + d.x * t, -halfSpan, halfSpan), halfSpan);
    }
    float x      = o.x + d.x * t;
    float miss   = abs(o.z + d.z * t - track.x - side * VIADUCT_HALF * sqrt(1.0 + track.w * track.w));
    if (t <= 0.0 || abs(x) >= halfSpan || miss > 0.5)
    {
        return vec4(0.0);
    }
    away         = t;
    float across = 1.0 / abs(slope);             // of the ray for each metre through it
    float rises  = d.y * across;                 // metres up, and along, for each metre through it
    float runs   = d.x * across * (1.0 + track.w * track.w);
    float s      = track.z;
    float h      = o.y + d.y * t - track.y;
    float soft   = 0.02 + t * blur;              // of its edges (m)
    vec3  up     = localUp(p);
    vec3  normal = normalize(axisZ.xyz - track.w * axisX.xyz) * side;
    vec3  at     = p + dir * t;
    vec3  light  = ambientLight(at, normal);
    for (int i = 0; i < beamCount(); ++i)
    {
        light += beamLight(at, normal, i) * cloudShade(cloudMap, at, beamDirection(at, i));
    }

    // The wall, its arches open unless the ray ends inside one.
    float radius = 0.5 * (pitch - ARCH_PIER);
    float u      = (fract(s / pitch) - 0.5) * pitch;
    float deep   = 2.0 * VIADUCT_HALF;
    float u2     = u + runs * deep;
    float h2     = h + rises * deep;
    float into   = smoothstep(-soft, soft, insideArch(u, h, radius));
    float out_   = smoothstep(-soft, soft, insideArch(u2, h2, radius));
    float spans  = smoothstep(-soft - 0.5, soft - 0.5, s) * smoothstep(-soft - 0.5, soft - 0.5, length_ - s);
    float wall   = (1.0 - smoothstep(VIADUCT_TOP - soft, VIADUCT_TOP + soft, h)) * spans;
    float ring   = into <= 0.0 ? smoothstep(-0.52 - soft, -0.52 + soft, insideArch(u, h, radius)) : 0.0;
    float blocks = hash12(vec2(floor(h / 0.36), floor(s / 0.8 + 7.0 * hash12(vec2(floor(h / 0.36), 9.1))))) - 0.5;
    vec3  stone  = vec3(0.300, 0.283, 0.254) * (1.0 + 0.35 * blocks * (1.0 - smoothstep(0.06, 0.25, soft)));
    stone        = mix(stone, vec3(0.330, 0.315, 0.285), ring);
    // A shadow under the coping and the string course.
    stone *= 1.0 - 0.35 * smoothstep(0.22, 0.0, abs(h + 0.62)) * (1.0 - smoothstep(0.1, 0.4, soft));
    vec3  soffit = vec3(0.21, 0.20, 0.18) * habitat.ambientDown.rgb * 0.8 + vec3(0.21, 0.20, 0.18) * light * 0.06;
    vec4  met    = vec4(mix(stone * light, soffit, into), wall * (1.0 - into * out_));

    // The train, standing back from the face by the width of the parapet.
    float back   = VIADUCT_HALF - TRAIN_HALF;
    float ht     = h + rises * back;
    float along  = s + runs * back - trainAt;
    float body   = smoothstep(-soft, soft, axisZ.w - abs(along)) * smoothstep(0.35 - soft, 0.35 + soft, ht) *
                 (1.0 - smoothstep(3.55 - soft, 3.55 + soft, ht));
    if (body > 0.0 && met.a < 1.0)
    {
        float glass = smoothstep(1.95 - soft, 1.95 + soft, ht) * (1.0 - smoothstep(2.85 - soft, 2.85 + soft, ht));
        float bay   = abs(fract(along / 2.15) - 0.5) * 2.15;
        glass *= smoothstep(-soft, soft, 0.87 - bay);
        vec3  paint = mix(vec3(0.330, 0.017, 0.013), vec3(0.600, 0.545, 0.420), smoothstep(1.65 - soft, 1.65 + soft, ht));
        paint       = mix(vec3(0.030), paint, smoothstep(0.85 - soft, 0.85 + soft, ht));
        paint       = mix(paint, vec3(0.330, 0.017, 0.013), smoothstep(3.05 - soft, 3.05 + soft, ht) * 0.8);
        paint       = mix(paint, vec3(0.16), smoothstep(3.25 - soft, 3.25 + soft, ht));
        vec3  seen  = paint * light * (1.0 - glass) + glass * (0.020 * light + 0.16 * habitat.ambientUp.rgb);
        met         = vec4(mix(seen, met.rgb, met.a / max(met.a + body * (1.0 - met.a), 1e-4)), met.a + body * (1.0 - met.a));
    }
    if (met.a > 0.0)
    {
        Haze haze = aerialPerspective(p, at);
        met.rgb   = met.rgb * haze.transmittance + haze.inscatter;
    }
    return met;
}
