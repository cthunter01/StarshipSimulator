#version 450

// The window strips: glass panes in a structural lattice. Drawn twice with different blending:
// first multiplying what lies beyond (space, mirrors) by the air's and the glass's transmittance,
// then adding the light scattered by the habitat's air and the lattice itself.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "noise.glsl"
#include "sky_glass.glsl"

layout(location = 0) in vec3 inNormal;
layout(location = 1) in vec2 inUv;  // x: arc around the hull (m), y: z (m)
layout(location = 3) in vec3 inCameraRelative;

layout(std140, set = 3, binding = 2) uniform Glass
{
    vec4 mode;  // x: 0 = transmittance pass, 1 = emission pass
}
glass;

layout(location = 0) out vec4 outColor;

const float GLASS_TRANSMITTANCE = 0.92;

void main()
{
    vec3 p    = inCameraRelative + frame.cameraPosition.xyz;
    Haze haze = aerialPerspective(frame.cameraPosition.xyz, p);

    // 8 m panes in 10 cm frames, 40 cm ribs every 80 m.
    float frames = gridLines(inUv / 8.0, 0.0125);
    float ribs   = gridLines(inUv / 80.0, 0.005);
    float solid  = max(frames, ribs);
    float glow   = 0.0;
    float scatter  = 1.0;  // how much of its scattering layer a pane shows
    float pixel  = length(fwidth(p));
    if (habitat.air.y > 0.0 && torusTube())
    {
        // A torus's ceiling: hoops every sixteen metres and light rails between them.
        vec2 metres = abs(fract(inUv / vec2(16.0, 8.0) + 0.5) - 0.5) * vec2(16.0, 8.0);
        vec2 bars   = clamp((vec2(0.16, 0.05) + 0.5 * pixel - metres) / max(pixel, 1e-3), 0.0, 1.0) *
                    min(vec2(1.0), 2.0 * vec2(0.16, 0.05) / max(pixel, 1e-3));
        solid       = max(bars.x, bars.y);
        glow        = skyCeilingOpacity(abs(dot(normalize(inCameraRelative), normalize(inNormal))));
        scatter     = glow / max(skyGlassOpacity(), 1e-3);
    }
    else if (habitat.air.y > 0.0 && !pointImages())
    {
        // A window along the hull: girders down its length and hoops round it carry the ribs.
        // In a small cylinder they are closer together, and slighter.
        float wide = habitat.shape.w * habitat.shape.x * 2.0 / 8.0;
        vec2  BAYS = vec2(wide, min(800.0, 1.6 * wide));
        vec2  HALF = min(vec2(2.2, 3.0), 0.02 * BAYS);  // girders and hoops (m)
        vec2  metres = abs(fract(inUv / BAYS + 0.5) - 0.5) * BAYS;
        vec2  bars   = clamp((HALF + 0.5 * pixel - metres) / max(pixel, 1e-3), 0.0, 1.0) *
                    min(vec2(1.0), 2.0 * HALF / max(pixel, 1e-3));
        solid        = max(max(bars.x, bars.y), 0.7 * solid);
        // The panes clear round whoever comes up to them, to look out at the mirrors and the stars.
        scatter        = smoothstep(90.0, 420.0, length(inCameraRelative) * max(4000.0 / habitat.shape.x, 1.0));
        glow         = skyGlassOpacity() * scatter;
    }
    else if (habitat.air.y > 0.0)
    {
        // An end wall, or a sphere's polar window: a wheel of 24 spokes and rings every eighth of the
        // way out carries the panes.
        float rim    = habitat.light.z;
        float radius = length(p.xy);
        vec2  wheel  = vec2(atan(p.y, p.x) / (2.0 * PI) * 24.0, radius / rim * 8.0);
        vec2  metres = abs(fract(wheel + 0.5) - 0.5) *
                      vec2(2.0 * PI * max(radius, 1.0) / 24.0, rim / 8.0);
        vec2  HALF   = vec2(1.6, 1.1) * clamp(rim / 2000.0, 0.22, 1.0);  // spokes and rings (m)
        vec2  bars   = clamp((HALF + 0.5 * pixel - metres) / max(pixel, 1e-3), 0.0, 1.0) *
                    min(vec2(1.0), 2.0 * HALF / max(pixel, 1e-3));
        solid        = max(max(bars.x, bars.y), 0.7 * frames);
        // These too clear round whoever comes right up to them.
        scatter      = smoothstep(0.02, 0.09, length(inCameraRelative) / rim);
        glow         = skyGlassOpacity() * scatter;
    }

    if (glass.mode.x < 0.5)
    {
        outColor = vec4(haze.transmittance * (GLASS_TRANSMITTANCE * (1.0 - solid) * (1.0 - glow)), 1.0);
    }
    else
    {
        vec3 n     = normalize(inNormal);
        vec3 metal = vec3(0.30) * (sunlight(p, n) + ambientLight(p, n));
        vec3 light = metal * solid;
        if (habitat.air.y > 0.0)
        {
            vec3  view = normalize(inCameraRelative);
            float blur = 0.7 * length(fwidth(view));
            light += (1.0 - 0.8 * solid) *
                     (skyGlass(p, view) + sunDisc(frame.cameraPosition.xyz, p, view, blur)) * scatter;
        }
        outColor = vec4(haze.inscatter + light * haze.transmittance, 1.0);
    }
}
