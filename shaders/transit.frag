#version 450

// The tramway: ballast and steel rails, concrete piers and platforms, and the trams themselves,
// painted with a window band that lights up at night. A drawn railway's surfaces are in
// railway.glsl.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "noise.glsl"
#define SHADOW_UNIFORM 3
#define SHADOW_SAMPLER 3
#include "shadow.glsl"
#include "clouds.glsl"
#include "sky_glass.glsl"
#include "lit.glsl"

layout(location = 0) in vec3 inNormal;
layout(location = 1) in vec2 inUv;
layout(location = 2) flat in uint inMaterial;
layout(location = 3) in vec3 inCameraRelative;
layout(location = 4) flat in uint inTint;
layout(location = 5) in vec3 inLocal;
layout(location = 6) flat in vec3 inEye;
layout(location = 7) in vec3 inLocalNormal;

layout(set = 2, binding = 0) uniform sampler2D heightMap;
layout(set = 2, binding = 1) uniform sampler2D profileMap;
layout(set = 2, binding = 2) uniform sampler2D arcMap;
layout(set = 2, binding = 4) uniform sampler2D cloudMap;
layout(set = 2, binding = 5) uniform sampler2D coverMap;  // woods, wetness, near a town
layout(set = 2, binding = 6) uniform sampler2D shoreMap;  // distance to the nearest shore
layout(set = 2, binding = 7) uniform sampler2D stoneMap;  // the crushed stone's relief

// Must match StarshipSimulator::TransitShade; the first one only counts the rest.
struct Shade
{
    vec4 position;  // xyz: a car's middle on the rail head, from the camera; w: how many follow
    vec4 forward;   // xyz: the way it faces, w: half its length
};
layout(std430, set = 2, binding = 8) readonly buffer Shades { Shade shades[]; };

#include "railway.glsl"

layout(location = 0) out vec4 outColor;

// Must match StarshipSimulator::transit_material.
const uint BALLAST = 0u, RAIL = 1u, PIER = 2u, PLATFORM = 3u;
const uint BODY = 4u, GLASS = 5u, ROOF = 6u, SKIRT = 7u, DECK = 8u;

const vec3 LIVERY[4] = vec3[](vec3(0.42, 0.13, 0.09), vec3(0.10, 0.26, 0.34),
                              vec3(0.30, 0.34, 0.12), vec3(0.40, 0.33, 0.10));

// How much of the light from above the trains leave to a point of the track: the share of the sky a
// long flat floor covers, with its ends.
float underTrains(vec3 rel, vec3 up)
{
    const float HALF = 1.33, FLOOR = 0.62;  // half its width, and how high its boxes hang
    float left = 1.0;
    int   cars = int(shades[0].position.w + 0.5);
    for (int k = 1; k <= cars; ++k)
    {
        vec3  from  = rel - shades[k].position.xyz;
        vec3  ahead = shades[k].forward.xyz;
        float z     = dot(from, ahead);
        float reach = shades[k].forward.w;
        float y     = dot(from, up);
        if (abs(z) > reach + 3.0 || y > 0.3 || y < -2.0)
        {
            continue;
        }
        float x  = dot(from, cross(up, ahead));
        float h  = FLOOR - y;
        float h2 = h * h;
        vec2  a  = vec2(HALF - x, HALF + x);
        vec2  b  = vec2(reach - z, reach + z);
        vec2  sx = a / sqrt(a * a + h2);
        vec2  sz = b / sqrt(b * b + h2);
        left    *= 1.0 - 0.94 * saturate(0.5 * (sx.x + sx.y)) * saturate(0.5 * (sz.x + sz.y));
    }
    return left;
}

