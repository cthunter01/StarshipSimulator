#version 450

// What grows near by and is not plain grass: reeds and bulrushes in the shallows, sedges at the
// water's edge, meadow flowers, ferns and leaves in the shade of the woods. One small mesh per
// plant (cover_meshes.cpp); where each stands follows from the ground alone (cover.glsl).
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "cover_instance.glsl"
#include "cover_draw.glsl"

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

// How easily the wind bends it.
float suppleness(int kind, int variant)
{
    return kind == KIND_REEDS                         ? 0.34
           : kind == KIND_SEDGE                       ? 0.55
           : kind == KIND_FLOWERS                     ? (variant == 5 ? 0.45 : 0.85)
           : kind == KIND_FERNS                       ? 0.4
                                                      : 0.0;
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
    int       kind    = int(coverDraw.what.x + 0.5);
    int       variant = int(coverDraw.what.y + 0.5);
    CoverFoot plant   = coverFoot(gl_InstanceIndex);
    vec3      pick    = coverRandomOf(plant.who, 0u);
    vec3      more    = coverRandomOf(plant.who, 1u);
    float     dead    = plant.own.x;
    float     supple  = suppleness(kind, variant);

    // Stand it up, turned its own way, and let the wind lean it: every part goes over by the
    // square of how high it is, and drops a little for it.
    float turn  = more.x * 2.0 * PI;
    vec3  east  = plant.round * cos(turn) + plant.along * sin(turn);
    vec3  north = cross(east, plant.up);
    float tall  = plant.size;
    vec3  up    = kind == KIND_LITTER ? normalize(plant.normal + 0.25 * (more - 0.5)) : plant.up;
    float wide  = length(inOffset) * tall;
    float drawn = notTooThin(wide, plant.distance, 0.62);
    vec3  local = inCentre * tall + inOffset * (tall * drawn / max(wide, 1e-6));
    // What is thinner than a pixel has no lit side and dark side to tell apart: told apart anyway,
    // a slanting stem turns into a string of beads.
    float merged = wide > 0.0 ? 1.0 - clamp(wide / (2.2 * pixelSize(plant.distance)), 0.0, 1.0) : 0.0;
    float over  = swayed(plant.push, pick.x + pick.y) * supple;
    float t     = max(inUv.y, 0.0);
    vec3  lean  = (plant.round * WIND_WAY.x + plant.along * WIND_WAY.y) * (over * t * t * tall) + east * (0.10 * (more.y - 0.5) * t * local.y);
    // Leaves shiver on their own.
    float shiver = sin(frame.time.x * (3.7 + 2.0 * more.z) + inUv.x * 23.0 + more.y * 6.2832);
    lean += plant.up * (shiver * 0.035 * inUv.x * tall * supple * (0.4 + over));
    lean -= plant.up * (0.45 * over * over * t * t * t * tall);
    vec3 relative = plant.relative + east * local.x + north * local.z + up * local.y + lean;
    if (kind != KIND_LITTER)
    {
        relative -= plant.up * 0.01;
    }
    vec3 normal = inNormal.x * east + inNormal.y * up + inNormal.z * north;

    vec3  ground = plant.ground;
    vec3  green  = ground * mix(vec3(0.80, 0.94, 0.95), vec3(1.10, 1.04, 0.85), more.y);
    float damp   = 1.0 - 0.30 * habitat.weather.z;
    float shut   = 1.0;   // light kept out by what stands round it
    vec3  albedo = green;
    float thin   = 1.0;
    if (kind == KIND_REEDS)
    {
        green  = mix(vec3(0.052, 0.082, 0.026), vec3(0.082, 0.108, 0.036), more.y);
        albedo = mix(green, STRAW * damp * mix(0.75, 1.15, more.z), dead);
        albedo = inMaterial == STEM ? mix(albedo, STRAW * 0.62, 0.40) : albedo;
        albedo = inMaterial == PLUME ? mix(vec3(0.105, 0.074, 0.060), vec3(0.215, 0.178, 0.132), dead) * damp : albedo;
        albedo = inMaterial == COB ? mix(vec3(0.052, 0.028, 0.016), vec3(0.090, 0.050, 0.026), more.z) : albedo;
        albedo *= mix(0.62, 1.12, smoothstep(0.0, 0.8, t));
        shut   = mix(0.30, 1.0, smoothstep(0.05, 0.75, t));
        // A bulrush's spike is straw, and its cob is felt (leaf.frag knows it by this number).
        albedo = inMaterial == PLUME && variant == 3 ? STRAW * mix(0.62, 0.95, more.z) : albedo;
        thin   = inMaterial == LEAF ? 1.0 : (inMaterial == PLUME ? 0.7 : (inMaterial == COB ? -1.0 : 0.0));
    }
    else if (kind == KIND_SEDGE)
    {
        green       = variant == 1 ? vec3(0.036, 0.066, 0.026) : vec3(0.060, 0.090, 0.028);
        green *= mix(0.8, 1.25, more.y);
        float brown = step(1.0 - dead, fract(inUv.x * 57.0 + more.z));
        albedo      = mix(green, STRAW * damp, brown * 0.8 + (1.0 - brown) * 0.35 * smoothstep(0.75, 1.0, t));
        albedo      = inMaterial == SEED ? vec3(0.085, 0.050, 0.028) : albedo;
        shut        = mix(0.22, 1.0, smoothstep(0.0, 0.6, t));
    }
    else if (kind == KIND_FLOWERS)
    {
        albedo = mix(green, STRAW * damp, dead * (inMaterial == SEED ? 1.0 : 0.7));
        albedo = inMaterial == SEED && dead < 0.5 ? mix(green, vec3(0.135, 0.090, 0.078), 0.7) : albedo;
        albedo = inMaterial == PETAL ? petalColor(variant) * mix(0.8, 1.05, more.z) : albedo;
        albedo = inMaterial == HEART ? vec3(0.480, 0.300, 0.018) : albedo;
        shut   = mix(0.35, 1.0, smoothstep(0.1, 0.7, t));
        thin   = inMaterial == HEART || inMaterial == STEM ? 0.0 : 0.8;
    }
    else if (kind == KIND_FERNS)
    {
        albedo = mix(vec3(0.036, 0.070, 0.020), vec3(0.066, 0.104, 0.028), more.y);
        if (variant >= 3)
        {
            // Young leaves are pale, the bramble's dark.
            albedo = variant == 3 ? mix(vec3(0.062, 0.094, 0.030), vec3(0.098, 0.124, 0.040), more.y)
                                  : mix(vec3(0.040, 0.066, 0.026), vec3(0.062, 0.084, 0.032), more.y);
            albedo *= mix(vec3(0.80, 0.86, 0.95), vec3(1.18, 1.10, 0.90), fract(inUv.x * 31.0 + inUv.y * 17.0));
            albedo = inMaterial == STEM ? vec3(0.088, 0.064, 0.044) : albedo;
            thin   = inMaterial == STEM ? 0.0 : 1.0;
        }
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
    float far         = plant.far;
    outNormal         = normal;
    outCameraRelative = relative;
    outAlbedo         = albedo;
    outLeaf           = vec4(mix(shut, 0.9, 0.6 * far), thin, habitat.weather.z * (1.0 - far),
                             kind == KIND_LITTER ? 0.8 : mix(inMaterial == STEM ? 0.45 : 0.22, 0.88, merged));
    outSun            = plant.sun;
    outTowardSun      = plant.towardSun;
    outFill           = plant.fill;
    outTransmittance  = plant.transmittance;
    outInscatter      = plant.inscatter;
    outGround         = plant.normal;
    gl_Position       = frame.viewProjection * vec4(relative, 1.0);
}
