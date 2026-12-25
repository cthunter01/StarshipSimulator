#version 450

// Rivers and lakes: the surface over the bed the landscape pass drew. It shows the bed through
// clear, faintly green water, and reflects what is really there: the far bank, trees and houses in
// view (by marching the reflected ray through the solid picture), and beyond the edge of the view
// the land overhead and the bright ends (surroundings.glsl). Waves too small to draw are not lost:
// what they would have done to the light widens the reflections and the sun's glitter instead.
// The surface is a level surface of spin gravity: a cylinder around the axis.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "noise.glsl"
#include "terrain_colors.glsl"
#define SHADOW_UNIFORM 3
#define SHADOW_SAMPLER 4
#include "shadow.glsl"
#include "clouds.glsl"
#include "sky_glass.glsl"
#include "surroundings.glsl"
#include "viaduct.glsl"
#include "wind.glsl"

layout(location = 0) in vec2 inCell;
layout(location = 1) in vec3 inCameraRelative;

layout(set = 2, binding = 0) uniform sampler2D heightMap;
layout(set = 2, binding = 1) uniform sampler2D profileMap;  // z, radius, inward normal (z, r)
layout(set = 2, binding = 2) uniform sampler2D coverMap;
layout(set = 2, binding = 3) uniform sampler2D arcMap;
layout(set = 2, binding = 5) uniform sampler2D cloudMap;
layout(set = 2, binding = 6) uniform sampler2D shoreMap;
layout(set = 2, binding = 7) uniform sampler2D solidMap;    // colour, and distance in alpha
layout(set = 2, binding = 8) uniform sampler2D viaductMap;  // viaduct.glsl

layout(location = 0) out vec4 outColor;

const vec3 ABSORPTION = vec3(0.46, 0.115, 0.135);   // per metre: a clear lake below limestone hills
const vec3 SCATTERING = vec3(0.0042, 0.0150, 0.0150);  // light scattered back out by the water

// The wind's work at a place: its slope variance (mean square), in moving cat's paws with calm
// lanes between: the same gusts as go through the grass (gust in cover.glsl). Quieter near a shore,
// and quietest behind the one the wind comes over.
float windVariance(vec2 uv, vec2 cell, float t, float shore)
{
    vec2  back    = WIND_WAY * landscape.mode.y * t;
    float broad   = evenNoise((uv - 1.15 * back) / 17.0);
    float small   = evenNoise((uv - 0.85 * back) / 4.1);
    float lanes   = 0.5 + 0.7 * evenGradient((uv - 0.25 * back) / vec2(118.0, 67.0)).x;
    float gust    = smoothstep(0.25, 0.9, broad) * (0.55 + 0.7 * small) * (0.45 + 0.75 * lanes) + 0.30 * lanes;
    // Eighteen metres upwind: land, and trees on it?
    vec2  upwind  = heightUv(cell - WIND_WAY * 18.0 / vec2(landscape.heights.w * landscape.grid.w, landscape.grid.z));
    float open    = smoothstep(-14.0, 16.0, -textureLod(shoreMap, upwind, 0.0).r * SHORE_REACH) *
                 (1.0 - 0.6 * smoothstep(0.3, 0.7, textureLod(coverMap, upwind, 1.0).r));
    float reach   = (0.25 + 0.75 * smoothstep(0.0, 45.0, -shore)) * mix(0.45, 1.0, open);
    return mix(0.0010, 0.0115, clamp(gust, 0.0, 1.0) * reach * clamp(0.55 + 0.11 * landscape.mode.y, 0.7, 1.6));
}

