#version 450

// Trunks and boughs: each species' own bark, darker and glossier where the rain has run down it,
// with moss about the foot.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "noise.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 0
#include "shadow.glsl"
#define TREES_UNIFORM 3
#include "tree.glsl"

layout(location = 0) in vec3 inCameraRelative;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inAcross;
layout(location = 3) in vec3 inAlong;
layout(location = 4) in vec2 inUv;  // the bough's radius and the distance along it, metres
layout(location = 5) in vec4 inShade;
layout(location = 6) in vec3 inInTree;
layout(location = 7) in vec3 inTransmittance;
layout(location = 8) in vec3 inInscatter;
layout(location = 9) flat in vec4 inSun0;
layout(location = 10) flat in vec4 inSun1;
layout(location = 11) flat in vec4 inTree;

layout(location = 0) out vec4 outColor;

// Height (0..1) of the bark's surface at a point squeezed along the bough, so that what is round
// in the noise comes out as furrows running up it.
float furrows(vec3 q, float seed) { return valueNoise3(q + seed) * 0.65 + valueNoise3(q * 2.3 + seed) * 0.35; }

// The same for old bark: broad ridges that part and join again, cracked across into plates, with
// dark clefts between them.
float ridges(vec3 q, float seed)
{
    vec3  bent  = q + 0.5 * vec3(valueNoise3(q * 0.7 + seed), 0.0, valueNoise3(q * 0.7 + seed + 9.0));
    float cleft = abs(2.0 * valueNoise3(bent + seed) - 1.0);           // 0 in the clefts
    float crack = abs(2.0 * valueNoise3(bent * vec3(0.8, 3.1, 0.8) + seed + 31.0) - 1.0);
    return smoothstep(0.0, 0.42, cleft) * mix(0.62, 1.0, smoothstep(0.0, 0.22, crack)) *
           (0.72 + 0.28 * valueNoise3(q * 4.1 + seed));
}

const float OLD_BARK = 26.0;  // ridges to a metre, about

