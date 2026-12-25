#version 450

// Stones and driftwood near by: speckled, veined, mossy on top, dark and shining where the lake or
// the rain has wetted them, and shaded where they meet the ground.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "noise.glsl"
#include "stone_color.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 0
#include "shadow.glsl"
#include "ripple_light.glsl"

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

// Noise and which way it rises, x: 0 .. 1, yzw: d/dp. From integers, so that where one cell meets
// the next both have the same numbers to the last bit: a stone is looked at from a hand away.
vec4 rockNoise(vec3 p)
{
    vec3  i  = floor(p);
    vec3  f  = p - i;
    vec3  u  = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec3  du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    uvec3 c  = uvec3(ivec3(i));
    float v[8];
    for (uint k = 0u; k < 8u; ++k)
    {
        uint h = (c.x + (k & 1u)) * 0x8DA6B343u ^ (c.y + ((k >> 1u) & 1u)) * 0xD8163841u ^ (c.z + (k >> 2u)) * 0xCB1AB31Fu;
        h      = (h ^ (h >> 15u)) * 0x2C1B3C6Du;
        h      = (h ^ (h >> 12u)) * 0x297A2D39u;
        v[k]   = float((h ^ (h >> 15u)) & 0xFFFFu) / 65535.0;
    }
    float x00 = mix(v[0], v[1], u.x);
    float x10 = mix(v[2], v[3], u.x);
    float x01 = mix(v[4], v[5], u.x);
    float x11 = mix(v[6], v[7], u.x);
    float y0  = mix(x00, x10, u.y);
    float y1  = mix(x01, x11, u.y);
    float dx  = mix(mix(v[1] - v[0], v[3] - v[2], u.y), mix(v[5] - v[4], v[7] - v[6], u.y), u.z);
    return vec4(mix(y0, y1, u.z), du * vec3(dx, mix(x10 - x00, x11 - x01, u.z), y1 - y0));
}

