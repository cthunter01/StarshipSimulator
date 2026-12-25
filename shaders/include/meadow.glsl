// What a meadow is made of, place by place: drifts of fine grass and of broad, of clover, of grass
// gone to seed and of last year's straw. cover.comp grows its tufts by it and landGround tints the
// painted land by it, so a drift near by goes on as a stain of the same colour where the tufts end.
// Include landscape.glsl, noise.glsl and terrain_colors.glsl first.

#include "ring_noise.glsl"

struct Meadow
{
    float fine;    // 1 thin grey-green grass on poor soil, 0 broad and lush
    float clover;  // low dark mats of it
    float seed;    // in ear: a brown and purple haze over the green
    float straw;   // last year's stalks still standing
};

// footprint: metres a pixel covers here (0 for an instance); drifts finer than that are averaged.
Meadow meadowAt(vec2 uv, float footprint)
{
    float close  = detail(footprint, 3.4);
    float ragged = close > 0.0 ? close * (ringNoise(uv, 2.3, 57) - 0.5) : 0.0;
    float torn   = detail(footprint, 0.9);
    torn         = torn > 0.0 ? torn * (ringNoise(uv, 0.62, 17) - 0.5) : 0.0;
    Meadow m;
    m.fine   = mix(0.5, smoothstep(0.36, 0.64, ringNoise(uv, 13.7, 3) + 0.30 * ragged + 0.10 * torn),
                   detail(footprint, 13.7));
    m.clover = mix(0.12, smoothstep(0.66, 0.76, ringNoise(uv, 4.9, 41) + 0.24 * ragged + 0.16 * torn),
                   detail(footprint, 0.9));  // seen from across the habitat it would look like mould
    m.seed   = mix(0.4, smoothstep(0.40, 0.78, ringNoise(uv, 9.1, 71) + 0.25 * ragged), detail(footprint, 9.1)) *
             (1.0 - 0.8 * m.clover);
    m.straw  = mix(0.35, smoothstep(0.48, 0.9, ringNoise(uv, 7.3, 19) + 0.12 * torn), detail(footprint, 7.3)) *
              (1.0 - m.clover);
    return m;
}

// The green of a place as those plants have it.
vec3 meadowColor(vec3 green, Meadow m)
{
    vec3 color = green * mix(vec3(0.88, 0.95, 0.84), vec3(1.16, 1.02, 1.26), m.fine);
    color      = mix(color, green * vec3(0.84, 0.91, 0.84), 0.80 * m.clover);
    color      = mix(color, vec3(0.168, 0.128, 0.080), 0.24 * m.seed);
    return mix(color, vec3(0.205, 0.175, 0.092), 0.20 * m.straw);
}