// The slope of the waves big enough to see, and what variance is left in those that are not.
vec2 waveSlope(vec2 uv, float t, float variance, out float unseen)
{
    vec2  dx    = dFdx(uv);
    vec2  dy    = dFdy(uv);
    vec2  slope = vec2(0.0);
    unseen      = 0.12 * variance;  // capillary ripples, always too small to draw
    const int WAVES  = 12;
    float     length = 3.4;
    for (int i = 0; i < WAVES; ++i)
    {
        // Round the wind's direction, the short ones the most scattered.
        float spread = (0.35 + 0.075 * float(i)) * (hash12(vec2(float(i), 2.3)) * 2.0 - 1.0) * 2.0;
        float angle  = 1.104 + spread;  // WIND_WAY
        vec2  dir    = vec2(cos(angle), sin(angle));
        float k      = 2.0 * PI / length;
        // Ripples come in short crests: bend each train of waves by slow noise.
        float bend   = 5.5 * evenNoise(uv / (length * 3.1) + float(i) * 13.7);
        float phase  = k * dot(dir, uv) - sqrt(9.81 * k + 7.3e-5 * k * k * k) * t + bend + 6.28 * hash12(vec2(float(i), 9.1));
        float share  = 2.0 * variance / float(WAVES);  // amplitude squared of this wave's slope
        float pixel  = k * (abs(dot(dir, dx)) + abs(dot(dir, dy)));
        float seen   = exp(-0.70 * pixel * pixel);
        slope += dir * (sqrt(share) * seen * cos(phase));
        unseen += 0.5 * share * (1.0 - seen * seen);
        length *= 0.735;
    }
    return slope;
}

vec2 screenUv(vec4 clip) { return vec2(0.5 + 0.5 * clip.x / clip.w, 0.5 - 0.5 * clip.y / clip.w); }