// The same relief, creased along its middle height.
vec4 folded(vec4 noise)
{
    float side = noise.x < 0.5 ? -1.0 : 1.0;
    return vec4(side * (2.0 * noise.x - 1.0), 2.0 * side * noise.yzw);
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

    // The grain of it, and its relief (rise: which way that climbs, and how steeply).
    vec3  rise = vec3(0.0);
    vec3  albedo;
    float broad = 0.5;
    if (wood)
    {
        // Silvered by sun and water, cracked along the grain.
        vec3  q      = vec3(inOn.x * 3.0, inOn.yz * 55.0);
        float line   = mix(0.5, rockNoise(q).x, resolved(footprint, 0.02));
        float wide   = rockNoise(vec3(inOn.x * 1.5, inOn.yz * 14.0)).x;
        albedo       = mix(vec3(0.150, 0.128, 0.104), vec3(0.300, 0.282, 0.250), 0.55 * line + 0.45 * wide);
        albedo *= 1.0 - 0.6 * smoothstep(0.34, 0.20, line);
        // From how the relief changes across the pixel (Mikkelsen's bump mapping).
        float relief = 0.0035 * line;
        vec3  dpdx   = dFdx(inCameraRelative);
        vec3  dpdy   = dFdy(inCameraRelative);
        vec3  r1     = cross(dpdy, n);
        vec3  r2     = cross(n, dpdx);
        float det    = dot(dpdx, r1);
        rise         = sign(det) * (dFdx(relief) * r1 + dFdy(relief) * r2) / max(abs(det), 1e-12);
    }
    else
    {
        // Lumps and hollows, then the pits and grains of a broken or water-worn surface.
        // Small ones have been rolled smooth; the big ones are still rough, and broken along planes.
        float rough  = smoothstep(0.05, 0.40, size);
        float scale  = 1.0 / clamp(size * 0.55, 0.012, 0.26);
        vec4  lumps  = rockNoise(inOn * scale);
        // (Each octave on its own axes, or their grids would add up to stripes.)
        const mat3 TURNED = mat3(0.36, 0.48, -0.80, -0.80, 0.60, 0.0, 0.48, 0.64, 0.60);
        vec4  dents  = rockNoise(TURNED * inOn * (scale * 3.7) + 5.0);
        dents.yzw    = dents.yzw * TURNED;
        vec4  grains = rockNoise(inOn * 130.0);
        float middle = resolved(footprint, 0.27 / scale);
        float fine   = resolved(footprint, 0.0077);
        float speck  = mix(0.5, rockNoise(inOn * 480.0).x, resolved(footprint, 0.0021));
        broad        = lumps.x;
        dents        = mix(vec4(0.5, 0.0, 0.0, 0.0), dents, middle);
        grains       = mix(vec4(0.5, 0.0, 0.0, 0.0), grains, fine);
        // Where a face has broken off, the relief folds sharply instead of rolling.
        lumps        = mix(lumps, folded(lumps), 0.85 * rough);
        dents        = mix(dents, folded(dents), 0.75 * rough * middle);
        float pits   = smoothstep(0.26, 0.10, dents.x) * rough;
        albedo       = stoneColor(inStone.x, inStone.y);
        albedo *= 0.66 + mix(0.40, 0.26, rough) * broad + 0.26 * dents.x;
        albedo *= (0.74 + 0.52 * mix(grains.x, speck, 0.5)) * (1.0 - 0.25 * pits);
        // Bands of another mineral through some of them.
        if (inStone.z > 0.80)
        {
            vec3  across = normalize(vec3(inStone.x, inStone.y, fract(inStone.x * 41.0)) - 0.45);
            float bent   = dot(inOn, across) * 26.0 / clamp(size * 6.0, 0.4, 3.0) + 1.4 * broad;
            float vein   = smoothstep(0.90, 0.985, 0.5 + 0.5 * sin(bent * 6.2832));
            albedo       = mix(albedo, vec3(0.38, 0.37, 0.34), 0.55 * vein * resolved(footprint, 0.02));
        }
        rise = size * scale * (mix(0.050, 0.034, rough) * lumps.yzw + mix(0.016, 0.0095, rough) * 3.7 * dents.yzw) +
               mix(0.085, 0.17, rough) * grains.yzw;
        // Moss and lichen on the bigger ones, on top and out of the water's reach.
        float mossy  = smoothstep(0.22, 0.5, size) * smoothstep(0.35, 0.8, dot(n, inUp)) * smoothstep(0.25, 0.6, inPlace.y);
        float patchy = smoothstep(0.56, 0.72, 0.6 * broad + 0.55 * rockNoise(inOn * 21.0).x - 0.05);
        albedo       = mix(albedo, vec3(0.050, 0.066, 0.024) * (0.7 + 0.6 * grains.x), 0.8 * mossy * patchy);
        float crust  = smoothstep(0.60, 0.68, 0.5 * rockNoise(TURNED * inOn * 9.0 + 9.0).x + 0.3 * rockNoise(inOn * 41.0 + 3.0).x + 0.25 * grains.x) * smoothstep(0.10, 0.35, size) *
                      smoothstep(0.12, 0.35, inPlace.y) * resolved(footprint, 0.03);
        albedo       = mix(albedo, inStone.z > 0.5 ? vec3(0.300, 0.305, 0.262) : vec3(0.250, 0.180, 0.070), 0.42 * crust);
    }
    // The relief leans the normal, but only as far as it lies along the surface.
    n = normalize(n - (rise - n * dot(rise, n)));

    // Wet from the rain all over, soaked at the waterline and under it, with a slime of algae there.
    float edge  = 0.015 + 0.055 * rockNoise(inOn * 6.0).x;
    float lake  = 1.0 - smoothstep(edge, edge + 0.045, inPlace.y);
    float rain  = habitat.weather.z * (wood ? 0.55 : mix(0.60, 0.92, rockNoise(inOn * 3.1 + 17.0).x));
    float wet   = max(rain, lake);
    albedo      = mix(albedo, albedo * vec3(0.60, 0.62, 0.42), smoothstep(0.02, -0.12, inPlace.y));
    vec3 soaked = pow(albedo, vec3(1.12)) * 0.58;
    albedo      = mix(albedo, soaked, wet);

    // Where it meets the ground little light gets in.
    float tucked = smoothstep(-0.02 * size, min(0.32 * size, 0.16), inPlace.x);
    float under  = 0.5 + 0.5 * dot(n, inUp);
    float open   = mix(mix(0.52, 0.30, smoothstep(0.03, 0.15, size)), 1.0, tucked) * mix(0.55, 1.0, smoothstep(0.05, 0.55, under));

    vec3  p      = inCameraRelative + frame.cameraPosition.xyz;
    vec3  toward = inTowardSun.xyz;
    vec3  sun    = inSun * treeShadow(inCameraRelative, n, int(inTowardSun.w + 0.5));
    sun *= inPlace.y < 0.0 ? rippleLight(p, -inPlace.y, footprint) : 1.0;
    float facing = max(dot(n, toward), 0.0);
    // Sunlit gravel all round throws light back at it, least where its own shadow lies.
    const vec3 GRAVEL = vec3(0.190, 0.172, 0.140);
    vec3  level  = toward - inUp * dot(toward, inUp);
    float sunny  = 0.5 + 0.5 * dot(n, level) / max(length(level), 1e-3);
    vec3  thrown = sun * max(dot(inUp, toward), 0.0) * GRAVEL * mix(1.0, 0.45, wet) * (1.0 - under) * mix(0.40, 1.0, sunny);
    float dark   = mix(0.55, 1.0, tucked);
    vec3  color  = albedo * (sun * facing * mix(0.6, 1.0, tucked) + (ambientLight(p, n) + inFill) * open + thrown * dark);

    // The film of water: the sun in it, broadened by the grain, and the land and light overhead.
    float gloss   = wet * (wood ? 0.35 : 1.0) * smoothstep(-0.04, 0.0, inPlace.y);
    // A boulder's coarser face breaks the film up; it lies unbroken only on a polished pebble.
    float coarse  = smoothstep(0.10, 0.40, size);
    float rough   = mix(0.55, mix(0.24, 0.40, coarse) + 0.10 * (rockNoise(inOn * 31.0).x - 0.5), gloss);
    gloss *= mix(1.0, 0.65, coarse);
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
