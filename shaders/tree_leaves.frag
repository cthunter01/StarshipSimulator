#version 450

// Leaves: cards cut from the leaf atlas, lit leaf by leaf -- what faces the sun and the eye sends
// light back, what stands between them lets it through, yellower -- under the crown's own soft
// light and shade. Inside a crown the sun comes in flecks, not as a dimmer light; what the flecks
// miss is lit by the leaves round it, green. Rain leaves them darker and glossy.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 0
#include "shadow.glsl"
#include "noise.glsl"
#define TREES_UNIFORM 3
#include "tree.glsl"
#include "foliage.glsl"

layout(set = 2, binding = 1) uniform sampler2D leafAtlas;

layout(location = 0) in vec3 inCameraRelative;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inAcross;
layout(location = 3) in vec3 inAlong;
layout(location = 4) in vec2 inUv;
layout(location = 5) in vec4 inShade;
layout(location = 6) in vec3 inInTree;
layout(location = 7) in vec3 inTransmittance;
layout(location = 8) in vec3 inInscatter;
layout(location = 9) flat in vec4 inSun0;
layout(location = 10) flat in vec4 inSun1;
layout(location = 11) flat in vec4 inTree;

layout(location = 0) out vec4 outColor;

// The sun in a crown comes through its gaps: a share `reached` of the leaves stand in full light and
// the rest in none. How lit a leaf is, 0..1, that share on average; smoothed into just the average
// where the patches (a hand or two across) shrink to a pixel. `at`: metres, in the tree's own axes;
// `own`: something random about the leaf.
float sunFlecks(vec3 at, float own, float reached, float distance)
{
    float patches = valueNoise3(at * 2.3) * 0.72 + 0.28 * fract(own * 7.13);
    // The patches' values crowd about a half: spread them out evenly.
    float even    = smoothstep(0.16, 0.84, patches);
    float soft    = 0.16 + 0.5 * smoothstep(60.0, 190.0, distance);
    float lit     = smoothstep(-soft, soft, reached * (1.0 + 2.0 * soft) - soft - even);
    return mix(lit, reached, smoothstep(90.0, 200.0, distance));
}

// Far off, fewer cards stand for all of them and have grown to fill the crown, and one spray on each
// would have leaves the size of doors. There a card wears a whole bough: `many` rows of as many
// sprays, reaching out to either side. uv: in the atlas, on this card's tile. Returns the texel, its
// lean turned to the card's own axes; own: a random number of the spray's.
vec4 boughTexel(vec2 uv, vec2 dx, vec2 dy, int species, float noise, float many, out float own)
{
    const float TILES = 4.0;  // StarshipSimulator::kLeafTilesAcross
    vec2  tile  = floor(uv * TILES);
    vec2  at    = uv * TILES - tile;
    at.y        = 1.0 - at.y;  // up the spray
    // What hangs stays whole from top to bottom, or its strands would be cut to pieces.
    bool  hangs = species == WILLOW || species == BIRCH;
    vec2  rows  = vec2(many, hangs ? 1.0 : many);
    vec2  cell  = clamp(floor(at * rows), vec2(0.0), rows - 1.0);
    vec2  in_   = at * rows - cell;
    float pick  = fract(noise * 57.3 + dot(cell, vec2(0.37, 0.71)));
    float flip  = pick < 0.5 ? -1.0 : 1.0;
    own         = fract(pick * 31.7);
    vec2  along = vec2(0.0, 1.0);
    vec2  spray;
    vec2  finer;
    if (hangs)
    {
        finer = vec2(many, 1.0 + 0.40 * own);  // no two of a length
        spray = vec2(0.5 + flip * (in_.x - 0.5), in_.y * finer.y);
    }
    else
    {
        const float REACH = 1.24;
        float side = sign(2.0 * cell.x - many + 1.0);
        along      = normalize(vec2(side * (0.62 + 0.5 * (own - 0.5)), 1.0));
        vec2 from  = (in_ - vec2(0.5 - 0.42 * side, -0.05)) / REACH;
        finer      = vec2(many / REACH);
        spray      = vec2(0.5 + flip * dot(from, vec2(along.y, -along.x)), dot(from, along));
    }
    if (any(lessThan(spray, vec2(0.004))) || any(greaterThan(spray, vec2(0.996))))
    {
        return vec4(0.5, 0.5, 0.5, 0.0);
    }
    // (Two drawings of each kind lie side by side.)
    tile.x     = 2.0 * floor(0.5 * tile.x) + step(0.5, fract(pick * 7.9));
    vec4 texel = textureGrad(leafAtlas, (tile + vec2(spray.x, 1.0 - spray.y)) / TILES, dx * finer, dy * finer);
    vec2 lean  = texel.gb * 2.0 - 1.0;
    lean.x *= flip;
    texel.gb = 0.5 + 0.5 * (vec2(along.y, -along.x) * lean.x + along * lean.y);
    return texel;
}

