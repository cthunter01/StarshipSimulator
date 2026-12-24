#version 450

// Leaves: cards cut from the leaf atlas, lit leaf by leaf -- what faces the sun and the eye sends
// light back, what stands between them lets it through -- under the crown's own soft light and
// shade. Rain leaves them darker and glossy.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 0
#include "shadow.glsl"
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

void main()
{
    vec4  texel    = texture(leafAtlas, inUv);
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
    int   species = int(inTree.x + 0.5);
    float twig  = 1.0 - smoothstep(0.10, 0.20, texel.r);

    // The leaf's own face, turned toward the eye, and the crown's.
    vec3 across = normalize(inAcross);
    vec3 along  = normalize(inAlong);
    vec2 lean   = texel.gb * 2.0 - 1.0;
    vec3 face   = normalize(sheet + 0.9 * (across * lean.x + along * lean.y));
    face        = dot(face, view) < 0.0 ? -face : face;
    vec3 crown  = normalize(inNormal);

    float light   = texel.r;
    vec3  albedo  = leafAlbedo(species, inTree.y) * (0.45 + 0.85 * light);
    vec3  through = leafThrough(albedo) * (1.0 - twig);
    albedo        = mix(albedo, vec3(0.055, 0.042, 0.030), twig) * (1.0 - 0.22 * wet);

    float open  = inShade.x;
    vec3  color = albedo * ambientLight(p, normalize(crown + 0.5 * face)) * mix(0.62, 1.30, open);
    for (int i = 0; i < 2; ++i)
    {
        vec4 sun = i == 0 ? inSun0 : inSun1;
        if (sun.w < -0.5 || sun.g <= 0.0)
        {
            continue;
        }
        vec3  toward = beamDirection(p, int(sun.w + 0.5));
        float facing = dot(face, toward);
        // Leaves deep in the crown stand in the shade of the others; the crown's own form decides
        // how much of the sun its surface catches.
        float form   = clamp(dot(crown, toward) * 0.55 + 0.45, 0.0, 1.0);
        // What stands between the crown and the sun is looked up from the crown's sunny side, for
        // its own shade is in inShade already; close by, single boughs shade one another too.
        int   beam   = int(sun.w + 0.5);
        vec3  sunny  = toward * (1.1 * trees.crowns[species].z * inTree.w);
        float lit    = treeShadow(inCameraRelative + sunny, vec3(0.0), beam);
        float boughs = 1.0 - smoothstep(30.0, 45.0, length(inCameraRelative));
        if (boughs > 0.0)
        {
            lit *= mix(1.0, treeShadow(inCameraRelative, crown, beam), 0.65 * boughs);
        }
        float reach  = inShade[1 + i] * mix(0.45, 1.0, form) * lit;
        vec3  sheen  = vec3(0.0);
        if (wet > 0.0)
        {
            vec3 between = normalize(toward + view);
            sheen = vec3(0.09 * wet * pow(max(dot(face, between), 0.0), 26.0));
        }
        // Some of it has been from leaf to leaf before it gets here, and falls every way.
        color += sun.rgb * reach *
                 (albedo * (0.72 * max(facing, 0.0) + 0.19) + through * (0.72 * max(-facing, 0.0) + 0.04) +
                  sheen * max(facing, 0.0));
    }
    // The bright land and sky overhead mirrored in wet leaves.
    float glance = pow(1.0 - max(dot(face, view), 0.0), 5.0);
    color += ambientLight(p, reflect(-view, face)) * open * (0.012 + 0.018 * wet + 0.11 * wet * glance) *
             (1.0 - twig);

    outColor = vec4(color * inTransmittance + inInscatter, length(inCameraRelative));
}
