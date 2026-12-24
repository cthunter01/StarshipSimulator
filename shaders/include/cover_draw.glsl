// For the vertex shaders of what covers the ground: the instance to draw, unpacked. Define
// UNIFORM_SET as 1 and include frame.glsl, habitat.glsl and cover_instance.glsl first.

// Must match StarshipSimulator::gpu::CoverDrawUniforms.
layout(std140, set = UNIFORM_SET, binding = 2) uniform CoverDraw
{
    vec4 what;  // x: KIND_*, y: which mesh (the kind's variant), z: segments of a blade of grass,
                // w: none beyond here (m)
}
coverDraw;

layout(std430, set = 0, binding = 0) readonly buffer CoverInstances { CoverInstance placed[]; };
layout(std430, set = 0, binding = 1) readonly buffer CoverLists { uint listed[]; };

struct CoverFoot
{
    vec3  relative;  // the foot, from the camera
    vec3  p;         // in the habitat
    vec3  up;
    vec3  round;     // the way the angle grows
    vec3  along;
    vec3  normal;    // the ground's
    vec3  ground;    // the ground's colour
    float distance;
    float size;      // m
    float presence;
    float push;      // of the wind
    float far;       // 0 its own colours .. 1 the ground's
    uvec2 who;
    vec3  sun;
    vec4  towardSun;  // w: which beam it is
    vec3  fill;
    vec3  transmittance;
    vec3  inscatter;
    vec4  own;
    vec4  more;
};

CoverFoot coverFoot(int instance)
{
    CoverInstance i = placed[listed[instance]];
    CoverFoot     foot;
    foot.relative      = i.foot.xyz;
    foot.size          = i.foot.w;
    foot.p             = frame.cameraPosition.xyz + i.foot.xyz;
    foot.up            = localUp(foot.p);
    foot.round         = vec3(foot.up.y, -foot.up.x, 0.0);
    foot.along         = vec3(0.0, 0.0, 1.0);
    foot.distance      = length(i.foot.xyz);
    foot.who           = i.who.xy;
    foot.normal        = unpackUnit(i.who.z);
    foot.ground        = unpackColor(i.who.w);
    vec4 sun           = unpackFour(i.light.xy);
    vec4 fill          = unpackFour(i.light.zw);
    vec4 through       = unpackFour(i.air.xy);
    vec4 added         = unpackFour(i.air.zw);
    foot.sun           = sun.rgb;
    foot.towardSun     = vec4(beamDirection(foot.p, int(sun.w + 0.5)), sun.w);
    foot.fill          = fill.rgb;
    foot.presence      = fill.w;
    foot.transmittance = through.rgb;
    foot.push          = through.w;
    foot.inscatter     = added.rgb;
    foot.far           = added.w;
    foot.own           = unpackFour(i.own.xy);
    foot.more          = unpackFour(i.own.zw);
    return foot;
}

// How far over it leans now: the gust that is passing, and its own sway in it.
float swayed(float push, float phase)
{
    float sway = sin(frame.time.x * (2.1 + 1.7 * fract(phase * 7.31)) + phase * 6.2832);
    return (0.18 + push) * (1.0 + 0.22 * sway) + 0.07 * sway;
}

// Which way the wind blows, round and along. Must match cover.comp's gusts (GpuGroundCover).
const vec2 WIND_WAY = vec2(0.45, 0.893);

// A half-width (m) kept from getting so thin on screen that it would crawl and break into dashes.
// `pixels`: the least it may be.
float notTooThin(float halfWidth, float distance, float pixels)
{
    return halfWidth > 1e-6 ? max(halfWidth, pixels * pixelSize(distance)) : 0.0;
}
