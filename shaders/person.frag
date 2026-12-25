#version 450

// People: skin, hair, and cloth in its folds, lit like everything else in the valley (the hills'
// shadows, the trees' shadow map, the cloud deck, the sunlit ground about them). Everything is
// painted from where on the body it is (inRest, metres in the mesh's frame: x to their left, y up,
// z ahead).
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "noise.glsl"
#define SHADOW_UNIFORM 3
#define SHADOW_SAMPLER 3
#include "shadow.glsl"
#include "clouds.glsl"
#include "lit.glsl"
#include "people.glsl"

layout(location = 0) in vec3 inNormal;
layout(location = 1) flat in uint inPiece;
layout(location = 2) in vec3 inCameraRelative;
layout(location = 3) flat in uvec4 inLook;
layout(location = 4) in vec3 inRest;
layout(location = 5) in float inOpen;

layout(set = 2, binding = 0) uniform sampler2D heightMap;
layout(set = 2, binding = 1) uniform sampler2D profileMap;
layout(set = 2, binding = 2) uniform sampler2D arcMap;
layout(set = 2, binding = 4) uniform sampler2D cloudMap;

layout(location = 0) out vec4 outColor;

// Linear albedos. SKINS must be kPersonSkins long (core/procgen/people.h).
const vec3 SKINS[6] = vec3[](vec3(0.46, 0.29, 0.205), vec3(0.33, 0.195, 0.130), vec3(0.200, 0.112, 0.070),
                             vec3(0.52, 0.355, 0.270), vec3(0.115, 0.064, 0.042), vec3(0.40, 0.245, 0.165));
const vec3 HAIRS[6] = vec3[](vec3(0.018, 0.014, 0.012), vec3(0.060, 0.036, 0.020), vec3(0.120, 0.055, 0.024),
                             vec3(0.215, 0.158, 0.085), vec3(0.200, 0.195, 0.185), vec3(0.330, 0.320, 0.300));

float hill(float x, float width) { return exp(-(x * x) / (width * width)); }

// Noise on axes of its own: value noise shows its grid, and a body stands square to it.
float grain(vec3 p)
{
    const mat3 TURNED = mat3(0.80, 0.36, -0.48, -0.60, 0.48, -0.64, 0.0, 0.80, 0.60);
    return valueNoise3(TURNED * p);
}

// What a surface is, before light falls on it.
struct Surface
{
    vec3  albedo;
    float relief;  // metres: how far it stands out
    float open;    // how much of the light all round gets there
    float gloss;
};

float ownNumber(uint which) { return fract(float(inLook.w >> 24) * 0.61803 + float(which) * 0.3719); }

vec3 bareSkin() { return SKINS[((inLook.y >> 24) & 7u) % 6u]; }
vec3 hairColour() { return HAIRS[((inLook.y >> 27) & 7u) % 6u]; }

// The face: nobody comes near enough to be known by it, but at a few metres a head without eyes,
// brows and a mouth is a thumb.
Surface face(vec3 q, Surface s)
{
    vec3  skin  = bareSkin();
    vec3  hair  = hairColour();
    float ahead = smoothstep(0.030, 0.060, q.z);
    float x     = abs(q.x);
    s.albedo    = skin;
    // Blood near the surface: cheeks, nose and ears.
    float warm = ahead * (hill(x - 0.040, 0.020) * hill(q.y - 1.608, 0.020) + hill(x, 0.014) * hill(q.y - 1.610, 0.014)) +
                 smoothstep(0.076, 0.084, x);
    s.albedo *= mix(vec3(1.0), vec3(1.12, 0.84, 0.78), 0.75 * clamp(warm, 0.0, 1.0));
    float eyes  = ahead * hill(x - 0.031, 0.0115) * hill(q.y - 1.647, 0.0068);
    float brows = ahead * hill(x - 0.032, 0.018) * hill(q.y - 1.667 + 0.25 * max(x - 0.034, 0.0), 0.0055);
    float mouth = ahead * smoothstep(0.027, 0.020, x) * hill(q.y - 1.578, 0.0050);
    float under = ahead * smoothstep(0.022, 0.012, x) * hill(q.y - 1.596, 0.006);
    s.albedo    = mix(s.albedo, skin * 0.20, 0.85 * eyes);
    s.albedo    = mix(s.albedo, hair * 0.8, 0.70 * brows);
    s.albedo    = mix(s.albedo, skin * vec3(0.62, 0.36, 0.34), 0.75 * mouth);
    s.open *= 1.0 - 0.35 * under - 0.25 * ahead * hill(x - 0.030, 0.018) * hill(q.y - 1.652, 0.013);
    if (((inLook.z >> 29) & 1u) != 0u)
    {
        float cheek = smoothstep(1.612, 1.596, q.y + 0.35 * max(0.055 - x, 0.0)) * smoothstep(-0.01, 0.02, q.z);
        float lip   = smoothstep(0.034, 0.026, x) * hill(q.y - 1.590, 0.006);
        float grown = max(cheek * (1.0 - 0.7 * mouth), ahead * lip);
        s.albedo    = mix(s.albedo, hair * (0.8 + 0.5 * grain(q * vec3(160.0, 60.0, 160.0))), 0.88 * grown);
    }
    else if (((inLook.z >> 30) & 1u) == 0u)
    {
        // Shaved, this morning.
        s.albedo *= mix(vec3(1.0), vec3(0.82, 0.86, 0.90), 0.6 * smoothstep(1.606, 1.590, q.y) * smoothstep(0.0, 0.03, q.z));
    }
    // Close-cut hair begins on the skin above the ears.
    s.albedo = mix(s.albedo, hair, 0.8 * smoothstep(1.632, 1.655, q.y) * smoothstep(0.012, -0.012, q.z));
    s.gloss  = 0.30;
    return s;
}

