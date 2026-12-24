#version 450

// Stones and driftwood near by: speckled, veined, mossy on top, dark and shining where the lake or
// the rain has wetted them, and shaded where they meet the ground.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "noise.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 0
#include "shadow.glsl"

layout(location = 0) in vec3 inNormal;
layout(location = 1) in vec3 inCameraRelative;
layout(location = 2) in vec3 inOn;
layout(location = 3) in vec3 inPlace;
layout(location = 4) flat in vec3 inSun;
layout(location = 5) flat in vec4 inTowardSun;
layout(location = 6) flat in vec3 inFill;
layout(location = 7) flat in vec3 inTransmittance;
layout(location = 8) flat in vec3 inInscatter;
layout(location = 9) flat in vec4 inStone;
layout(location = 10) flat in vec3 inUp;

layout(location = 0) out vec4 outColor;

// The same stones as the ground is painted with (stoneColor in land.glsl): washed out of the
// hills, greys, a few browns, now and then a pale one.
vec3 stoneAlbedo(float pick, float grey)
{
    vec3 cool = mix(vec3(0.150, 0.148, 0.142), vec3(0.265, 0.258, 0.242), grey);
    vec3 warm = vec3(0.205, 0.168, 0.128);
    vec3 pale = vec3(0.400, 0.390, 0.365);
    return pick < 0.72 ? cool : (pick < 0.93 ? mix(warm, cool, 0.5 * grey) : pale);
}

// Fades detail of a given size (m) out as it shrinks under a pixel.
float resolved(float footprint, float size) { return 1.0 - smoothstep(0.3 * size, 0.7 * size, footprint); }

