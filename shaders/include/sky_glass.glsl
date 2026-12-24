// The bright ends of a cylinder whose glass scatters light. The panes hold a thin layer of aerogel:
// it lets the sun's image through and scatters some of its light, the blue most of all, so by day
// the ends are a sky; as the mirrors swing away the beam crosses the layer more and more obliquely
// and what is left turns gold and rose; by night there is nothing to scatter and the stars show.
// habitat.air.y: how much of this there is (0: plain glass). Include habitat.glsl first.

const float SUN_DISC_RADIUS = 0.0047;  // radians: what the mirrors' image of the Sun subtends

// How much of what lies outside the glass the glowing layer hides.
float skyGlassOpacity()
{
    return habitat.air.y * max(smoothstep(0.0, 0.22, habitat.atmosphere.w), 0.94 * afterglow());
}

// Radiance of the scattering glass where a line of sight along `view` meets it at `at`.
vec3 skyGlass(vec3 at, vec3 view)
{
    float day    = habitat.atmosphere.w;
    float radius = clamp(length(at.xy) / habitat.shape.x, 0.0, 1.0);
    // Paler toward the rim, where it is seen through the most air, like a sky above a horizon.
    vec3  high   = vec3(0.24, 0.43, 0.80);
    vec3  low    = vec3(0.80, 0.92, 1.02);
    float rim    = smoothstep(0.35, 1.02, radius);
    vec3  sky    = mix(high, low, rim * rim);
    // Late light: gold low down, rose and then violet above it.
    float dusk   = 1.0 - smoothstep(0.10, 0.85, day);
    vec3  lateLow  = vec3(1.25, 0.60, 0.24);
    vec3  lateHigh = vec3(0.30, 0.27, 0.46);
    sky = mix(sky, mix(lateHigh, lateLow, rim), dusk * 0.85);
    // Around the sun's image the layer scatters forward: a wide white glow with a bright heart.
    vec3 halo = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        float intensity = habitat.beams[i].w;
        if (intensity <= 0.0 || habitat.beams[i].z * at.z <= 0.0)
        {
            continue;
        }
        float c     = clamp(dot(view, beamDirection(frame.cameraPosition.xyz, i)), -1.0, 1.0);
        float angle = acos(c);
        vec3  tint  = habitat.sunColor.rgb / max(habitat.sunColor.g, 1e-3);
        halo += tint * intensity * (0.75 * exp(-angle / 0.34) + 2.4 * exp(-angle / 0.055));
    }
    // After sunset: deep blue overhead, paler low down, with a last trace of rose at the rim.
    vec3 blue = mix(vec3(0.014, 0.032, 0.088), vec3(0.052, 0.074, 0.122), rim) +
                vec3(0.046, 0.016, 0.010) * smoothstep(0.75, 1.0, radius) * smoothstep(0.55, 1.0, afterglow());
    return (sky * (0.55 + 0.45 * day) * smoothstep(0.0, 0.18, day) + halo) * habitat.air.y + blue * afterglow();
}

// The sun's own disc, seen through the glass; blur widens it (radians), keeping its light.
vec3 sunDisc(vec3 from, vec3 at, vec3 view, float blur)
{
    vec3 light = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        if (habitat.beams[i].w <= 0.0 || habitat.beams[i].z * at.z <= 0.0)
        {
            continue;
        }
        float angle = length(view - beamDirection(from, i));
        float size  = SUN_DISC_RADIUS + blur;
        float disc  = 1.0 - smoothstep(size - blur, size + blur, angle);
        light += habitat.sunColor.rgb * habitat.beams[i].w * disc * 60.0 *
                 (SUN_DISC_RADIUS * SUN_DISC_RADIUS) / (size * size);
    }
    return light * habitat.air.y;
}
