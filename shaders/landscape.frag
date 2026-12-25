#version 450

// The habitat's land: valley farmland, meadows, woods, river banks and endcap slopes. Lit by the
// sun beams from the mirrors and by the glow of the far side overhead, seen through the habitat's
// own air. Normals come from the height map per pixel, filtered with distance.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "noise.glsl"
#include "terrain_colors.glsl"
#include "paving.glsl"
#define SHADOW_UNIFORM 3
#define SHADOW_SAMPLER 4
#include "shadow.glsl"
#include "clouds.glsl"
#include "lit.glsl"
#define TOWN_ATLAS_BINDING 5
#define TOWN_RECORDS_BINDING 8
#include "town_ground.glsl"
#include "rock.glsl"
#include "land.glsl"
#include "rock_surface.glsl"
#include "ripple_light.glsl"
#include "sky_glass.glsl"
#include "surroundings.glsl"

layout(location = 0) in vec2 inCell;
layout(location = 1) in vec3 inCameraRelative;

layout(set = 2, binding = 0) uniform sampler2D heightMap;
layout(set = 2, binding = 1) uniform sampler2D profileMap;  // z, radius, inward normal (z, r)
layout(set = 2, binding = 2) uniform sampler2D coverMap;    // woods, wetness, near a town
layout(set = 2, binding = 3) uniform sampler2D arcMap;      // profile arc length u by z
layout(set = 2, binding = 6) uniform sampler2D cloudMap;   // the cloud deck's cover
layout(set = 2, binding = 7) uniform sampler2D shoreMap;   // distance to the nearest shore

// How far out blades of grass are drawn (m; coverRecipe in core/procgen/ground_cover.cpp).
float coverGrassM() { return lighterDetail() ? 75.0 : (highDetail() ? 180.0 : 130.0); }
// Bare rock is drawn ledge by ledge until a pixel covers this much of it (m).
const float ROCK_LOST_M = 0.75;

layout(location = 0) out vec4 outColor;

float heightAt(vec2 cell, float lod) { return decodeHeight(textureLod(heightMap, heightUv(cell), lod).r); }