void main()
{
    vec3  view      = normalize(inCameraRelative);
    vec3  n         = normalize(inNormal);
    float footprint = length(fwidth(inOn));
    float size      = max(inPlace.z, 0.01);
    bool  wood      = inStone.w > 0.5;

    // The grain of it, and its relief.
    float relief = 0.0;
    vec3  albedo;
    if (wood)
    {
        // Silvered by sun and water, cracked along the grain.
        vec3  q    = vec3(inOn.x * 3.0, inOn.yz * 55.0);
        float line = mix(0.5, valueNoise3(q), resolved(footprint, 0.02));
        float wide = valueNoise3(vec3(inOn.x * 1.5, inOn.yz * 14.0));
        albedo     = mix(vec3(0.150, 0.128, 0.104), vec3(0.300, 0.282, 0.250), 0.55 * line + 0.45 * wide);
        albedo *= 1.0 - 0.6 * smoothstep(0.34, 0.20, line);
        relief = 0.0035 * line;
    }
    else
    {
        float scale  = 1.0 / clamp(size * 0.55, 0.012, 0.16);
        float broad  = valueNoise3(inOn * scale);
        float middle = mix(0.5, valueNoise3(inOn * scale * 3.7 + 5.0), resolved(footprint, 0.27 / scale));
        float speck  = mix(0.5, valueNoise3(inOn * 420.0), resolved(footprint, 0.0024));
        float grain  = mix(0.5, valueNoise3(inOn * 95.0), resolved(footprint, 0.0105));
        albedo       = stoneAlbedo(inStone.x, inStone.y);
        albedo *= 0.66 + 0.40 * broad + 0.26 * middle;
        albedo *= 0.86 + 0.28 * mix(grain, speck, 0.5);
        // Bands of another mineral through some of them.
        if (inStone.z > 0.80)
        {
            float bent = dot(inOn, normalize(vec3(0.4, 1.0, 0.3))) * 26.0 / clamp(size * 6.0, 0.4, 3.0) + 1.4 * broad;
            float vein = smoothstep(0.90, 0.985, 0.5 + 0.5 * sin(bent * 6.2832));
            albedo     = mix(albedo, vec3(0.42, 0.41, 0.38), 0.6 * vein * resolved(footprint, 0.02));
        }
        relief = size * 0.045 * middle + 0.0016 * grain;
        // Moss and lichen on the bigger ones, on top and out of the water's reach.
        float mossy = smoothstep(0.22, 0.5, size) * smoothstep(0.35, 0.8, dot(n, inUp)) * smoothstep(0.25, 0.6, inPlace.y);
        float patchy = smoothstep(0.56, 0.72, 0.6 * broad + 0.55 * valueNoise3(inOn * 21.0) - 0.05);
        albedo = mix(albedo, vec3(0.050, 0.066, 0.024) * (0.7 + 0.6 * grain), 0.8 * mossy * patchy);
    }
    // The relief leans the normal, from how it changes across the pixel (Mikkelsen's bump mapping).
    vec3  dpdx  = dFdx(inCameraRelative);
    vec3  dpdy  = dFdy(inCameraRelative);
    float dhdx  = dFdx(relief);
    float dhdy  = dFdy(relief);
    vec3  r1    = cross(dpdy, n);
    vec3  r2    = cross(n, dpdx);
    float det   = dot(dpdx, r1);
    vec3  lean  = sign(det) * (dhdx * r1 + dhdy * r2);
    n           = normalize(max(abs(det), 1e-12) * n - lean);

    // Wet from the rain all over, soaked at the waterline and under it, with a slime of algae there.
    float edge  = 0.05 + 0.09 * valueNoise3(inOn * 6.0);
    float lake  = 1.0 - smoothstep(edge, edge + 0.07, inPlace.y);
    float rain  = habitat.weather.z * (wood ? 0.55 : mix(0.60, 0.92, valueNoise3(inOn * 3.1 + 17.0)));
    float wet   = max(rain, lake);
    albedo      = mix(albedo, albedo * vec3(0.60, 0.62, 0.42), smoothstep(0.02, -0.12, inPlace.y));
    vec3 soaked = pow(albedo, vec3(1.12)) * 0.58;
    albedo      = mix(albedo, soaked, wet);

    // Where it meets the ground little light gets in.
    float tucked = smoothstep(-0.02 * size, min(0.32 * size, 0.16), inPlace.x);
    float under  = 0.5 + 0.5 * dot(n, inUp);
    float open   = mix(0.30, 1.0, tucked) * mix(0.55, 1.0, smoothstep(0.05, 0.55, under));

    vec3  toward = inTowardSun.xyz;
    vec3  sun    = inSun * treeShadow(inCameraRelative, n, int(inTowardSun.w + 0.5));
    vec3  p      = inCameraRelative + frame.cameraPosition.xyz;
    float facing = max(dot(n, toward), 0.0);
    vec3  color  = albedo * (sun * facing * mix(0.6, 1.0, tucked) + (ambientLight(p, n) + inFill) * open);

    // The film of water: the sun in it, broadened by the grain, and the land and light overhead.
    float gloss   = wet * (wood ? 0.35 : 1.0) * smoothstep(-0.04, 0.0, inPlace.y);
    float rough   = mix(0.55, 0.23, gloss);
    float a2      = rough * rough * rough * rough;
    vec3  halfway = normalize(toward - view);
    float nh      = max(dot(n, halfway), 0.0);
    float vh      = max(dot(-view, halfway), 0.0);
    float nv      = max(dot(-view, n), 0.0);
    float d       = nh * nh * (a2 - 1.0) + 1.0;
    float f       = 0.028 + 0.972 * pow(1.0 - vh, 5.0);
    float shine   = facing > 0.0 ? f * min(a2 / (d * d) / (4.0 * max(vh, 0.2)), 24.0) : 0.0;
    float sheen   = 0.028 + 0.60 * pow(1.0 - nv, 5.0);
    vec3  mirrored = reflect(view, n);
    color += gloss * (sun * facing * shine + habitat.ambientUp.rgb * sheen * open * smoothstep(-0.3, 0.5, dot(mirrored, inUp)));

    outColor = vec4(color * inTransmittance + inInscatter, length(inCameraRelative));
}