// A woven or knitted pattern over the top.
vec3 patterned(vec3 colour, vec3 q, float footprint)
{
    uint  pattern = (inLook.z >> 24) & 15u;
    float round   = atan(q.x, q.z) * 0.15;
    if (pattern == PATTERN_CHECK)
    {
        float seen  = 1.0 - smoothstep(0.012, 0.035, footprint);
        vec2  thin  = smoothstep(0.44, 0.49, abs(fract(vec2(round, q.y) / 0.062 + 0.45) - 0.5));
        vec3  dark  = colour * vec3(0.35, 0.34, 0.40);
        vec3  pale  = mix(colour, vec3(0.45, 0.42, 0.36), 0.5);
        float broad = 0.5 * (smoothstep(0.18, 0.24, abs(fract(round / 0.062) - 0.5)) + smoothstep(0.18, 0.24, abs(fract(q.y / 0.062) - 0.5)));
        vec3  check = mix(mix(colour, dark, 0.62 * broad), pale, 0.55 * max(thin.x, thin.y));
        return mix(mix(colour, dark, 0.30), check, seen);
    }
    if (pattern == PATTERN_STRIPES)
    {
        float seen = 1.0 - smoothstep(0.012, 0.030, footprint);
        // Narrow ones of undyed wool on the colour.
        vec3  pale   = mix(vec3(0.44, 0.41, 0.35), colour, 0.35);
        float stripe = smoothstep(0.30, 0.36, abs(fract(q.y / 0.038) - 0.5));
        return mix(colour * 0.8, pale, mix(0.34, stripe, seen));
    }
    if (pattern == PATTERN_KNITTED)
    {
        // A ring of figures round the yoke.
        float seen = 1.0 - smoothstep(0.010, 0.030, footprint);
        float band = smoothstep(0.050, 0.044, abs(q.y - 1.36));
        vec2  cell = fract(vec2(round / 0.030, (q.y - 1.31) / 0.033)) - 0.5;
        float mark = step(abs(cell.x) + abs(cell.y), 0.36);
        vec3  pale = mix(vec3(0.46, 0.43, 0.37), colour * 0.4, step(0.30, dot(colour, vec3(0.33))));
        return mix(colour, pale, 0.85 * band * mix(0.42, mark, seen));
    }
    return colour;
}

