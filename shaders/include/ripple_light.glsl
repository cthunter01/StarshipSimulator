// Sunlight focused by the ripples on the water playing over what lies below it: a net of bright
// lines that slides and closes and opens. For the bed (landscape.frag) and the stones on it
// (stone.frag), which must have the same net, so it follows from the place in the habitat alone.
// Include frame.glsl, habitat.glsl and noise.glsl first.

// How much stronger (or weaker) direct light is at p, `depth` metres under water. pixel: metres.
float rippleLight(vec3 p, float depth, float pixel)
{
    // Too shallow and the waves have no room to focus it; too deep and the net blurs away.
    float focus = smoothstep(0.03, 0.40, depth) * exp(-0.62 * max(depth - 0.4, 0.0)) *
                  (1.0 - smoothstep(0.035, 0.10, pixel));
    if (focus <= 0.01)
    {
        return 1.0;
    }
    float t    = frame.time.x;
    vec2  at   = vec2(atan(p.y, p.x) * habitat.shape.x, p.z);
    vec3  bend = evenGradient(at / 0.83 + vec2(0.17, -0.11) * t);
    vec2  net  = (at + 0.16 * bend.yz) / 0.34;
    vec2  cell = floor(net);
    vec2  f    = net - cell;
    float d1   = 9.0;
    float d2   = 9.0;
    for (int k = 0; k < 9; ++k)
    {
        vec2  g    = vec2(float(k % 3), float(k / 3)) - 1.0;
        float r    = cellValue(ivec2(cell + g));
        float turn = 6.2832 * r + (0.8 + 0.9 * fract(r * 17.0)) * t;
        float d    = length(g + 0.5 + 0.34 * vec2(cos(turn), sin(turn * 0.83 + 2.0)) - f);
        d2         = min(d2, max(d, d1));
        d1         = min(d1, d);
    }
    // Lines where two cells meet, sharp in the shallows and wide lower down, brighter here than there.
    float wide = 0.055 + 0.10 * clamp(depth, 0.0, 1.5);
    float line = wide / (d2 - d1 + wide);
    line       = line * line * (0.35 + 1.1 * evenNoise(at / 0.9 - vec2(0.09, 0.21) * t));
    return 1.0 + focus * (1.55 * line - 0.34);
}