void main()
{
    // Farther off a little blurred: leaves smaller than a pixel or two crawl against the sky if they
    // are sharp.
    float blur     = 0.8 * smoothstep(12.0, 35.0, length(inCameraRelative));
    vec2  uvX      = dFdx(inUv);
    vec2  uvY      = dFdy(inUv);
    int   species  = int(inTree.x + 0.5);
    float seen     = length(inCameraRelative) * trees.view.x;
    // (A spruce's card is a whole branch as it is, and would fall to pieces.)
    float splits   = species == CONIFER ? 0.0 : 1.0;
    float bough    = splits * smoothstep(42.0, 80.0, seen);
    float limb     = splits * smoothstep(115.0, 170.0, seen);
    float own      = 0.5;
    uvX *= exp2(blur);
    uvY *= exp2(blur);
    vec4  texel    = bough < 1.0 ? textureGrad(leafAtlas, inUv, uvX, uvY) : vec4(0.0);
    if (bough > 0.0 && limb < 1.0)
    {
        texel = mix(texel, boughTexel(inUv, uvX, uvY, species, inShade.w, 2.0, own), bough);
    }
    if (limb > 0.0)
    {
        float finer;
        texel = mix(texel, boughTexel(inUv, uvX, uvY, species, inShade.w, 3.0, finer), limb);
        own   = mix(own, finer, limb);
    }
    // The edge of a leaf falls where alpha crosses a half; sharpen it to about a pixel.
    float coverage = clamp((texel.a - 0.5) / max(fwidth(texel.a), 0.06) + 0.5, 0.0, 1.0);
    // Seen along its edge a card would be a bright line: thin it out before that.
    vec3  sheet    = normalize(cross(inAcross, inAlong));
    coverage *= smoothstep(0.04, 0.22, abs(dot(sheet, normalize(inCameraRelative))));
    int   mask     = coverageMask(coverage, inShade.w) & crossFadeMask(inTree.z, gl_FragCoord.xy);
    if (mask == 0)
    {
        discard;
    }
    gl_SampleMask[0] = mask;

    vec3  p     = inCameraRelative + frame.cameraPosition.xyz;
    vec3  up    = localUp(p);
    vec3  view  = normalize(-inCameraRelative);
    float wet   = habitat.weather.z;
    float twig  = 1.0 - smoothstep(0.10, 0.20, texel.r);

    // The leaf's own face, turned toward the eye, and the crown's.
    vec3 across = normalize(inAcross);
    vec3 along  = normalize(inAlong);
    vec2 lean   = texel.gb * 2.0 - 1.0;
    vec3 face   = normalize(sheet + 0.9 * (across * lean.x + along * lean.y));
    face        = dot(face, view) < 0.0 ? -face : face;
    vec3 crown  = normalize(inNormal);

    float light   = texel.r;
    float open    = inShade.x;
    vec3  albedo  = leafAlbedo(species, inTree.y) * leafVariety(mix(fract(inShade.w * 5.37), own, 0.6 * bough), open);
    // Here and there a spray has begun to turn.
    albedo *= mix(vec3(1.0), vec3(1.32, 1.10, 0.82), smoothstep(0.95, 1.0, fract(inShade.w * 11.93)) * (0.3 + 0.7 * light));
    albedo *= (0.45 + 0.85 * light) * mix(1.0, 0.86 + 0.28 * own, bough);
    vec3  through = leafThrough(albedo) * (1.0 - twig);
    albedo        = mix(albedo, vec3(0.055, 0.042, 0.030), twig) * (1.0 - 0.22 * wet);

    vec3  color = albedo * ambientLight(p, normalize(crown + 0.5 * face)) * crownFill(open);
    float distance = length(inCameraRelative);
    float boughs   = 1.0 - smoothstep(30.0, 45.0, distance);
    for (int i = 0; i < 2; ++i)
    {
        vec4 sun = i == 0 ? inSun0 : inSun1;
        if (sun.w < -0.5 || sun.g <= 0.0)
        {
            continue;
        }
        int   beam   = int(sun.w + 0.5);
        vec3  toward = beamDirection(p, beam);
        float facing = dot(face, toward);
        // The crown's own form decides how much of the sun its surface catches.
        float form   = clamp(dot(crown, toward) * 0.55 + 0.45, 0.0, 1.0);
        float within = inShade[1 + i];
        // Close by, the shadow map knows the gaps between the boughs. Farther off it is only asked
        // whether something else stands between the crown and the sun, from the crown's sunny side;
        // which leaves the sun finds in the crown itself is then drawn by lot, as many as it
        // reaches on average.
        float reach  = 0.0;
        float around = 1.0;
        if (boughs < 1.0)
        {
            vec3 sunny = toward * (1.1 * trees.crowns[species].z * inTree.w);
            around     = shadowFrom(2, inCameraRelative + sunny, vec3(0.0), beam);
            reach      = around * sunFlecks(inInTree, inShade.w + 0.31 * light, within, distance);
        }
        if (boughs > 0.0)
        {
            around = crownShadow(inCameraRelative, crown, beam);
            reach  = mix(reach, around * mix(0.55, 1.0, within), boughs);
        }
        reach *= mix(0.55, 1.0, form);
        // The wax on a leaf, which rain makes a mirror of.
        vec3  between = normalize(toward + view);
        float gloss   = max(dot(face, between), 0.0);
        float sheen   = mix(0.042 * pow(gloss, 7.0), 0.09 * pow(gloss, 26.0), wet);
        color += sun.rgb * reach *
                 (albedo * (0.76 * max(facing, 0.0) + 0.12) + through * (0.80 * max(-facing, 0.0) + 0.05) +
                  sheen * max(facing, 0.0) * (1.0 - twig));
        // Some of it has been from leaf to leaf before it gets here, and falls every way.
        color += sun.rgb * mix(0.35, 1.0, around) * sqrt(within) * 0.13 * through;
    }
    // The bright land and sky overhead mirrored in the leaves.
    float glance = pow(1.0 - max(dot(face, view), 0.0), 5.0);
    color += ambientLight(p, reflect(-view, face)) * open *
             (0.030 + 0.050 * glance + wet * (0.012 + 0.09 * glance)) * (1.0 - twig);

    outColor = vec4(color * inTransmittance + inInscatter, length(inCameraRelative));
}
