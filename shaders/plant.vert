#version 450

// What grows near by and is not plain grass: reeds and bulrushes in the shallows, sedges at the
// water's edge, meadow flowers, ferns and leaves in the shade of the woods. One small mesh per
// plant (cover_meshes.cpp); where each stands follows from the ground alone (cover.glsl).
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "no_pixels.glsl"
#include "noise.glsl"
#include "clouds.glsl"
#include "cover.glsl"
#include "cover_ground.glsl"

// Must match StarshipSimulator::PlantVertex.
layout(location = 0) in vec3 inCentre;  // on the middle line of a stem or leaf
layout(location = 1) in vec3 inOffset;  // out from there to its edge
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec2 inUv;  // x: how far out from the stem, y: how far up
layout(location = 4) in uint inMaterial;

layout(location = 0) out vec3 outNormal;
layout(location = 1) out vec3 outCameraRelative;
layout(location = 2) out vec3 outAlbedo;
layout(location = 3) out vec4 outLeaf;  // as grass.vert
layout(location = 4) flat out vec3 outSun;
layout(location = 5) flat out vec4 outTowardSun;
layout(location = 6) flat out vec3 outFill;
layout(location = 7) flat out vec3 outTransmittance;
layout(location = 8) flat out vec3 outInscatter;
layout(location = 9) flat out vec3 outGround;

// Must match StarshipSimulator::cover_material.
const uint STEM      = 0u;
const uint LEAF      = 1u;
const uint PLUME     = 2u;
const uint COB       = 3u;
const uint PETAL     = 4u;
const uint HEART     = 5u;
const uint SEED      = 6u;
const uint FROND     = 7u;
const uint BROAD     = 8u;
const uint DEAD_LEAF = 9u;

const vec3 STRAW = vec3(0.245, 0.205, 0.130);

// What a kind of plant asks of its place.
struct Growth
{
    float chance;  // that one stands here, 0 .. 1
    float height;  // m
    float dead;    // how much of it is last year's
    float supple;  // how easily the wind bends it
};

// Reed beds: patches along the shore, twenty or thirty paces long, with open water between.
float reedBed(vec2 uv)
{
    float broad = valueNoise(uv / 26.0 + 3.7);
    float fine  = valueNoise(uv / 5.3 + 13.1);
    float lead  = smoothstep(0.24, 0.40, valueNoise(uv / vec2(4.6, 7.1) + 57.0));  // ways in through it
    return smoothstep(0.50, 0.63, broad + 0.20 * (fine - 0.5)) * lead;
}

Growth growthAt(int kind, int variant, CoverSpot spot, vec3 pick, float rank)
{
    Growth g    = Growth(0.0, 0.0, 0.0, 1.0);
    float beach = beachEdge(spot.uv, spot.shore);
    float woods = smoothstep(0.35, 0.7, spot.cover.r);
    float path  = coverDraw.extra.y > 0.5 ? pathEdge(spot.uv, spot.shore) : 10.0;
    if (kind == KIND_REEDS)
    {
        // From just above the waterline to waist depth, thickest in the shallows.
        float wading = smoothstep(-0.10, 0.02, spot.depth) * (1.0 - smoothstep(0.42, 0.95, spot.depth));
        bool  rushes = valueNoise(spot.uv / 9.5 + 47.0) > 0.60;  // bulrushes keep to themselves
        g.chance     = reedBed(spot.uv) * wading * ((variant == 3) == rushes ? 1.0 : 0.0);
        g.chance *= 0.45 + 0.55 * valueNoise(spot.uv / 1.3 + 5.0);
        g.chance *= variant == 2 ? 0.45 : 1.0;
        float stature = 0.50 + 0.80 * valueNoise(spot.uv / 5.0 + 61.0);
        g.height = (variant == 3 ? 1.75 : 2.15) * stature * mix(0.72, 1.12, pick.y) + max(spot.depth, 0.0) * 0.6;
        g.dead   = variant == 2 ? 1.0 : (variant == 1 ? 0.75 * step(0.8, pick.z) : 0.08);
        g.height *= variant == 2 ? 0.92 : 1.0;
        g.supple = 0.34;
    }
    else if (kind == KIND_SEDGE)
    {
        float edge = smoothstep(-0.55, 0.0, spot.shore) * (1.0 - smoothstep(2.0, 6.5, spot.shore));
        float bed  = smoothstep(0.42, 0.62, valueNoise(spot.uv / 11.0 + 83.0) + 0.22 * (valueNoise(spot.uv / 2.1) - 0.5));
        g.chance   = edge * bed * (1.0 - smoothstep(0.10, 0.25, spot.depth)) * smoothstep(0.1, 0.5, path);
        bool rushy = valueNoise(spot.uv / 6.0 + 23.0) > 0.55;
        g.chance *= (variant == 1) == rushy ? 1.0 : 0.12;
        g.height = mix(0.34, 0.72, pick.y) * (variant == 1 ? 1.05 : 1.0);
        g.dead   = 0.25;
        g.supple = 0.55;
    }
    else if (kind == KIND_FLOWERS)
    {
        // Each kind has its own patches; feet and shade keep them away.
        float here = valueNoise(spot.uv / 5.5 + float(variant) * 17.3) + 0.35 * (valueNoise(spot.uv / 1.4 + float(variant) * 5.1) - 0.5);
        float rare = variant == 4 ? 0.36 : (variant == 1 ? 0.52 : (variant == 5 ? 0.70 : 0.60));
        g.chance   = smoothstep(rare, rare + 0.22, here) * (variant == 4 ? 0.9 : (variant == 5 ? 0.3 : 0.55));
        g.chance *= smoothstep(-0.2, 1.0, -beach) * smoothstep(0.35, 1.6, path) * (1.0 - 0.9 * woods);
        const float TALL[6] = float[](0.46, 0.38, 0.48, 0.30, 0.62, 0.86);
        g.height = TALL[variant] * mix(0.75, 1.15, pick.y);
        g.dead   = variant == 4 ? 0.75 * step(0.35, pick.z) : 0.0;
        g.supple = variant == 5 ? 0.45 : 0.85;
    }
    else if (kind == KIND_FERNS)
    {
        float patches = smoothstep(0.45, 0.68, valueNoise(spot.uv / 6.0 + float(variant) * 29.0) + 0.2 * (pick.x - 0.5));
        g.chance = woods * patches * (variant == 0 ? 1.0 : 0.6);
        g.height = (variant == 0 ? 0.62 : (variant == 1 ? 0.42 : 0.26)) * mix(0.65, 1.2, pick.y);
        g.supple = 0.4;
    }
    else if (kind == KIND_LITTER)
    {
        g.chance = smoothstep(0.30, 0.6, spot.cover.r);
        g.height = mix(0.035, 0.075, pick.y);
        g.supple = 0.0;
    }
    return g;
}

