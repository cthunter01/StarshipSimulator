// Colour helpers. All lighting is in linear RGB; encoding happens once, in tonemap.frag.

// A photographic response: middle grey (0.18) stays where it is, with a little more contrast around
// it than the eye sees in the scene, a soft toe and a long shoulder that never clips. Applied per
// channel to slightly mixed channels, so strong colours pale as they get bright, as they do on film,
// instead of turning neon.
vec3 toneMapFilm(vec3 color)
{
    const float CONTRAST = 1.32;
    const float MIX      = 0.055;  // how much each channel hears of the others
    const float GREY     = 0.18;
    color = max(color, vec3(0.0));
    vec3 mixed = mix(color, vec3(dot(color, vec3(0.3, 0.5, 0.2))), MIX * 2.0);
    vec3 x     = pow(mixed / GREY, vec3(CONTRAST));
    vec3 y     = x / (x + vec3((1.0 - GREY) / GREY));
    // The curve tops out at 1 only for infinite light: let white be about six stops over grey.
    y *= 1.012;
    float grey = dot(y, vec3(0.3, 0.5, 0.2));
    return clamp(mix(vec3(grey), y, 1.0 / (1.0 - MIX)), 0.0, 1.0);
}

vec3 linearToSrgb(vec3 linear)
{
    vec3 low  = linear * 12.92;
    vec3 high = 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055;
    return mix(low, high, step(vec3(0.0031308), linear));
}

vec3 srgbToLinear(vec3 srgb)
{
    vec3 low  = srgb / 12.92;
    vec3 high = pow((srgb + 0.055) / 1.055, vec3(2.4));
    return mix(low, high, step(vec3(0.04045), srgb));
}
