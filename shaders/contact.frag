#version 450

// The shade of a stone on the ground (contact.vert), multiplied into the ground already drawn.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 0
#include "shadow.glsl"

layout(location = 0) in vec3 inCameraRelative;
layout(location = 1) in vec2 inAt;
layout(location = 2) flat in vec4 inShade;
layout(location = 3) flat in vec4 inTurned;
layout(location = 4) flat in vec3 inSun;
layout(location = 5) flat in vec3 inRest;
layout(location = 6) flat in vec4 inNormal;

layout(location = 0) out vec4 outColor;

// Distance (m) from a point to the stone's outline on the ground, roughly: an ellipse.
float outline(vec2 at)
{
    vec2  own   = vec2(dot(at, inTurned.xy), dot(at, vec2(-inTurned.y, inTurned.x)));
    vec2  radii = max(inShade.zx, vec2(1e-3));
    float k     = length(own / radii);
    return (k - 1.0) * min(radii.x, radii.y) * (k < 1.0 ? 1.0 : mix(1.0, length(own) / max(k * min(radii.x, radii.y), 1e-4), 0.8));
}

void main()
{
    // The shadow is the outline swept away from the sun, narrowing and softening as it goes.
    float along  = clamp(inAt.x, 0.0, inShade.y);
    float gone   = inShade.y > 1e-3 ? along / inShade.y : 0.0;
    float size   = inShade.x;
    float thrown   = outline(inAt - vec2(along * 0.92, 0.0)) + 0.35 * gone * size;
    float soft   = 0.10 * size + 0.06 * along;
    float shaded = (1.0 - smoothstep(-soft, soft + 0.004, thrown)) * (1.0 - 0.25 * gone);

    // And close in, less of the sky.
    float near   = outline(inAt);
    float closed = 0.62 * exp(-max(near, 0.0) / (0.28 * size + 0.004));

    vec3 sun   = inSun * treeShadow(inCameraRelative, inNormal.xyz, int(inNormal.w + 0.5));
    vec3 whole = max(sun + inRest, vec3(1e-5));
    vec3 left  = sun * (1.0 - shaded) * (1.0 - 0.45 * closed) + inRest * (1.0 - closed);
    outColor   = vec4(mix(vec3(1.0), left / whole, inShade.w), 1.0);
}
