#version 450

// Grass, tuft by tuft: each instance is a handful of blades, bent by their own weight and by the
// gusts that cross the meadow. Which tufts there are, and what they look like, follows from the
// ground alone (cover.glsl). No vertex buffers: a blade's vertices come from gl_VertexIndex.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "no_pixels.glsl"
#include "noise.glsl"
#include "clouds.glsl"
#include "cover.glsl"
#include "cover_ground.glsl"

layout(location = 0) out vec3 outNormal;
layout(location = 1) out vec3 outCameraRelative;
layout(location = 2) out vec3 outAlbedo;
layout(location = 3) out vec4 outLeaf;  // x: light kept out by what stands round it, y: how much
                                        // light comes through, z: gloss, w: 0 lit as a blade .. 1
                                        // as the ground it grows on
layout(location = 4) flat out vec3 outSun;
layout(location = 5) flat out vec4 outTowardSun;
layout(location = 6) flat out vec3 outFill;
layout(location = 7) flat out vec3 outTransmittance;
layout(location = 8) flat out vec3 outInscatter;
layout(location = 9) flat out vec3 outGround;  // the ground's normal

const vec3 STRAW = vec3(0.235, 0.190, 0.098);

void main()
{
    gl_Position = NOWHERE;

    int   segments  = int(coverDraw.extra.x + 0.5);
    int   perBlade  = 2 * segments + 1;
    int   blade     = gl_VertexIndex / perBlade;
    int   corner    = gl_VertexIndex % perBlade;
    float t         = float(corner / 2) / float(segments);
    float side      = corner == perBlade - 1 ? 0.0 : (corner % 2 == 0 ? -1.0 : 1.0);

    CoverSeed seed = coverSeed(gl_InstanceIndex);
    CoverSpot spot = coverSpot(seed.tile, seed.at, vec2(0.0));
    float presence = coverPresence(seed.rank, spot.distance);
    if (presence <= 0.0 || spot.barred || spot.depth > -0.03 || distanceToWindow(spot.p) < 34.0)
    {
        return;
    }
    vec3 pick = coverRandom(seed.key);

    // Where it may grow, and how tall: not on the path or the streets, short where feet go, long
    // and lush by the water, thin in the woods.
    vec4  town   = coverTown(spot);
    float clump  = valueNoise(spot.uv / 0.55);
    float middle = valueNoise(spot.uv / 3.9 + 31.0);
    float broad  = valueNoise(spot.uv / 19.0 + 7.0);
    float woods  = smoothstep(0.35, 0.7, spot.cover.r);
    float lush   = 1.0 - smoothstep(3.0, 17.0, spot.shore);
    float height = mix(0.13, 0.40, 0.55 * clump + 0.45 * middle) * mix(0.85, 1.2, broad) *
                   mix(1.0, 1.35, lush);
    float turf   = smoothstep(0.03, 0.16, -spot.depth);
    float trod   = 0.0;  // by the feet that keep to the path's edge, more or less
    if (spot.shore < 12.0)
    {
        float beach = beachEdge(spot.uv, spot.shore);
        turf *= 1.0 - smoothstep(-0.75, 0.55, beach);
    }
    if (coverDraw.extra.y > 0.5 && spot.shore < SHORE_PATH + 4.0)
    {
        float outside = pathEdge(spot.uv, spot.shore);
        turf *= smoothstep(-0.12, 0.06, outside);
        trod = 1.0 - smoothstep(0.0, 1.5, outside + 1.1 * (middle - 0.5));
        height *= mix(1.0, 0.24, trod);
    }
    float paving = town.x;
    turf *= smoothstep(0.0, 0.25, paving);
    float mown = smoothstep(0.2, 0.6, town.z);
    height     = mix(height, 0.055, mown);
    turf *= 1.0 - 0.72 * woods;
    if (pick.x >= turf)
    {
        return;
    }

    // What the tuft is made of: fine grass, broad lush blades, or dry stalks left from last year.
    vec3  ground = coverGroundColor(spot, town);
    float bare   = smoothstep(0.92, 1.25, ground.r / max(ground.g, 1e-3));  // ploughed, or ripe
    float grain  = 1.0 - bare * smoothstep(0.16, 0.10, ground.g);
    height *= grain;
    if (height < 0.02)
    {
        return;
    }
    float dryness  = 0.10 + 0.55 * smoothstep(0.50, 0.9, valueNoise(spot.uv / 7.3 + 19.0));
    bool  stalk    = blade == 0 && pick.y < dryness && mown < 0.5 && height > 0.12;
    bool  wide     = !stalk && fract(pick.z * 7.0 + float(blade) * 0.13) < mix(0.30, 0.65, max(lush, trod));
    vec3  tuftTint = wide ? vec3(0.84, 1.0, 0.82) * 0.94 : vec3(1.06, 1.02, 0.86);
    tuftTint *= mix(vec3(0.88, 0.94, 1.04), vec3(1.14, 1.05, 0.84), middle);

    // The blade.
    uvec3 key   = seed.key + uvec3(uint(blade) * 131u + 17u, 0u, 3u);
    vec3  a     = coverRandom(key);
    vec3  b     = coverRandom(key + uvec3(0u, 0u, 1u));
    float angle = a.x * 2.0 * PI;
    float reach = sqrt(a.y) * mix(0.080, 0.125, pick.z);
    vec2  foot  = vec2(cos(angle), sin(angle)) * reach;
    float tall  = height * mix(0.5, 1.1, b.x) * (stalk ? mix(1.35, 1.9, b.z) : 1.0) * (wide ? 0.95 : 1.0);
    tall *= mix(0.45, 1.0, presence);

    // Its own lean (outward from the tuft's middle), and the wind's.
    float facing  = angle + (b.y - 0.5) * 2.2;
    vec2  lean    = vec2(cos(facing), sin(facing)) * mix(0.25, 1.15, a.z * a.z + 0.25 * b.z) *
                 mix(1.0, 1.5, trod) *
                 (stalk ? 0.25 : 1.0);
    vec2  push    = coverDraw.wind.xy * gust(spot.uv + foot, pick.x + 0.21 * a.z) * 0.62 *
                 smoothstep(0.03, 0.30, tall);
    lean += push;
    float bend    = min(length(lean), 1.9);
    vec2  way     = lean / max(bend, 1e-3);
    vec3  wayward = spot.round * way.x + spot.along * way.y;
    // A blade is an arc of even curvature: it keeps its length however far it bends.
    float start = 0.22 * bend;
    float curve = max(1.05 * bend, 0.02);
    float now   = start + curve * t;
    float out_  = tall * (cos(start) - cos(now)) / curve;
    float high  = tall * (sin(now) - sin(start)) / curve;
    vec3  tangent = wayward * sin(now) + spot.up * cos(now);
    float twist   = (b.z - 0.5) * 1.8;
    vec3  across  = cross(spot.up, wayward);
    across        = normalize(across * cos(twist) + wayward * sin(twist));

    // Never thinner than a good part of a pixel, or it would crawl; there are fewer of them there.
    // A stalk ends in its seeds.
    float width = (stalk ? (t > 0.7 ? 0.0026 : 0.0009) : (wide ? mix(0.0040, 0.0052, trod) : 0.0025)) *
                  mix(0.75, 1.3, a.y);
    width       = notTooThin(width, spot.distance, 0.5) * presence;
    width *= stalk ? 1.0 : (1.0 - pow(t, 2.4)) * (0.72 + 0.28 * smoothstep(0.0, 0.25, t));

    vec3 onSlope = spot.round * foot.x + spot.along * foot.y;
    onSlope -= spot.up * (dot(onSlope, spot.normal) / max(dot(spot.up, spot.normal), 0.2) + 0.006);
    vec3 relative = spot.relative + onSlope + wayward * out_ + spot.up * high + across * (side * width);

    // Near, a blade has its own colour and shape; far off it is one of the strokes that the meadow
    // is painted with, and it goes over into that before it goes.
    float far    = smoothstep(14.0, 0.74 * coverDraw.thin.w, spot.distance);
    vec3  albedo = ground * tuftTint * mix(0.78, 1.26, b.y);
    float dry    = stalk ? 0.70 : 0.70 * step(0.86, b.x) * smoothstep(0.35, 0.9, t);
    albedo       = mix(albedo, STRAW * (1.0 - 0.3 * habitat.weather.z) * mix(0.8, 1.15, a.z), dry);
    if (stalk)
    {
        albedo = mix(albedo, vec3(0.150, 0.092, 0.074), 0.55 * step(0.5, pick.z) * smoothstep(0.7, 0.8, t));
    }
    albedo *= mix(0.80, 1.16, t);
    albedo = mix(albedo, ground, far * 0.92);

    float above = high / max(height, 0.05);
    float open  = mix(0.33, 1.0, smoothstep(0.0, 0.80, above));

    CoverLight light  = coverLight(spot);
    // The meadow far off has a sheen on it, seen aslant after the rain (wetGround in land.glsl).
    float aslant = 1.0 - clamp(dot(-spot.relative / spot.distance, spot.normal), 0.0, 1.0);
    light.inscatter += light.transmittance * habitat.ambientUp.rgb *
                       (0.75 * (0.022 + 0.293 * pow(aslant, 5.0)) * 0.14 * habitat.weather.z * far * (1.0 - woods));
    outNormal         = normalize(cross(across, tangent) + across * side * 0.55);
    outCameraRelative = relative;
    outAlbedo         = albedo;
    outLeaf           = vec4(mix(open, 1.0, far), stalk ? 0.25 : 1.0, habitat.weather.z * (1.0 - far),
                             mix(0.42, 1.0, far));
    outSun            = light.sun;
    outTowardSun      = light.towardSun;
    outFill           = light.fill;
    outTransmittance  = light.transmittance;
    outInscatter      = light.inscatter;
    outGround         = spot.normal;
    gl_Position       = frame.viewProjection * vec4(relative, 1.0);
}