vec3 petalColor(int variant)
{
    return variant == 0   ? vec3(0.560, 0.550, 0.500)   // daisy
           : variant == 1 ? vec3(0.560, 0.400, 0.016)   // buttercup
           : variant == 2 ? vec3(0.170, 0.130, 0.360)   // scabious
           : variant == 3 ? vec3(0.300, 0.085, 0.165)   // clover
                          : vec3(0.400, 0.410, 0.330);  // cow parsley
}

void main()
{
    gl_Position = NOWHERE;

    int       kind    = int(coverDraw.variant.z + 0.5);
    int       variant = int(coverDraw.variant.x + 0.5);
    CoverSeed seed    = coverSeed(gl_InstanceIndex);
    CoverSpot spot    = coverSpot(seed.tile, seed.at, vec2(0.0));
    float presence    = coverPresence(seed.rank, spot.distance);
    if (presence <= 0.0 || spot.barred || distanceToWindow(spot.p) < 34.0)
    {
        return;
    }
    bool wet = kind == KIND_REEDS || kind == KIND_SEDGE;
    if (!wet && spot.depth > -0.05)
    {
        return;
    }
    vec3   pick   = coverRandom(seed.key);
    vec3   more   = coverRandom(seed.key + uvec3(0u, 0u, 1u));
    Growth growth = growthAt(kind, variant, spot, pick, seed.rank);
    vec4   town   = coverTown(spot);
    growth.chance *= smoothstep(0.1, 0.6, town.x) * (1.0 - smoothstep(0.1, 0.4, town.z));
    if (pick.x >= growth.chance)
    {
        return;
    }

    // Stand it up, turned its own way, and let the wind lean it: every part goes over by the
    // square of how high it is, and drops a little for it.
    float turn  = more.x * 2.0 * PI;
    vec3  east  = spot.round * cos(turn) + spot.along * sin(turn);
    vec3  north = cross(east, spot.up);
    float tall  = growth.height * mix(0.5, 1.0, presence);
    vec3  up    = kind == KIND_LITTER ? normalize(spot.normal + 0.25 * (more - 0.5)) : spot.up;
    float wide  = length(inOffset) * tall;
    float drawn = notTooThin(wide, spot.distance, 0.62);
    vec3  local = inCentre * tall + inOffset * (tall * drawn / max(wide, 1e-6));
    // What is thinner than a pixel has no lit side and dark side to tell apart: told apart anyway,
    // a slanting stem turns into a string of beads.
    float merged = drawn > 0.0 ? 1.0 - wide / drawn : 0.0;
    float over  = gust(spot.uv, pick.x + pick.y) * growth.supple;
    float t     = max(inUv.y, 0.0);
    vec3  lean  = windDirection(spot) * (over * t * t * tall) + east * (0.10 * (more.y - 0.5) * t * local.y);
    // Leaves shiver on their own.
    float shiver = sin(frame.time.x * (3.7 + 2.0 * more.z) + inUv.x * 23.0 + more.y * 6.2832);
    lean += spot.up * (shiver * 0.035 * inUv.x * tall * growth.supple * (0.4 + over));
    lean -= spot.up * (0.45 * over * over * t * t * t * tall);
    vec3 relative = spot.relative + east * local.x + north * local.z + up * local.y + lean;
    if (kind != KIND_LITTER)
    {
        relative -= spot.up * 0.01;
    }
    vec3 normal = inNormal.x * east + inNormal.y * up + inNormal.z * north;

    vec3  ground = coverGroundColor(spot, town);
    vec3  green  = ground * mix(vec3(0.80, 0.94, 0.95), vec3(1.10, 1.04, 0.85), more.y);
    float damp   = 1.0 - 0.30 * habitat.weather.z;
    float shut   = 1.0;   // light kept out by what stands round it
    vec3  albedo = green;
    float thin   = 1.0;
    if (kind == KIND_REEDS)
    {
        green  = mix(vec3(0.052, 0.082, 0.026), vec3(0.082, 0.108, 0.036), more.y);
        albedo = mix(green, STRAW * damp * mix(0.75, 1.15, more.z), growth.dead);
        albedo = inMaterial == STEM ? mix(albedo, STRAW * 0.62, 0.40) : albedo;
        albedo = inMaterial == PLUME ? mix(vec3(0.105, 0.074, 0.060), vec3(0.215, 0.178, 0.132), growth.dead) * damp : albedo;
        albedo = inMaterial == COB ? vec3(0.062, 0.034, 0.020) : albedo;
        albedo *= mix(0.62, 1.12, smoothstep(0.0, 0.8, t));
        shut   = mix(0.30, 1.0, smoothstep(0.05, 0.75, t));
        thin   = inMaterial == LEAF ? 1.0 : (inMaterial == PLUME ? 0.7 : 0.0);
    }
    else if (kind == KIND_SEDGE)
    {
        green       = variant == 1 ? vec3(0.036, 0.066, 0.026) : vec3(0.060, 0.090, 0.028);
        green *= mix(0.8, 1.25, more.y);
        float brown = step(1.0 - growth.dead, fract(inUv.x * 57.0 + more.z));
        albedo      = mix(green, STRAW * damp, brown * 0.8 + (1.0 - brown) * 0.35 * smoothstep(0.75, 1.0, t));
        albedo      = inMaterial == SEED ? vec3(0.085, 0.050, 0.028) : albedo;
        shut        = mix(0.22, 1.0, smoothstep(0.0, 0.6, t));
    }
    else if (kind == KIND_FLOWERS)
    {
        albedo = mix(green, STRAW * damp, growth.dead * (inMaterial == SEED ? 1.0 : 0.7));
        albedo = inMaterial == SEED && growth.dead < 0.5 ? mix(green, vec3(0.135, 0.090, 0.078), 0.7) : albedo;
        albedo = inMaterial == PETAL ? petalColor(variant) * mix(0.8, 1.05, more.z) : albedo;
        albedo = inMaterial == HEART ? vec3(0.480, 0.300, 0.018) : albedo;
        shut   = mix(0.35, 1.0, smoothstep(0.1, 0.7, t));
        thin   = inMaterial == HEART || inMaterial == STEM ? 0.0 : 0.8;
    }
    else if (kind == KIND_FERNS)
    {
        albedo = mix(vec3(0.036, 0.070, 0.020), vec3(0.066, 0.104, 0.028), more.y);
        shut   = mix(0.35, 1.0, smoothstep(0.0, 0.5, t));
    }
    else
    {
        albedo = mix(vec3(0.100, 0.054, 0.024), vec3(0.190, 0.120, 0.050), more.y) * damp;
        thin   = 0.4;
    }

    // Stems seen from so far that they are drawn wider than they are stand for the grass and the
    // air about them too.
    float blurred = merged * (kind == KIND_REEDS ? 0.35 : 0.75);
    shut          = mix(shut, 0.9, blurred);
    if (kind != KIND_REEDS && inMaterial != PETAL && inMaterial != HEART)
    {
        albedo = mix(albedo, ground, blurred);
    }
    float far         = smoothstep(0.35 * coverDraw.thin.w, coverDraw.thin.w, spot.distance);
    CoverLight light  = coverLight(spot);
    outNormal         = normal;
    outCameraRelative = relative;
    outAlbedo         = albedo;
    outLeaf           = vec4(mix(shut, 0.9, 0.6 * far), thin, habitat.weather.z * (1.0 - far),
                             kind == KIND_LITTER ? 0.8 : mix(0.22, 0.85, merged));
    outSun            = light.sun;
    outTowardSun      = light.towardSun;
    outFill           = light.fill;
    outTransmittance  = light.transmittance;
    outInscatter      = light.inscatter;
    outGround         = spot.normal;
    gl_Position       = frame.viewProjection * vec4(relative, 1.0);
}
