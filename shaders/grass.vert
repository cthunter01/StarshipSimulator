#version 450

// Grass, tuft by tuft: each instance is a handful of blades, bent by their own weight and by the
// gusts that cross the meadow. Which tufts there are, and what they are like, comes from cover.comp.
// No vertex buffers: a blade's vertices come from gl_VertexIndex.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "cover_instance.glsl"
#include "cover_draw.glsl"

layout(location = 0) out vec3 outNormal;
layout(location = 1) out vec3 outCameraRelative;
layout(location = 2) out vec3 outAlbedo;
layout(location = 3) out vec4 outLeaf;  // x: light kept out by what stands round it, y: how much
                                        // light comes through, z: gloss, w: 0 lit as a blade .. 1
                                        // as the ground it grows on
layout(location = 4) flat out vec3 outSun;
layout(location = 5) flat out vec4 outTowardSun;
layout(location = 6) flat out vec3 outFill;
layout(location = 7) flat out vec3 outTransmittance;
layout(location = 8) flat out vec3 outInscatter;
layout(location = 9) flat out vec3 outGround;  // the ground's normal

const vec3 STRAW = vec3(0.235, 0.190, 0.098);

void main()
{
    int   segments = int(coverDraw.what.z + 0.5);
    int   perBlade = 2 * segments + 1;
    int   blade    = gl_VertexIndex / perBlade;
    int   corner   = gl_VertexIndex % perBlade;
    float t        = float(corner / 2) / float(segments);
    float side     = corner == perBlade - 1 ? 0.0 : (corner % 2 == 0 ? -1.0 : 1.0);

    CoverFoot tuft    = coverFoot(gl_InstanceIndex);
    vec3      pick    = coverRandomOf(tuft.who, 0u);
    float     height  = tuft.size;
    float     trod    = tuft.own.x;  // by the feet that keep to the path's edge
    float     lush    = tuft.own.y;  // by the water
    float     dryness = tuft.own.z;
    float     middle  = tuft.own.w;  // a slow change over the meadow

    // Fine grass, broad lush blades, or a dry stalk left from last year.
    bool  stalk    = blade == 0 && pick.y < dryness && height > 0.12;
    bool  wide     = !stalk && fract(pick.z * 7.0 + float(blade) * 0.13) < mix(0.30, 0.65, max(lush, trod));
    vec3  tuftTint = wide ? vec3(0.84, 1.0, 0.82) * 0.94 : vec3(1.06, 1.02, 0.86);
    tuftTint *= mix(vec3(0.88, 0.94, 1.04), vec3(1.14, 1.05, 0.84), middle);

    // The blade.
    vec3  a     = coverRandomOf(uvec2(tuft.who.x + uint(blade) * 131u + 17u, tuft.who.y), 3u);
    vec3  b     = coverRandomOf(uvec2(tuft.who.x + uint(blade) * 131u + 17u, tuft.who.y), 4u);
    float angle = a.x * 2.0 * PI;
    float reach = sqrt(a.y) * mix(0.080, 0.125, pick.z);
    vec2  foot  = vec2(cos(angle), sin(angle)) * reach;
    float tall  = height * mix(0.5, 1.1, b.x) * (stalk ? mix(1.35, 1.9, b.z) : 1.0) * (wide ? 0.95 : 1.0);
    tall *= mix(0.45, 1.0, tuft.presence);

    // Its own lean (outward from the tuft's middle), and the wind's.
    float facing  = angle + (b.y - 0.5) * 2.2;
    vec2  lean    = vec2(cos(facing), sin(facing)) * mix(0.25, 1.15, a.z * a.z + 0.25 * b.z) *
                 mix(1.0, 1.5, trod) *
                 (stalk ? 0.25 : 1.0);
    vec2  push    = WIND_WAY * swayed(tuft.push, pick.x + 0.21 * a.z) * 0.62 *
                 smoothstep(0.03, 0.30, tall);
    lean += push;
    float bend    = min(length(lean), 1.9);
    vec2  way     = lean / max(bend, 1e-3);
    vec3  wayward = tuft.round * way.x + tuft.along * way.y;
    // A blade is an arc of even curvature: it keeps its length however far it bends.
    float start = 0.22 * bend;
    float curve = max(1.05 * bend, 0.02);
    float now   = start + curve * t;
    float out_  = tall * (cos(start) - cos(now)) / curve;
    float high  = tall * (sin(now) - sin(start)) / curve;
    vec3  tangent = wayward * sin(now) + tuft.up * cos(now);
    float twist   = (b.z - 0.5) * 1.8;
    vec3  across  = cross(tuft.up, wayward);
    across        = normalize(across * cos(twist) + wayward * sin(twist));

    // Never thinner than a good part of a pixel, or it would crawl; there are fewer of them there.
    // A stalk ends in its seeds.
    float width = (stalk ? (t > 0.7 ? 0.0026 : 0.0009) : (wide ? mix(0.0040, 0.0052, trod) : 0.0025)) *
                  mix(0.75, 1.3, a.y);
    width       = notTooThin(width, tuft.distance, 0.5) * tuft.presence;
    width *= stalk ? 1.0 : (1.0 - pow(t, 2.4)) * (0.72 + 0.28 * smoothstep(0.0, 0.25, t));

    vec3 onSlope = tuft.round * foot.x + tuft.along * foot.y;
    onSlope -= tuft.up * (dot(onSlope, tuft.normal) / max(dot(tuft.up, tuft.normal), 0.2) + 0.006);
    vec3 relative = tuft.relative + onSlope + wayward * out_ + tuft.up * high + across * (side * width);

    // Near, a blade has its own colour and shape; far off it is one of the strokes that the meadow
    // is painted with, and it goes over into that before it goes.
    vec3  ground = tuft.ground;
    float far    = tuft.far;
    vec3  albedo = ground * tuftTint * mix(0.78, 1.26, b.y);
    float dry    = stalk ? 0.70 : 0.70 * step(0.86, b.x) * smoothstep(0.35, 0.9, t);
    albedo       = mix(albedo, STRAW * (1.0 - 0.3 * habitat.weather.z) * mix(0.8, 1.15, a.z), dry);
    if (stalk)
    {
        albedo = mix(albedo, vec3(0.150, 0.092, 0.074), 0.55 * step(0.5, pick.z) * smoothstep(0.7, 0.8, t));
    }
    albedo *= mix(0.80, 1.16, t);
    albedo = mix(albedo, ground, far * 0.92);

    float above = high / max(height, 0.05);
    float open  = mix(0.33, 1.0, smoothstep(0.0, 0.80, above));

    outNormal         = normalize(cross(across, tangent) + across * side * 0.55);
    outCameraRelative = relative;
    outAlbedo         = albedo;
    outLeaf           = vec4(mix(open, 1.0, far), stalk ? 0.25 : 1.0, habitat.weather.z * (1.0 - far),
                             mix(0.42, 1.0, far));
    outSun            = tuft.sun;
    outTowardSun      = tuft.towardSun;
    outFill           = tuft.fill;
    outTransmittance  = tuft.transmittance;
    outInscatter      = tuft.inscatter;
    outGround         = tuft.normal;
    gl_Position       = frame.viewProjection * vec4(relative, 1.0);
}