// The folds a cloth hangs in, from how it is worn: along the limb where it is long and loose, across
// it where it bunches up at a joint or a shoe.
Surface cloth(vec3 q, Surface s, float footprint)
{
    float own   = 17.0 * ownNumber(1u);
    float side  = q.x < 0.0 ? -1.0 : 1.0;
    float x     = abs(q.x);
    float aside = sqrt(q.x * q.x + 0.0009);  // the same with no crease down the middle
    vec3  top   = unpackColour(inLook.y);
    vec3  legs  = unpackColour(inLook.z);
    vec3  other = unpackColour(inLook.w);
    vec3  shirt = ownNumber(2u) < 0.6 ? vec3(0.50, 0.48, 0.43) : vec3(0.20, 0.25, 0.32);
    bool  open  = ((inLook.z >> 28) & 1u) != 0u;
    float seam  = 0.0;
    float rise  = 0.0;  // -0.5 .. 0.5
    s.gloss     = 0.0;
    if (inPiece == PIECE_TOP || inPiece == PIECE_COAT)
    {
        float drape = grain(vec3(q.x * 11.0, q.y * 5.0 + aside * 9.0, q.z * 11.0) + own) - 0.5;
        float pull  = grain(vec3((aside * 0.8 + q.y) * 24.0, (q.y - aside) * 6.0, q.z * 9.0 + q.x * 6.0) + own) - 0.5;
        float bunch = grain(vec3(q.x * 9.0, q.y * 36.0 + 9.0 * q.x, q.z * 9.0) + own) - 0.5;
        rise        = 0.9 * drape + 0.8 * pull * (hill(x - 0.15, 0.07) + hill(q.y - 1.08, 0.09)) + 0.45 * bunch * hill(q.y - 0.99, 0.10);
        s.relief    = 0.011 * rise;
        s.albedo    = patterned(top, q, footprint);
        if (open)
        {
            // Worn open: the shirt between its edges, and the lapels.
            float gap  = 0.016 + 0.052 * smoothstep(1.16, 1.47, q.y) + 0.05 * smoothstep(1.02, 0.62, q.y);
            float edge = q.z > 0.0 ? smoothstep(gap + 0.004, gap - 0.004, x) : 0.0;
            s.albedo   = mix(top, inPiece == PIECE_COAT ? legs * 0.6 : shirt, edge);
            s.open *= 1.0 - 0.30 * edge;
            seam = q.z > 0.0 ? hill(x - gap - 0.004, 0.006) : 0.0;
            seam += 0.6 * hill(q.y - 1.10, 0.008) * smoothstep(0.045, 0.06, x) * smoothstep(0.14, 0.125, x) * step(0.0, q.z);
        }
        else if (inPiece == PIECE_TOP)
        {
            // The neck of it, and a row of buttons on a shirt.
            float neck = ownNumber(3u);
            float vee  = neck < 0.45 ? smoothstep(-0.003, 0.003, 0.55 * (q.y - 1.405) - x) * step(0.0, q.z) : 0.0;
            s.albedo   = mix(s.albedo, bareSkin(), vee);
            seam       = q.z > 0.0 && neck < 0.45 ? 0.5 * hill(x - 0.014, 0.003) : 0.0;
            seam += 0.6 * hill(q.y - 1.472, 0.005) * (1.0 - vee);
        }
        seam += 0.5 * hill(q.y - 0.905, 0.006) * step(q.y, 1.0) * (inPiece == PIECE_TOP ? 1.0 : 0.0);
        // Shoulder straps, or one across.
        if (wears(inLook, PIECE_RUCKSACK))
        {
            float strap = smoothstep(0.024, 0.020, abs(x - 0.108)) * smoothstep(1.08, 1.12, q.y);
            strap       = max(strap, q.z < 0.0 ? smoothstep(0.13, 0.12, x) * smoothstep(1.0, 1.05, q.y) : 0.0);
            s.albedo    = mix(s.albedo, other * 0.55, strap);
            s.relief += 0.006 * strap;
        }
        if (wears(inLook, PIECE_SATCHEL))
        {
            float line  = (q.y - 0.95) * 0.58 + (q.x - 0.17);
            float strap = smoothstep(0.018, 0.014, abs(line));
            s.albedo    = mix(s.albedo, other * 0.7, strap);
            s.relief += 0.005 * strap;
        }
        s.open *= mix(1.0, 0.62, smoothstep(0.10, 0.165, x) * hill(q.y - 1.24, 0.15));
    }
    else if (inPiece == PIECE_SLEEVE)
    {
        vec3  about = vec3(x - PERSON_ARM_ACROSS, q.y, q.z);
        float bunch = grain(vec3(about.x * 14.0, q.y * 27.0 + 16.0 * q.z, q.z * 12.0 + side * 5.0) + own) - 0.5;
        float along = grain(vec3(about.x * 26.0, q.y * 5.0, q.z * 26.0 + side * 5.0) + own) - 0.5;
        rise        = 0.6 * along + bunch * (0.35 + hill(q.y - 1.12, 0.08) + 0.7 * hill(q.y - 0.92, 0.05) + 0.5 * hill(q.y - 1.36, 0.06));
        s.relief    = 0.009 * rise;
        s.albedo    = patterned(top, vec3(about.x, q.y, q.z) * vec3(3.0, 1.0, 3.0), footprint);
        seam        = 0.6 * hill(q.y - 0.905, 0.004) + 0.4 * hill(q.y - 1.40, 0.006);
        s.open *= mix(1.0, 0.55, smoothstep(0.0, -0.035, about.x) * smoothstep(0.95, 1.2, q.y));
    }
    else if (inPiece == PIECE_TROUSERS || inPiece == PIECE_SEAT)
    {
        // The seat is one piece of cloth, not two halves that meet in the middle.
        bool  seat  = inPiece == PIECE_SEAT;
        vec3  about = vec3((seat ? aside : x) - PERSON_HIP_ACROSS, q.y, q.z);
        side        = seat ? 0.0 : side;
        float along = grain(vec3(about.x * 20.0, q.y * 3.6, q.z * 20.0 + side * 7.0) + own) - 0.5;
        float bunch = grain(vec3(about.x * 10.0, q.y * 25.0 + side * 11.0 * about.x + 9.0 * q.z, q.z * 10.0 + side * 7.0) + own) - 0.5;
        rise        = 0.75 * along + bunch * (0.12 + 0.85 * hill(q.y - 0.47, 0.09) + 1.15 * hill(q.y - 0.10, 0.09) + 0.8 * hill(q.y - 0.85, 0.08));
        s.relief    = 0.011 * rise;
        s.albedo    = legs;
        // Worn paler over the knees and the thighs, and a seam down the outside.
        s.albedo *= 1.0 + 0.22 * smoothstep(0.02, 0.06, q.z) * (hill(q.y - 0.50, 0.10) + 0.6 * hill(q.y - 0.70, 0.13));
        seam = 0.5 * hill(q.z, 0.004) * step(0.03, about.x) + 0.5 * hill(q.y - 0.075, 0.004);
        s.open *= mix(1.0, 0.60, smoothstep(0.01, -0.05, about.x) * smoothstep(0.25, 0.80, q.y));
    }
    else if (inPiece == PIECE_SKIRT)
    {
        float round = atan(q.x, q.z);
        float hang  = grain(vec3(cos(round) * 4.5, q.y * 2.2, sin(round) * 4.5) + own) - 0.5;
        float fine  = grain(vec3(cos(round) * 11.0, q.y * 2.5, sin(round) * 11.0) + own) - 0.5;
        rise        = (1.1 * hang + 0.7 * fine) * smoothstep(1.0, 0.75, q.y);
        s.relief    = 0.020 * rise;
        s.albedo    = legs;
        if (ownNumber(4u) < 0.3)
        {
            // A small print.
            vec2  cell  = vec2(round * 0.16, q.y) / 0.026;
            vec2  off   = vec2(hash12(floor(cell)), hash12(floor(cell) + 7.7)) - 0.5;
            float print = smoothstep(0.26, 0.18, length(fract(cell) - 0.5 - 0.45 * off)) * (1.0 - smoothstep(0.010, 0.025, footprint));
            s.albedo    = mix(s.albedo, mix(vec3(0.42, 0.38, 0.32), legs, 0.4), 0.55 * print);
        }
        seam = 0.6 * hill(q.y - 0.372, 0.004);
    }
    else if (inPiece == PIECE_SCARF)
    {
        rise     = grain(vec3(q.x * 14.0, q.y * 52.0 + 22.0 * q.x, q.z * 14.0) + own) - 0.5;
        s.relief = 0.012 * rise;
        s.albedo = other;
    }
    // The weave, which close to is not one flat colour, and what the folds keep from the light.
    float weave = grain(q * 210.0) - 0.5;
    s.albedo *= 1.0 + 0.22 * weave * (1.0 - smoothstep(0.002, 0.006, footprint)) + 0.12 * (grain(q * 13.0 + own) - 0.5);
    s.albedo *= clamp(1.0 + 0.50 * rise, 0.55, 1.20);
    s.albedo *= 1.0 - 0.45 * clamp(seam, 0.0, 1.0) * (1.0 - smoothstep(0.004, 0.012, footprint));
    s.open *= clamp(1.0 + 0.7 * rise, 0.55, 1.1);
    return s;
}