// Marches the reflected ray through the solid picture. rgb: what it hit; a: how far to trust it.
vec4 reflectedInView(vec3 from, vec3 dir, float smear, vec3 up)
{
    float t    = 0.35 + 0.004 * length(from);
    float last = 0.0;
    // Out to the same distance in fewer, longer steps, or in shorter ones that slip past less.
    int   steps  = highDetail() ? 62 : (lighterDetail() ? 20 : 34);
    float longer = highDetail() ? 1.14 : (lighterDetail() ? 1.50 : 1.27);
    for (int i = 0; i < steps; ++i)
    {
        vec3 q    = from + dir * t;
        vec4 clip = frame.viewProjection * vec4(q, 1.0);
        if (clip.w <= 0.02)
        {
            return vec4(0.0);
        }
        vec2 uv = screenUv(clip);
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0)
        {
            return vec4(0.0);
        }
        float seen = textureLod(solidMap, uv, 0.0).a;
        float ray  = length(q);
        if (ray > seen)
        {
            // Went behind something between the last step and this one: home in on it.
            float low  = last;
            float high = t;
            for (int k = 0; k < 6; ++k)
            {
                float middle = 0.5 * (low + high);
                vec3  m      = from + dir * middle;
                vec4  mc     = frame.viewProjection * vec4(m, 1.0);
                float there  = textureLod(solidMap, screenUv(mc), 0.0).a;
                if (length(m) > there)
                {
                    high = middle;
                }
                else
                {
                    low = middle;
                }
            }
            vec3  hit   = from + dir * high;
            vec4  hc    = frame.viewProjection * vec4(hit, 1.0);
            vec2  at    = screenUv(hc);
            float there = textureLod(solidMap, at, 0.0).a;
            // The farther behind what is drawn there, the less it can be what the ray met.
            float trust = 1.0 - smoothstep(0.4, 1.0, (length(hit) - there) / (0.06 * length(hit) + 1.5 * (high - low)));
            if (trust <= 0.0)
            {
                // Passed behind something thin or near: what lies beyond is hidden from us.
                last = t;
                t *= longer;
                continue;
            }
            // The waves smear the picture up and down, far more than sideways.
            vec4  shifted = frame.viewProjection * vec4(hit + up * (smear * high), 1.0);
            vec2  tall    = shifted.w > 0.02 ? screenUv(shifted) - at : vec2(0.0);
            vec3  sum     = vec3(0.0);
            float weight  = 0.0;
            for (int k = -3; k <= 3; ++k)
            {
                vec2 tap = clamp(at + tall * (float(k) / 3.0), vec2(0.002), vec2(0.998));
                vec4 s   = textureLod(solidMap, tap, 0.0);
                float w  = exp(-0.22 * float(k * k)) * (s.a > length(from) ? 1.0 : 0.02);
                // One bright pixel, a wire or a window, must not outshine all the others.
                w /= 1.0 + 6.0 * dot(max(s.rgb, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
                sum += min(s.rgb, vec3(8.0)) * w;
                weight += w;
            }
            vec2 margin = smoothstep(vec2(0.0), vec2(0.06), min(at, 1.0 - at));
            return vec4(sum / max(weight, 1e-3), margin.x * margin.y * trust);
        }
        last = t;
        t *= longer;
    }
    return vec4(0.0);
}

void main()
{
    vec4  profile = textureLod(profileMap, profileUv(inCell.y), 0.0);
    float depth   = waterLevel(profile) - decodeHeight(textureLod(heightMap, heightUv(inCell), 0.0).r);
    if (depth <= 0.0)
    {
        discard;  // dry land (the ground here is above the water level)
    }
    float theta   = inCell.x * landscape.grid.w;
    vec3  radial  = vec3(cos(theta), sin(theta), 0.0);
    vec3  around  = vec3(-sin(theta), cos(theta), 0.0);
    vec3  along   = vec3(0.0, 0.0, -profile.w) + radial * profile.z;  // down the profile
    vec3  level   = vec3(0.0, 0.0, profile.z) + radial * profile.w;   // faces the axis
    if (landscape.extent.z > 0.5)
    {
        // The floor slopes, the water does not: its surface faces straight up, toward the axis.
        along = vec3(0.0, 0.0, 1.0);
        level = -radial;
    }
    vec3  p        = inCameraRelative + frame.cameraPosition.xyz;
    vec2  uv       = vec2(theta * landscape.heights.w, inCell.y * landscape.grid.z);
    float distance = length(inCameraRelative);
    vec3  view     = inCameraRelative / max(distance, 1e-3);
    float shore    = textureLod(shoreMap, heightUv(inCell), 0.0).r * SHORE_REACH;
    float t        = frame.time.x;

    float unseen;
    float variance = windVariance(uv, inCell, t, shore) * smoothstep(0.0, 0.25, depth);
    vec2  slope    = waveSlope(uv, t, variance, unseen);
    vec3  n        = normalize(level - slope.x * around - slope.y * along);
    // A wave facing away from the eye cannot be seen: lean it back until it can.
    float away     = dot(n, view);
    n              = away > -0.02 ? normalize(n - view * (away + 0.02)) : n;

    float cosView  = clamp(dot(-view, n), 0.0, 1.0);
    float rough    = sqrt(unseen);
    // Fresnel averaged over the waves in the pixel (after Bruneton et al. 2010).
    float fresnel  = 0.02 + 0.98 * pow(1.0 - cosView, 5.0 * exp(-2.69 * rough)) / (1.0 + 22.7 * pow(rough, 1.5));
    fresnel *= smoothstep(0.0, 0.05, depth);  // a film too thin to float over the stones
    // Down to the bed and back up: the slant path through the water.
    float slant    = sqrt(max(1.0 - (1.0 - pow(dot(-view, level), 2.0)) / 1.77, 0.1));
    float path     = depth * (1.0 + 1.0 / slant);
    vec3  through  = exp(-ABSORPTION * path) * (1.0 - fresnel);
    Haze  haze     = aerialPerspective(frame.cameraPosition.xyz, p);

    // The bed, bent by the waves.
    vec2 here   = gl_FragCoord.xy * frame.viewport.zw;
    vec4 bent   = frame.viewProjection * vec4(inCameraRelative - (slope.x * around + slope.y * along) * min(depth, 2.5) * 0.45, 1.0);
    vec2 bedUv  = clamp(screenUv(bent), vec2(0.001), vec2(0.999));
    vec4 bed    = textureLod(solidMap, bedUv, 0.0);
    bed         = bed.a < distance ? textureLod(solidMap, here, 0.0) : bed;

    // What the surface reflects.
    vec3 r      = reflect(view, n);
    vec3 up     = level;
    float rise  = dot(r, up);
    r           = rise < 0.01 ? normalize(r + up * (0.01 - rise)) : r;
    vec4 near   = reflectedInView(inCameraRelative + up * 0.02, r, 1.6 * rough, up);
    vec3 mirrored = near.rgb;
    if (near.a < 1.0)
    {
        // Out of the picture, or hidden in it: from what is known of the land and its viaducts, the
        // nearer over the farther.
        vec3  way    = normalize(r + up * rough);
        float blur   = 0.012 + 1.2 * rough;
        float landAt = 1e6;
        float bridgeAt;
        // Looked down on, water mirrors so little that the bank in it is hardly missed: the lighter
        // picture looks for the bank only where there is some of it to see.
        float worth  = lighterDetail() ? smoothstep(0.04, 0.09, fresnel) : 1.0;
        vec4  land   = vec4(0.0);
        if (worth > 0.0)
        {
            land = landMet(heightMap, profileMap, coverMap, shoreMap, arcMap, cloudMap, p, way, blur, landAt);
            land.a *= worth;
        }
        vec4  bridge = viaductMet(viaductMap, cloudMap, landscape.mode.z, landscape.mode.w, p, way, blur, bridgeAt);
        vec3  beyond = vec3(0.0);
        if ((1.0 - land.a) * (1.0 - bridge.a) > 0.004)
        {
            beyond = surroundings(coverMap, shoreMap, arcMap, cloudMap, p, way, 0.03 + 2.0 * rough);
        }
        vec4 first  = landAt < bridgeAt ? land : bridge;
        vec4 second = landAt < bridgeAt ? bridge : land;
        beyond      = mix(mix(beyond, second.rgb, second.a), first.rgb, first.a);
        mirrored    = mix(beyond, near.rgb, near.a);
    }

    // The sun's glitter: how many of the waves in this pixel are tilted to throw it at the eye.
    vec3 glitter = vec3(0.0);
    vec3 direct  = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3 beam = beamLight(p, level, i);
        if (max(beam.r, max(beam.g, beam.b)) <= 0.0)
        {
            continue;
        }
        vec3  towardSun = beamDirection(p, i);
        float shade     = terrainShadow(heightMap, profileMap, arcMap, p, towardSun, 0.5 + 0.004 * distance, hillReach(p, i)) *
                      treeShadow(inCameraRelative, level, i) * cloudShade(cloudMap, p, towardSun);
        beam *= shade;
        direct += beam;
        vec3  h     = normalize(towardSun - view);
        float hz    = max(dot(h, level), 0.05);
        vec2  tilt  = vec2(dot(h, around), dot(h, along)) / hz + slope;
        float s2    = 0.5 * unseen + 2.0e-5;
        float facet = exp(-0.5 * dot(tilt, tilt) / s2) / (2.0 * PI * s2);
        float f     = 0.02 + 0.98 * pow(1.0 - max(dot(-view, h), 0.0), 5.0);
        // Irradiance across the beam; the scene's units leave out Lambert's 1/pi.
        vec3  sun   = beam / max(dot(level, towardSun), 0.05);
        glitter += PI * sun * f * facet / (4.0 * max(cosView, 0.12) * hz * hz * hz * hz);
    }
    glitter *= smoothstep(0.0, 0.08, depth);

    vec3 lit     = direct + ambientLight(p, level);
    vec3 scatter = SCATTERING * lit * (1.0 - exp(-ABSORPTION * path)) * (1.0 - fresnel) * 2.2;
    vec3 surface = mirrored * fresnel + scatter + min(glitter, vec3(60.0));
    // The bed's colour already carries the haze in front of it: keep that part, and add the rest.
    outColor = vec4(min(bed.rgb * through + surface * haze.transmittance + haze.inscatter * (1.0 - through), vec3(200.0)),
                    distance);
}
