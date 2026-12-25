#version 450

// A distant crown, shaded as the lumpy solid it looks like from there: sunlit on one side, dark on
// the other and underneath. Its light adds up to what tree_leaves.frag gives the same tree close
// to, and its outline is as ragged.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "noise.glsl"
#define TREES_UNIFORM 2
#include "tree.glsl"
#include "foliage.glsl"

layout(location = 0) in vec3 inPlane;
layout(location = 1) in vec3 inCameraRelative;
layout(location = 2) flat in vec3 inRight;
layout(location = 3) flat in vec3 inOver;
layout(location = 4) flat in vec3 inNear;
layout(location = 5) flat in vec4 inTree;
layout(location = 6) flat in vec3 inToward0;
layout(location = 7) flat in vec3 inToward1;
layout(location = 8) flat in vec4 inSun0;
layout(location = 9) flat in vec4 inSun1;
layout(location = 10) flat in vec3 inAbove;
layout(location = 11) flat in vec3 inBelow;
layout(location = 12) flat in vec3 inTransmittance;
layout(location = 13) flat in vec3 inInscatter;

layout(location = 0) out vec4 outColor;

void main()
{
    int   species = int(inTree.x + 0.5);
    vec4  crown   = trees.crowns[species];
    // Clumps of foliage, for as long as they are bigger than a pixel.
    float pixel   = fwidth(inPlane.x);
    float close   = 1.0 - smoothstep(0.10, 0.45, pixel);
    vec2  grain   = inPlane.xy * vec2(2.3, 2.3 * inPlane.z) + inTree.w * 57.0;
    float lumps   = (valueNoise(grain) - 0.5) + 0.6 * (valueNoise(grain * 2.4) - 0.5);
    int   ours    = ~crossFadeMask(1.0 - inTree.z, gl_FragCoord.xy);

    // How far inside the outline, in its radii. A cone's narrows toward its top, seen from the side.
    float aside = 1.0;
    if (crown.w > 0.0)
    {
        float level = clamp(dot(normalize(inOver), vec3(0.0, 1.0, 0.0)), 0.0, 1.0);
        aside       = mix(1.0, clamp(0.5 - 0.5 * inPlane.y, 0.02, 1.0) * 1.15, level * crown.w);
    }
    vec2  q     = vec2(inPlane.x / aside, inPlane.y * mix(1.0, 0.72, crown.w));
    float far   = length(q);
    float edge  = 1.0 - far + lumps * 0.42 * close;
    float cover = clamp(edge / max(pixel, 1e-3) + 0.5, 0.0, 1.0);
    int   mask  = coverageMask(cover, inTree.w) & ours;
    if (inPlane.y < 0.0 && cover < 0.5)
    {
        // Under the crown: the trunk, for as wide as it is.
        float girth = trunkGirth(species) / crown.z;
        int   stem  = coverageMask(clamp((girth - abs(inPlane.x)) / max(pixel, 1e-3) + 0.5, 0.0, 1.0) *
                                       min(2.0 * girth / max(pixel, 1e-3), 1.0),
                                   inTree.w) & ours;
        if (stem != 0)
        {
            gl_SampleMask[0] = stem;
            vec3 bark = trunkColor(species) * (mix(inBelow, inAbove, 0.5) * 0.8 +
                                               0.22 * (inSun0.rgb + inSun1.rgb));
            outColor  = vec4(bark * inTransmittance + inInscatter, length(inCameraRelative));
            return;
        }
    }
    if (mask == 0)
    {
        discard;
    }
    gl_SampleMask[0] = mask;

    // The point of the crown's surface seen here, in its unit ball, and the way it faces.
    float out_   = min(far, 0.995);
    vec3  at     = normalize(inRight) * q.x * aside + inOver * inPlane.y;
    vec3  ball   = normalize(at * min(1.0, 0.98 / max(length(at), 1e-3)) + inNear * sqrt(1.0 - out_ * out_));
    vec3  bump   = vec3(valueNoise(grain + 11.0) - 0.5, valueNoise(grain + 23.0) - 0.5,
                        valueNoise(grain + 37.0) - 0.5) * (1.3 * close);
    vec3  normal = normalize(ball / crown.zyz * crown.z + bump);

    float wet    = habitat.weather.z;
    float open   = crownOpen(ball.y + lumps * 0.8 * close);
    vec3  albedo = leafAlbedo(species, inTree.y) * leafVariety(clamp(0.5 + lumps * close, 0.0, 1.0), open);
    vec3  color  = albedo * (1.0 - 0.22 * wet) * mix(inBelow, inAbove, normal.y * 0.5 + 0.5) * crownFill(open);
    for (int i = 0; i < 2; ++i)
    {
        vec3  sun    = i == 0 ? inSun0.rgb : inSun1.rgb;
        vec3  toward = i == 0 ? inToward0 : inToward1;
        float form   = clamp(dot(normal, toward) * 0.55 + 0.45, 0.0, 1.0);
        float reach  = throughCrown(ball * 0.9, toward, crown, inSun0.w) * mix(0.45, 1.0, form);
        // Leaves lie every way: on average a quarter of the sun comes back off them and a quarter
        // through them, more of either where the crown faces it.
        float back   = dot(inNear, toward) * 0.5 + 0.5;
        color += sun * reach * (albedo * (1.0 - 0.22 * wet) * mix(0.14, 0.38, back) +
                                leafThrough(albedo) * mix(0.40, 0.14, back));
    }
    color += inAbove * open * (0.026 + 0.020 * wet);

    // Between the clumps of leaves one looks into the dark of the crown.
    color *= 1.0 + 1.1 * lumps * close;

    outColor = vec4(color * inTransmittance + inInscatter, length(inCameraRelative));
}
