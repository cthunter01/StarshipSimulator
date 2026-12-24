#version 450

// Rain, seen from inside it: thin streaks on a few cylinders round the camera, standing along the
// way the drops fall, so they converge overhead as falling rain does. In a spinning habitat it does
// not fall straight down: Coriolis carries a drop antispinward (see rainLean).
// It falls here when it rains everywhere, or while the passing shower is over the camera.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "noise.glsl"
#include "cloud_uniforms.glsl"

layout(location = 0) in vec2 inNdc;

layout(location = 0) out vec4 outColor;

const int   LAYERS    = 6;
const float DROP_M    = 0.0014;  // half a drop's width, much as the eye spreads it
const float STREAK_M  = 0.42;    // how far one falls while the eye looks
const float SPACING_M = 2.3;     // between drops down a column

// The drops on one cylinder: columns round it, drops spaced down each. `turn` is the way round
// (0..1), `down` metres along the fall, `pixel` a pixel's width at that distance (m).
float streaks(float turn, float down, float distance, float pixel, float amount, float seed)
{
    float acrossM = 0.06 + (0.05 * distance);
    float columns = max(floor(2.0 * PI * distance / acrossM), 3.0);
    float at      = turn * columns;
    float id      = mod(floor(at), columns);
    float middle  = 0.8 * (hash12(vec2(id, seed)) - 0.5);
    float across  = (fract(at) - 0.5 - middle) * acrossM;
    // A streak thinner than a pixel is drawn a pixel wide, and fainter by as much.
    float width = max(DROP_M, 0.6 * pixel);
    float core  = exp(-(across * across) / (width * width)) * min(1.0, 1.6 * DROP_M / width);
    if (core < 0.004)
    {
        return 0.0;
    }
    float along = ((down - (frame.time.x * DROP_MS)) / SPACING_M) + hash12(vec2(id, seed + 9.1));
    if (hash12(vec2(id + 0.5, seed + mod(floor(along), 64.0))) > amount)
    {
        return 0.0;
    }
    float part = fract(along) * SPACING_M / STREAK_M;
    return core * smoothstep(0.0, 0.2, part) * (1.0 - smoothstep(0.55, 1.0, part));
}

void main()
{
    float rain = max(habitat.weather.x, clouds.shower.w);
    if (rain <= 0.01)
    {
        discard;
    }
    vec4 far  = frame.inverseViewProjection * vec4(inNdc, 1.0, 1.0);
    vec3 view = normalize(far.xyz / far.w);
    vec3 eye  = frame.cameraPosition.xyz;

    // The frame the rain falls in: down (away from the axis), leaning antispinward, and two
    // directions across it.
    vec3  up       = localUp(eye);
    float radius   = max(length(eye.xy), 1.0);
    vec3  antispin = vec3(eye.y, -eye.x, 0.0) / radius;
    vec3  fall     = normalize(-up + (rainLean() * antispin));
    vec3  side     = normalize(cross(fall, vec3(0.0, 0.0, 1.0)));
    vec3  other    = cross(fall, side);

    // Under the deck only, and thinner right under it (the drops have not spread out yet).
    float depth = clamp((radius - habitat.cloud.y) / 150.0, 0.0, 1.0);
    if (depth <= 0.0)
    {
        discard;
    }

    vec3  seen   = vec3(dot(view, side), dot(view, other), dot(view, fall));
    float flat_  = max(length(seen.xy), 1e-3);
    float turn   = (atan(seen.y, seen.x) / (2.0 * PI)) + 0.5;
    float slope  = seen.z / flat_;
    float pixel  = length(fwidth(view)) * 0.7;
    float amount = 0.15 + (0.75 * smoothstep(0.02, 0.8, rain));
    float fromM  = dot(eye, fall);
    float alpha  = 0.0;
    float near   = -1.0;
    for (int layer = 0; layer < LAYERS; ++layer)
    {
        float distance = 1.9 * pow(1.75, float(layer));
        float drop     = streaks(turn, fromM + (slope * distance), distance, pixel * distance / flat_,
                                 amount, 17.0 * float(layer));
        if (drop > 0.004)
        {
            alpha = 1.0 - ((1.0 - alpha) * (1.0 - (0.36 * drop)));
            near  = near < 0.0 ? distance / flat_ : near;
        }
    }
    alpha *= depth * smoothstep(0.01, 0.2, rain);
    if (alpha < 0.004)
    {
        discard;
    }
    // A drop is a lens: it shows most of the bright world behind it, whatever it is in front of.
    vec3 color   = mistLight() * 1.35;
    vec4 clip    = frame.viewProjection * vec4(view * near, 1.0);
    gl_FragDepth = clip.z / clip.w;
    outColor     = vec4(color * alpha, alpha);
}
