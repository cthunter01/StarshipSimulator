#version 450

// Blades, leaves, stems and petals of what grows near by (grass.vert, plant.vert): thin things that
// the sun shines through, darker down among the roots, with a film of water on them after the rain.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "noise.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 0
#include "shadow.glsl"

layout(location = 0) in vec3 inNormal;
layout(location = 1) in vec3 inCameraRelative;
layout(location = 2) in vec3 inAlbedo;
layout(location = 3) in vec4 inLeaf;  // x: open to the sky, y: lets light through (less than 0: a
                                      // bulrush's cob, which is felt), z: gloss, w: lit as a blade
                                      // (0) .. as the ground (1)
layout(location = 4) flat in vec3 inSun;
layout(location = 5) flat in vec4 inTowardSun;
layout(location = 6) flat in vec3 inFill;
layout(location = 7) flat in vec3 inTransmittance;
layout(location = 8) flat in vec3 inInscatter;
layout(location = 9) flat in vec3 inGround;

layout(location = 0) out vec4 outColor;

void main()
{
    // Of a triangle smaller than a pixel the middle of the pixel may lie well outside, and what is
    // read there well outside its corners' values: below nothing, which would be a black speck.
    vec4  leaf     = clamp(inLeaf, 0.0, 1.0);
    vec3  albedo   = clamp(inAlbedo, 0.0, 1.0);
    vec3  view     = normalize(inCameraRelative);
    vec3  blade    = normalize(inNormal);
    blade          = dot(blade, view) > 0.0 ? -blade : blade;  // the side we see
    vec3  toward   = inTowardSun.xyz;
    // Leaning the normal to the ground's keeps a meadow from sparkling.
    vec3  n        = normalize(mix(blade, inGround, leaf.w));
    if (inLeaf.y < 0.0)
    {
        // Thousands of seeds packed on end: a fine nap, worn and faded in patches, soft at the edges.
        vec3  round_ = vec3(blade * 0.017 + 3.0) + vec3(0.0, 0.19 * length(inNormal), 0.0);  // (m)
        float close  = 1.0 - smoothstep(0.7, 2.6, length(inCameraRelative));
        float nap    = mix(0.5, valueNoise3(round_ * 900.0), close);
        float worn   = valueNoise3(round_ * 85.0);
        float rim    = 1.0 - max(dot(blade, -view), 0.0);
        albedo *= (0.55 + 0.90 * nap) * (0.72 + 0.56 * worn) * (1.0 + 0.9 * rim * rim);
    }
    float facing   = dot(n, toward);
    float lit      = max((facing + 0.18) / 1.18, 0.0);
    float behind   = max((-dot(blade, toward) + 0.12) / 1.12, 0.0) * leaf.y * (1.0 - leaf.w);
    vec3  sun      = inSun * treeShadow(inCameraRelative, inGround, int(inTowardSun.w + 0.5));

    // Light that comes through a leaf is yellower and more saturated than what it reflects.
    vec3 through  = albedo * vec3(1.55, 1.35, 0.42) * behind * 1.25;
    float rooted  = mix(0.35 + 0.65 * leaf.x, 1.0, leaf.w);
    vec3 color    = (albedo * lit + through) * sun * rooted;
    vec3 p        = inCameraRelative + frame.cameraPosition.xyz;
    // Down among the blades the light has come through them: dim, and green.
    vec3 deep = mix(vec3(-0.10, 0.12, -0.16), vec3(0.0), leaf.x);
    color += albedo * (ambientLight(p, n) + inFill) * (leaf.x + deep);

    if (leaf.z > 0.0)
    {
        // The sky in the wet of a blade, and the sun in it where the blade is turned just so.
        vec3  halfway = normalize(toward - view);
        float nh      = max(dot(normalize(mix(blade, inGround, 0.35)), halfway), 0.0);
        float grazing = pow(1.0 - max(dot(-view, blade), 0.0), 5.0);
        float fresnel = 0.03 + 0.35 * grazing;
        color += leaf.z * leaf.x * (sun * fresnel * 1.6 * pow(nh, 48.0) + habitat.ambientUp.rgb * fresnel * 0.35);
    }
    outColor = vec4(color * inTransmittance + inInscatter, length(inCameraRelative));
}