void main()
{
    vec4  profile = textureLod(profileMap, profileUv(inCell.y), 0.0);
    float theta   = inCell.x * landscape.grid.w;
    bool  onFloor = profile.x >= habitat.shape.y && profile.x <= habitat.shape.z;
    vec3  p       = inCameraRelative + frame.cameraPosition.xyz;
#ifdef WINDOWS_IN_FLOOR
    if (onFloor && distanceToWindow(p) <= 0.0)
    {
        discard;  // window glass: the glass pass draws it
    }
#endif

    // The surface S(column, row) = (r(u) - h) * radial + z(u) * axis, differentiated per cell.
    float footprint = max(length(dFdx(inCell)), length(dFdy(inCell)));
    float lod       = max(log2(footprint), 0.0);
    float step      = exp2(lod);  // continuous, so the filtering has no visible bands
    float h         = heightAt(inCell, 0.0);
    float dhdc = (heightAt(inCell + vec2(step, 0.0), lod) - heightAt(inCell - vec2(step, 0.0), lod)) /
                 (2.0 * step);
    float dhdr = (heightAt(inCell + vec2(0.0, step), lod) - heightAt(inCell - vec2(0.0, step), lod)) /
                 (2.0 * step);
    vec3  radial   = vec3(cos(theta), sin(theta), 0.0);
    vec3  around   = vec3(-sin(theta), cos(theta), 0.0);
    vec2  tangent  = vec2(-profile.w, profile.z);  // (dz/du, dr/du)
    float cellU    = landscape.grid.z;
    vec3  alongRow = radial * (tangent.y * cellU - dhdr) + vec3(0.0, 0.0, tangent.x * cellU);
    vec3  alongCol = around * ((profile.y - h) * landscape.grid.w) - radial * dhdc;
    vec3  n        = normalize(cross(alongRow, alongCol));

    vec3  at    = vec3(radial.xy * (profile.y - h), profile.x);  // on the height field itself
    vec4  cover = texture(coverMap, heightUv(inCell));
    vec2  uv    = vec2(theta * landscape.heights.w, inCell.y * cellU);  // metres: around, along
    float shore = texture(shoreMap, heightUv(inCell)).r * SHORE_REACH;  // metres, < 0 in the water
    float depth = waterLevel(profile) - h;                               // below the water, < 0 above
    float seen  = max(length(fwidth(at)), 1e-4);                         // how much a pixel covers (m)
    measureGround(uv, p, shore);
    Ground ground;
    if (onFloor)
    {
        // The beach and the bed hide the turf altogether: no need to work it out under them.
        bool covered = shore < 6.0 && insideBeach(uv, shore, depth) > BEACH_SURE;
        ground       = covered ? Ground(vec3(0.12), vec2(0.0), 0.0, 0.0, 1.0)
                               : landGround(uv, p, n, h, cover.r, cover.g, shore, depth);
        // (Nobody laid the path up a bank or along the top of one.)
        float steep = length(vec2(dhdc / (landscape.grid.w * landscape.heights.w), dhdr / cellU));
        float path  = habitat.air.z * (1.0 - smoothstep(0.40, 0.55, steep)) * (1.0 - smoothstep(3.0, 3.6, -depth));
        shoreGround(uv, p, shore, depth, path, ground);
        wetGround(smoothstep(0.3, 0.7, cover.r), ground);
    }
    else
    {
        ground = Ground(torusTube() ? tubeWallAlbedo(p, n, cover.r) : endcapAlbedo(p, n, cover.r),
                        vec2(0.0), 0.0, 0.0, 1.0);
        ground.albedo = shoreAlbedo(ground.albedo, uv, depth);
    }
    // Towns: streets, squares and gardens (only looked up where the cover map marks a town).
    vec3 plan      = vec3(theta * landscape.heights.w, profile.x, uv.y);  // around, z, arc
    vec3 planDx    = dFdx(plan);
    vec3 planDy    = dFdy(plan);
    float metres   = groundStep.footprint;
    vec4 town      = vec4(4.0, 0.0, 0.0, 0.0);
    if (onFloor && cover.b > 0.0)
    {
        town   = townGround(profile.x, theta, uv.y, planDx, planDy);
        town.z *= gardenEnd(shore);
        if (shore > 0.5)
        {
            vec2 lean;
            ground.albedo = townAlbedo(ground.albedo, uv, town, metres, lean);
            float paved   = 1.0 - smoothstep(-0.05, 0.05, town.x);
            ground.slope  = mix(ground.slope, lean, paved);
            ground.shade  = mix(ground.shade, 1.0, paved);
            ground.puddle *= 1.0 - paved;
            ground.gloss  = mix(ground.gloss, 0.75 * habitat.weather.z, paved);
        }
    }
    // As far out as blades stand on it, what shows between them is old thatch in their shade. (Right
    // underfoot landGround and townAlbedo draw it.)
    float away = length(inCameraRelative);
    float grassM = coverGrassM();
    if (onFloor && away < grassM)
    {
        float green  = smoothstep(1.06, 1.24, ground.albedo.g / max(ground.albedo.r, 1e-3)) *
                      smoothstep(1.3, 1.7, ground.albedo.g / max(ground.albedo.b, 1e-3));
        // (From above one sees between blades much farther out than they stand: no shade there.)
        float down   = abs(dot(inCameraRelative, localUp(p))) / max(away, 1e-3);
        float stands = green * (1.0 - detail(metres, 0.055)) * (1.0 - smoothstep(0.5 * grassM, 0.95 * grassM, away)) *
                       (1.0 - smoothstep(0.15, 0.40, down));
        ground.albedo *= mix(vec3(1.0), vec3(0.95, 0.80, 0.76), stands);
        ground.shade *= 1.0 - 0.34 * stands;
    }
    // About the foot of a tree: worn and brown, and shaded by the trunk itself.
    float foot = smoothstep(0.0, 0.9, 1.0 - cover.a);
    ground.albedo *= mix(vec3(1.0), UNDER_TREE, foot);
    ground.shade *= 1.0 - 0.35 * foot;
    // The small-scale relief leans the normal. Along the profile: the way uv.y grows.
    vec3 alongUp = radial * tangent.y + vec3(0.0, 0.0, tangent.x);
    vec3 fine    = normalize(n - ground.slope.x * around - ground.slope.y * alongUp);
    vec2  rockSlope = vec2(0.0);
    float rocky     = 0.0;
    float stands    = 0.0;
    if (onFloor)
    {
        vec2  slope = vec2(dhdc / (landscape.grid.w * landscape.heights.w), dhdr / cellU);
        // Lawns are laid on what a mower can climb; a town's crags stay crags. (The vertices and the
        // grass know nothing of lawns: where they make a ledge there has to be rock to see.)
        float fall  = length(slope);
        float lawn  = smoothstep(0.15, 0.6, town.z) * (1.0 - smoothstep(0.55, 0.64, fall));
        // (From where its ledges are lost in a pixel, the rock landGround has painted is as good.)
        float bare  = seen < ROCK_LOST_M ? rockBare(fall, at) * (1.0 - lawn) * smoothstep(-0.02, 0.05, town.x) *
                                              (1.0 - smoothstep(0.55 * ROCK_LOST_M, ROCK_LOST_M, seen))
                                         : 0.0;
        if (bare > 0.0)
        {
            // Turf ends in tufts and tongues, not in a haze.
            float ragged = 0.62 * (valueNoise3(at / 0.42) - 0.5) + 0.38 * (valueNoise3(at / 0.13) - 0.5);
            bare         = mix(bare, smoothstep(0.40, 0.60, bare + ragged * detail(seen, 0.5)), detail(seen, 0.8));
            vec3 lean = rockGround(vec3(uv, h), at, slope, bare, -depth, seen, ground, stands);
            fine      = normalize(mix(fine, normalize(lean.x * around + lean.y * alongUp - lean.z * radial), bare));
            rockSlope = slope;
            rocky     = bare * rockShaped(length(inCameraRelative));
        }
    }

    // Sunlight, shadowed by hills and mountains. The march starts from the height field's own
    // surface (the patch mesh can differ from it by metres far away).
    vec3 view   = normalize(inCameraRelative);
    vec3 shine  = vec3(0.0);
    vec3 direct = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3 beam = beamLight(p, fine, i);
        if (max(beam.r, max(beam.g, beam.b)) > 0.0)
        {
            vec3 towardSun = beamDirection(at, i);
            beam *= terrainShadow(heightMap, profileMap, arcMap, at, towardSun,
                                  0.5 + 0.004 * length(inCameraRelative), hillReach(at, i)) *
                    treeShadow(inCameraRelative, n, i) *
                    cloudShade(cloudMap, at, towardSun);
            if (rocky > 0.0 && max(beam.r, max(beam.g, beam.b)) > 0.0)
            {
                vec3 light = vec3(dot(towardSun, around), dot(towardSun, alongUp), -dot(towardSun, radial));
                beam *= mix(1.0, rockShadow(vec3(uv, h), rockSlope, light, stands), 0.80 * rocky);
            }
            if (ground.gloss > 0.0)
            {
                // The sun in the film of water on the ground (GGX, Schlick, Smith-ish).
                float rough = mix(0.62, 0.05, max(ground.puddle, 0.55 * ground.gloss * ground.gloss));
                float a2    = rough * rough * rough * rough;
                vec3  h2    = normalize(towardSun - view);
                float nh    = max(dot(fine, h2), 0.0);
                float vh    = max(dot(-view, h2), 0.0);
                float d     = nh * nh * (a2 - 1.0) + 1.0;
                float f     = 0.025 + 0.975 * pow(1.0 - vh, 5.0);
                shine += beam * ground.gloss * f * min(a2 / (d * d) / (4.0 * max(vh, 0.15)), 60.0);
            }
        }
        direct += beam;
    }
    if (depth > 0.02)
    {
        direct *= rippleLight(p, depth, metres);
    }
    if (ground.gloss > 0.0)
    {
        // And everything else in it: the far land and the bright ends in a puddle, a soft sheen
        // elsewhere.
        float facing  = clamp(dot(-view, fine), 0.0, 1.0);
        float fresnel = 0.022 + 0.978 * pow(1.0 - facing, 5.0) * mix(0.30, 1.0, ground.puddle);
        vec3  sheen   = habitat.ambientUp.rgb * 0.75;
        if (ground.puddle > 0.01)
        {
            vec3 mirrored = reflect(view, normalize(mix(fine, n, 0.9)));
            sheen = mix(sheen, surroundings(coverMap, shoreMap, arcMap, cloudMap, p, mirrored, 0.02),
                        ground.puddle);
        }
        shine += sheen * fresnel * ground.gloss;
    }
    // Before a rock face lies more rock and pale gravel, not a meadow.
    vec3 thrown = groundGlow(p, fine) * mix(vec3(1.0), vec3(2.0, 2.05, 2.7), rocky);
    vec3 lamps = LAMPLIGHT * 0.015 * town.w * lightsOn();  // pools of light under street lamps
    vec3 color = ground.albedo * (direct * mix(1.0, ground.shade, 0.6) +
                                  (ambientLight(p, fine) + thrown) * ground.shade + lamps) + shine;
    Haze haze  = aerialPerspective(frame.cameraPosition.xyz, p);
    outColor   = vec4(color * haze.transmittance + haze.inscatter, length(inCameraRelative));
}