Surface surfaceAt(vec3 q, float footprint)
{
    Surface s     = Surface(vec3(0.2), 0.0, inOpen, 0.0);
    vec3    other = unpackColour(inLook.w);
    switch (inPiece)
    {
        case PIECE_HEAD:
            s = face(q, s);
            if (wears(inLook, PIECE_HAT) || wears(inLook, PIECE_CAP))
            {
                s.open *= mix(1.0, 0.55, smoothstep(1.61, 1.67, q.y));
            }
            break;
        case PIECE_NECK:
        case PIECE_HAND:
        {
            s.albedo = bareSkin() * (inPiece == PIECE_NECK ? 0.92 : 1.0);
            // Fingers.
            float fingers = smoothstep(0.775, 0.755, q.y) * smoothstep(0.30, 0.48, abs(fract((q.z - 0.012) / 0.0165) - 0.5));
            s.albedo *= 1.0 - 0.45 * fingers * (1.0 - smoothstep(0.004, 0.010, footprint));
            s.gloss = 0.25;
            break;
        }
        case PIECE_LEG:
        {
            float worn = ownNumber(5u);
            s.albedo   = worn < 0.45 ? vec3(0.030, 0.029, 0.034) : worn < 0.70 ? vec3(0.34, 0.30, 0.24) : bareSkin();
            s.open *= mix(1.0, 0.45, smoothstep(0.24, 0.42, q.y));
            break;
        }
        case PIECE_SHOE:
        {
            float kind = ownNumber(6u);
            vec3  hide = kind < 0.4 ? vec3(0.024, 0.021, 0.020) : kind < 0.8 ? vec3(0.085, 0.045, 0.024) : vec3(0.16, 0.125, 0.085);
            float sole = smoothstep(0.018, 0.013, q.y);
            s.albedo   = mix(hide * (0.85 + 0.3 * grain(q * 60.0)), vec3(0.022), sole);
            // Laces.
            s.albedo = mix(s.albedo, hide * 0.4, 0.6 * step(0.5, fract(q.z * 70.0)) * smoothstep(0.016, 0.012, abs(abs(q.x) - PERSON_HIP_ACROSS - 0.13 * q.z)) *
                                                     smoothstep(0.055, 0.065, q.y) * (1.0 - smoothstep(0.003, 0.008, footprint)));
            s.open *= mix(0.55, 1.0, smoothstep(0.0, 0.05, q.y));
            s.gloss = kind < 0.8 ? 0.6 : 0.1;
            break;
        }
        case PIECE_HAIR_SHORT:
        case PIECE_HAIR_LONG:
        case PIECE_BUN:
        {
            float locks = grain(vec3(q.x * 85.0, q.y * 13.0 + 20.0 * q.z, q.z * 60.0));
            float broad = grain(vec3(q.x * 30.0, q.y * 7.0, q.z * 30.0) + 5.0);
            s.albedo    = hairColour() * (0.55 + 0.55 * locks + 0.40 * broad);
            s.relief    = 0.005 * broad + 0.002 * locks;
            s.gloss     = 0.55;
            if (inPiece != PIECE_BUN)
            {
                // Where it begins: over the brow, round the temples, above the ears, at the nape.
                float ahead  = normalize(q.xz + vec2(0.0, 0.004)).y;
                float behind = mix(1.548, 1.628, smoothstep(-0.75, 0.1, ahead));
                float brow   = 1.690 + 0.014 * sqrt(max(1.0 - ahead * ahead, 0.0));
                float line   = inPiece == PIECE_HAIR_SHORT ? mix(behind, brow, smoothstep(0.30, 0.80, ahead))
                                                           : mix(1.3, 1.690, smoothstep(0.45, 0.80, ahead));
                float uneven = 0.012 * (grain(vec3(q.xz * 60.0, 2.0)) - 0.5) + 0.006 * (locks - 0.5);
                float grown  = smoothstep(-0.003, 0.004, q.y - line + uneven);
                s.albedo     = mix(bareSkin(), s.albedo, grown);
                s.relief *= grown;
            }
            break;
        }
        case PIECE_HAT:
        {
            float band = smoothstep(0.004, 0.0, abs(q.y - 1.708) - 0.008) * step(length(q.xz), 0.112);
            s.albedo   = mix(other * (0.9 + 0.2 * grain(q * 40.0)), other * 0.25, band);
            break;
        }
        case PIECE_CAP:
            s.albedo = other * (0.80 + 0.4 * grain(q * 90.0));
            break;
        case PIECE_BEANIE:
        {
            float rib = sin(atan(q.x, q.z) * 44.0);
            s.albedo  = other * (1.0 + 0.12 * rib * (1.0 - smoothstep(0.004, 0.010, footprint)));
            s.relief  = 0.0015 * rib;
            break;
        }
        case PIECE_RUCKSACK:
        {
            float fold  = grain(vec3(q.x * 12.0, q.y * 17.0, q.z * 12.0)) - 0.5;
            s.albedo    = other * (1.0 + 0.5 * fold);
            s.relief    = 0.010 * fold;
            float lid   = hill(q.y - 1.345, 0.008);
            float strap = q.z < -0.2 ? smoothstep(0.012, 0.009, abs(abs(q.x) - 0.065)) * step(1.05, q.y) : 0.0;
            float pouch = q.z < -0.2 ? hill(max(abs(q.x) - 0.095, abs(q.y - 1.12) - 0.075), 0.005) : 0.0;
            s.albedo *= 1.0 - 0.6 * max(lid, max(0.7 * strap, 0.6 * pouch));
            break;
        }
        case PIECE_BASKET:
        {
            float round = atan(q.x + PERSON_ARM_ACROSS, q.z - 0.02);
            float row   = q.y / 0.018;
            float weave = sin(round * 18.0 + PI * floor(row)) * (1.0 - smoothstep(0.006, 0.016, footprint));
            float full  = step(q.y, 0.56) * smoothstep(0.112, 0.100, length((q.xz - vec2(-PERSON_ARM_ACROSS, 0.02)) * vec2(1.12, 0.72))) * step(0.515, q.y);
            s.albedo    = vec3(0.27, 0.165, 0.075) * (0.80 + 0.35 * weave) * (0.65 + 0.35 * smoothstep(0.05, 0.25, abs(fract(row) - 0.5)));
            s.relief    = 0.003 * weave;
            s.albedo    = mix(s.albedo, mix(vec3(0.05, 0.10, 0.025), vec3(0.42, 0.38, 0.32), step(0.55, grain(vec3(q.xz * 22.0, 3.0)))), full);
            break;
        }
        case PIECE_SATCHEL:
        {
            float flap = hill(q.y - 0.845 - 0.8 * pow(abs(q.z + 0.03), 1.5), 0.006);
            s.albedo   = other * (0.85 + 0.3 * grain(q * 50.0)) * (1.0 - 0.6 * flap);
            s.gloss    = 0.3;
            break;
        }
        default:
            s = cloth(q, s, footprint);
            break;
    }
    return s;
}

