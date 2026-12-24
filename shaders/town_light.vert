#version 450

// The lamps and lit windows of the towns at night, as points of light: what shows of them from
// across the habitat, where a window is less than a pixel. Six vertices each, from a storage
// buffer. A point is never smaller than a pixel or so (it would twinkle as one moves), and it dims
// more slowly than it should with distance, as lights at night do to the eye.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"

// Must match StarshipSimulator::NightLight.
struct Light
{
    vec4 place;   // where, and how bright
    vec4 colour;  // rgb, and how dark it has to be before it is switched on
    vec4 facing;  // the way a window looks (0: a lamp), and its size (m)
};
layout(std430, set = 0, binding = 0) readonly buffer Lights { Light lights[]; };

layout(location = 0) out vec3 outColor;
layout(location = 1) out vec2 outCorner;

const float SMALLEST = 1.35;  // pixels, from the middle to the edge
const float LARGEST  = 7.0;

void main()
{
    Light light  = lights[gl_VertexIndex / 6];
    int   corner = gl_VertexIndex % 6;
    vec2  offset = vec2(corner == 1 || corner == 2 || corner == 4 ? 1.0 : -1.0,
                        corner == 2 || corner == 4 || corner == 5 ? 1.0 : -1.0);
    outCorner = offset;
    outColor  = vec3(0.0);
    vec3  p   = light.place.xyz - frame.cameraPosition.xyz;
    float d   = max(length(p), 1.0);
    vec3  dir = p / d;
    // How far the lights are on (lightsOn() in lit.glsl).
    float dark = 1.0 - smoothstep(0.04, 0.3, habitat.atmosphere.w);
    float on   = smoothstep(light.colour.w, light.colour.w + 0.06, dark);
    vec4  clip = frame.viewProjection * vec4(p - dir * 0.6, 1.0);  // just in front of its lantern
    if (on <= 0.0 || clip.w <= 0.0)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);  // out of sight
        return;
    }
    // Pixels to a metre at that distance.
    float focal = length(vec3(frame.viewProjection[0][1], frame.viewProjection[1][1], frame.viewProjection[2][1])) *
                  0.5 * frame.viewport.y;
    float scale = focal / d;
    bool  window = dot(light.facing.xyz, light.facing.xyz) > 0.5;
    float shown  = 1.0;
    if (window)
    {
        // From the side a window is a sliver, and from behind nothing. Near by, the walls' own
        // shader shows it as it is.
        float toward = dot(light.facing.xyz, -dir);
        shown = smoothstep(0.02, 0.5, toward) * (1.0 - smoothstep(2.0, 4.5, scale * 1.2));
    }
    if (shown <= 0.0)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    float size   = clamp(light.facing.w * scale * 1.6, SMALLEST, LARGEST);
    float bright = light.place.w * pow(300.0 / max(d, 60.0), 1.15) * (SMALLEST * SMALLEST) / (size * size);
    // Seen far off through zoom optics it is nearer, for all the eye can tell.
    bright *= pow(max(focal / 1158.0 * (1080.0 / frame.viewport.y), 0.2), 1.0);
    clip.xy += offset * size * 2.0 * frame.viewport.zw * clip.w;
    gl_Position = clip;
    vec3 water  = exp(-(extinction() * densityPath(frame.cameraPosition.xyz, light.place.xyz, 6) +
                       vec3(WATER_HAZE.g * mistPath(frame.cameraPosition.xyz, light.place.xyz, 6))));
    outColor    = light.colour.rgb * water * (0.55 * bright * on * shown);
}
