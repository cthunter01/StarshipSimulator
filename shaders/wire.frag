#version 450

// Overhead wires, blended by how much of the pixel they cover (wire.vert).
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"

layout(location = 0) in vec3 inCameraRelative;
layout(location = 1) in float inAcross;
layout(location = 2) flat in uint inMaterial;
layout(location = 3) in float inRadius;
layout(location = 4) in float inFade;

layout(location = 0) out vec4 outColor;

const uint GALVANISED = 20u;  // transit_material::kGalvanised

void main()
{
    float covered = clamp(min(inAcross + 0.5, inRadius) - max(inAcross - 0.5, -inRadius), 0.0, 1.0) * inFade;
    if (covered <= 0.002)
    {
        discard;
    }
    vec3 p = inCameraRelative + frame.cameraPosition.xyz;
    // Lit all round; the grooved copper is nearly black against the sky, the masts are grey.
    vec3 albedo = inMaterial == GALVANISED ? vec3(0.17) : vec3(0.050, 0.046, 0.042);
    vec3 up     = localUp(p);
    vec3 light  = 0.5 * (ambientLight(p, up) + ambientLight(p, -up)) + 0.25 * sunlight(p, up);
    Haze haze   = aerialPerspective(frame.cameraPosition.xyz, p);
    outColor    = vec4((albedo * light * haze.transmittance + haze.inscatter) * covered, covered);
}