void main()
{
    vec3    p         = inCameraRelative + frame.cameraPosition.xyz;
    vec3    n         = normalize(inNormal);
    vec3    view      = normalize(-inCameraRelative);
    vec3    dpdx      = dFdx(inCameraRelative);
    vec3    dpdy      = dFdy(inCameraRelative);
    float   footprint = max(length(dFdx(inRest)), length(dFdy(inRest)));
    Surface s         = surfaceAt(inRest, footprint);

    // Lean the surface the way its folds fall, from how they change across the pixel (Mikkelsen).
    vec3  r1   = cross(dpdy, n);
    vec3  r2   = cross(n, dpdx);
    float det  = dot(dpdx, r1);
    vec3  rise = sign(det) * (dFdx(s.relief) * r1 + dFdy(s.relief) * r2) / max(abs(det), 1e-12);
    float steep = length(rise);
    rise *= min(1.0, 0.9 / max(steep, 1e-4)) * (1.0 - smoothstep(0.012, 0.05, footprint));
    n = normalize(n - rise);

    float wet = habitat.weather.z;
    s.albedo *= 1.0 - 0.30 * wet;

    vec3 round  = ambientLight(p, n);
    vec3 direct = max(surfaceLight(heightMap, profileMap, arcMap, cloudMap, p, n, inCameraRelative) - round, vec3(0.0));
    vec3 color  = s.albedo * (direct * mix(0.75, 1.0, s.open) + (round + groundGlow(p, n)) * s.open);
    // Wool and cotton are paler at a glancing look; hair, leather and skin shine a little.
    float glance = pow(1.0 - max(dot(n, view), 0.0), 4.0);
    color += (round * s.open + 0.25 * direct) * glance * mix(0.035, 0.10, max(s.gloss, 0.5 * wet));
    Haze haze = aerialPerspective(frame.cameraPosition.xyz, p);
    outColor  = vec4(color * haze.transmittance + haze.inscatter, length(inCameraRelative));
}