// A drawn railway's surface under the light: what it scatters, what it mirrors (all of it is wet),
// and the sun's glint, dimmed by whatever has dimmed the light itself.
vec3 railwayLight(vec3 p, vec3 n)
{
    vec3    view    = normalize(inCameraRelative);
    Surface s       = railwaySurface(inMaterial, inUv, n, p, inLocal, normalize(inLocalNormal), inEye,
                                     inTint, inCameraRelative);
    bool inside = inMaterial >= IN_WALL && inMaterial <= IN_LAMP;
    vec3 light  = surfaceLight(heightMap, profileMap, arcMap, cloudMap, p, s.normal, inCameraRelative);
    vec3 around = ambientLight(p, s.normal);
    if (isTrack(inMaterial))
    {
        s.open *= underTrains(inCameraRelative, localUp(p));
    }
    light = (max(light - around, vec3(0.0)) * s.sunny) + (around * s.open);
    if (inside)
    {
        light = (light * 0.35) + (insideLight() * 1.6);  // what comes in at the windows
    }
    if (inMaterial == CAR_WHEEL || inMaterial == CAR_UNDER || (inMaterial >= CAR_CASE && inMaterial <= RUBBER))
    {
        // Sunlight comes back up off the ballast to either side.
        light += habitat.sunColor.rgb * vec3(0.036, 0.034, 0.030) * habitat.atmosphere.w *
                 (0.75 - 0.45 * dot(s.normal, localUp(p))) * smoothstep(0.1, 1.0, abs(inLocal.x));
    }
    vec3 colour = (s.albedo * light) + s.glow;
    if (s.gloss > 0.0 && !inside)
    {
        vec3  r       = reflect(view, s.normal);
        float fresnel = s.metal + ((1.0 - s.metal) * pow(1.0 - saturate(-dot(view, s.normal)), 5.0));
        // A tighter glint means a truer mirror.
        float soft = 2.2 / sqrt(s.round_) - 0.07;
        // Near glass mirrors the hills and trees close by; paint and rails only what is far, blurred,
        // and that only where they mirror enough of it to be seen. The lighter picture looks for
        // nothing near, and paint makes do with a glimmer.
        bool  glass  = s.round_ > 4000.0;
        float mirror = glass ? 1.0 : step(120.0, s.round_) * smoothstep(0.045, 0.080, fresnel);
        mirror       = lighterDetail() && !glass ? 0.0 : mirror;
        float near   = highDetail() ? 140.0 : (lighterDetail() ? 0.0 : 60.0);  // m
        vec3  seen   = mirror < 1.0 ? glimmer(p, r, max(soft, 0.0)) : vec3(0.0);
        if (mirror > 0.0)
        {
            seen = mix(seen, surroundings(p, r, max(soft, 0.0), glass && length(inCameraRelative) < near), mirror);
        }
        colour += seen * (fresnel * s.gloss);
        vec3 direct = max(light - (around * s.open), vec3(0.0));
        for (int i = 0; i < beamCount(); ++i)
        {
            vec3  toward = beamDirection(p, i);
            float facing = max(dot(s.normal, toward), 0.12);
            float glint  = pow(saturate(dot(r, toward)), s.round_) * min(0.04 * s.round_ + 0.3, 40.0);
            colour += min(direct / facing, habitat.sunColor.rgb) * (glint * fresnel * s.gloss);
        }
    }
    return colour;
}

void main()
{
    vec3 p = inCameraRelative + frame.cameraPosition.xyz;
    vec3 n = normalize(inNormal);
    if (inMaterial >= STONES)
    {
        Haze air = aerialPerspective(frame.cameraPosition.xyz, p);
        outColor = vec4((railwayLight(p, n) * air.transmittance) + air.inscatter,
                        length(inCameraRelative));
        return;
    }
    vec3  albedo  = vec3(0.2);
    vec3  glow    = vec3(0.0);
    float night   = lightsOn();

    if (inMaterial == BALLAST)
    {
        // Crushed stone, with a sleeper showing through every 60 cm along the track (uv.x).
        float sleeper = 1.0 - step(0.34, fract(inUv.x / 0.62));
        albedo = mix(vec3(0.165, 0.160, 0.150), vec3(0.075, 0.055, 0.038), sleeper) *
                 (0.8 + 0.4 * valueNoise(inLocal.xz * 6.0));
    }
    else if (inMaterial == RAIL)
    {
        // Worn steel: the rail head is polished bright where the wheels run.
        albedo = mix(vec3(0.085, 0.075, 0.070), vec3(0.46, 0.47, 0.49),
                     step(0.6, dot(n, localUp(p))));
    }
    else if (inMaterial == DECK)
    {
        // A girder deck: sleepers along the top, painted steel down the sides.
        float sleeper = 1.0 - step(0.34, fract(inUv.x / 0.62));
        vec3  timber  = mix(vec3(0.105, 0.100, 0.095), vec3(0.075, 0.055, 0.038), sleeper);
        albedo        = mix(vec3(0.085, 0.090, 0.088), timber, step(0.6, dot(n, localUp(p))));
    }
    else if (inMaterial == PIER || inMaterial == PLATFORM)
    {
        albedo = vec3(0.30, 0.29, 0.275) * (0.9 + 0.2 * valueNoise(inUv * 8.0));
    }
    else if (inMaterial == GLASS)
    {
        // The window band: dark by day, warmly lit from inside once the mirrors close.
        albedo = vec3(0.035, 0.040, 0.045);
        float pane = step(0.06, fract(inUv.x * 12.0));
        glow = vec3(1.0, 0.86, 0.62) * (0.9 * night * pane);
        albedo = mix(vec3(0.10, 0.10, 0.11), albedo, pane);
    }
    else if (inMaterial == ROOF)
    {
        albedo = vec3(0.30, 0.30, 0.29);
    }
    else if (inMaterial == SKIRT)
    {
        albedo = vec3(0.055, 0.055, 0.060);
    }
    else
    {
        // The body: the line's livery above a cream band, and a headlight at each end.
        vec3  paint = LIVERY[inTint % 4u];
        float band  = smoothstep(0.30, 0.34, inUv.y) * (1.0 - smoothstep(0.62, 0.66, inUv.y));
        albedo      = mix(paint, vec3(0.62, 0.58, 0.50), band);
        float lamp  = step(0.82, abs(normalize(inLocal).z)) * step(0.55, inLocal.y);
        glow        = vec3(1.0, 0.94, 0.80) * (lamp * mix(0.35, 1.6, night));
    }

    vec3 light = surfaceLight(heightMap, profileMap, arcMap, cloudMap, p, n, inCameraRelative);
    Haze haze  = aerialPerspective(frame.cameraPosition.xyz, p);
    outColor   = vec4(((albedo * light) + glow) * haze.transmittance + haze.inscatter, length(inCameraRelative));
}