void main()
{
    int mask = crossFadeMask(inTree.z, gl_FragCoord.xy);
    if (mask == 0)
    {
        discard;
    }
    gl_SampleMask[0] = mask;

    vec3  p       = inCameraRelative + frame.cameraPosition.xyz;
    vec3  n       = normalize(inNormal);
    vec3  view    = normalize(-inCameraRelative);
    int   species = int(inTree.x + 0.5);
    float rise    = inInTree.y / inTree.w;
    float radius  = inUv.x;
    float seed    = inTree.y * 91.0;

    // Detail fades as it gets smaller than a pixel, and thin twigs have none.
    float pixel  = length(fwidth(inInTree));
    float close  = (1.0 - smoothstep(0.012, 0.05, pixel)) * smoothstep(0.015, 0.06, radius);
    vec3  q      = inInTree;  // boughs are mostly steep: squeeze up and down
    vec3  albedo;
    float relief = 0.0;
    float proud  = 1.0;  // 0 down in a cleft, 1 on a ridge
    vec3  at     = vec3(q.x, q.y * 0.20, q.z);
    if (species == BIRCH)
    {
        // White paper, dark bands of lenticels round it, black and cracked at the foot.
        float bands = smoothstep(0.66, 0.80, valueNoise3(vec3(q.x * 7.0, q.y * 34.0, q.z * 7.0) + seed));
        float scars = smoothstep(0.76, 0.84, valueNoise3(vec3(q.x * 5.0, q.y * 5.6, q.z * 5.0) + seed));
        float foot  = 1.0 - smoothstep(0.02, 0.13, rise + 0.05 * valueNoise3(q * 3.0 + seed));
        float white = clamp(smoothstep(0.028, 0.055, radius), 0.0, 1.0);
        albedo      = mix(vec3(0.42, 0.40, 0.36), vec3(0.050, 0.044, 0.040),
                          clamp(max(bands * 0.75 * close, max(scars, foot * 0.85)), 0.0, 1.0));
        albedo      = mix(vec3(0.085, 0.052, 0.042), albedo, white);
        relief      = foot * 0.6;
    }
    else if (species == PINE)
    {
        // Grey-brown plates below, thin orange flakes above.
        float high   = smoothstep(0.30, 0.58, rise);
        float plates = furrows(vec3(at.x, q.y * 0.45, at.z) * 13.0, seed);
        vec3  below  = mix(vec3(0.045, 0.036, 0.030), vec3(0.150, 0.110, 0.085), smoothstep(0.35, 0.65, plates));
        vec3  above  = mix(vec3(0.200, 0.092, 0.045), vec3(0.300, 0.160, 0.085), plates);
        albedo       = mix(below, above, high);
        relief       = mix(1.0, 0.25, high);
    }
    else if (species == CONIFER)
    {
        albedo = mix(vec3(0.050, 0.038, 0.030), vec3(0.110, 0.085, 0.066), furrows(q * vec3(22.0, 15.0, 22.0), seed));
        relief = 0.5;
    }
    else
    {
        float grain = ridges(at * OLD_BARK, seed);
        vec3  dark  = species == ALDER ? vec3(0.028, 0.023, 0.019) : vec3(0.030, 0.024, 0.018);
        vec3  pale  = species == ALDER ? vec3(0.125, 0.105, 0.084) : vec3(0.185, 0.150, 0.110);
        albedo      = mix(dark, pale, mix(0.55, grain, close));
        relief      = species == BUSH ? 0.0 : 1.0;
    }
    if (relief * close > 0.01)
    {
        // Lean the surface the way the furrows fall, from their height a little to either side.
        const float STEP = 0.012;
        vec3  across = normalize(inAcross);
        vec3  side   = normalize(cross(vec3(0.0, 1.0, 0.0), vec3(q.x, 0.0, q.z) + vec3(1e-4)));
        bool  old    = species != BIRCH && species != PINE && species != CONIFER;
        float here   = old ? ridges(at * OLD_BARK, seed) : furrows(at * 19.0, seed);
        float there  = old ? ridges((at + side * STEP) * OLD_BARK, seed) : furrows((at + side * STEP) * 19.0, seed);
        vec3  round  = normalize(cross(normalize(inAlong), n));
        n            = normalize(n + round * clamp((here - there) * 1.8, -0.7, 0.7) * relief * close);
        proud        = mix(1.0, here, relief * close);
        albedo      *= mix(1.0, 0.52 + 0.70 * here, relief * close * 0.8);
    }
    // Moss and lichen, green on the side the rain runs down and about the foot.
    float damp = habitat.weather.z;
    float moss = smoothstep(0.45, 0.75, valueNoise3(q * vec3(5.0, 2.0, 5.0) + seed) +
                                            0.45 * exp(-inInTree.y * 0.9) + 0.18 * inNormal.y);
    moss *= smoothstep(0.03, 0.10, radius) * (species == BIRCH || species == PINE ? 0.35 : 0.8);
    albedo = mix(albedo, vec3(0.048, 0.066, 0.020), moss * 0.7);

    // Rain runs down the trunk in streaks: dark and shining there, half dry between them.
    float streaks = smoothstep(0.30, 0.65, valueNoise3(vec3(q.x * 9.0, q.y * 0.35, q.z * 9.0) + seed));
    float wet     = damp * mix(0.55, 1.0, streaks);
    albedo *= 1.0 - 0.50 * wet;

    float open  = mix(0.60, 1.0, inShade.x);
    float under = mix(0.70, 1.0, smoothstep(0.75, 0.15, rise));  // boughs stand in the crown's shade
    vec3  color = albedo * (ambientLight(p, n) + groundGlow(p, n)) * open * under;
    for (int i = 0; i < 2; ++i)
    {
        vec4 sun = i == 0 ? inSun0 : inSun1;
        if (sun.w < -0.5 || sun.g <= 0.0)
        {
            continue;
        }
        vec3  toward = beamDirection(p, int(sun.w + 0.5));
        float facing = dot(n, toward);
        if (facing <= 0.0)
        {
            continue;
        }
        float reach   = inShade[1 + i] * treeShadow(inCameraRelative, n, int(sun.w + 0.5));
        vec3  between = normalize(toward + view);
        float shine   = 0.25 * wet * pow(max(dot(n, between), 0.0), 36.0);
        color += sun.rgb * reach * facing * (albedo + vec3(shine));
    }
    float glance = pow(1.0 - max(dot(n, view), 0.0), 5.0);
    color += ambientLight(p, reflect(-view, n)) * open * under * wet * proud * (0.006 + 0.16 * glance);

    outColor = vec4(color * inTransmittance + inInscatter, length(inCameraRelative));
}
