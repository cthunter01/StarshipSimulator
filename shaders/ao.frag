#version 450

// Ambient occlusion: how much of the sky each point sees past what stands round it, from the
// distances the solid pass left. Slices through the hemisphere are searched for their horizons
// (Jimenez and others, "Practical Real-Time Strategies for Accurate Indirect Occlusion", 2016),
// close by in small steps and out to a dozen metres in longer ones, so stones, feet and doorsteps
// sit on the ground, and trees and houses stand in it.
//
// Only the light from the sky and the land around is dimmed, so the result is weighed by how much
// of the light here is that, not the sun's own, and by how much of it comes through the haze.
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#define SHADOW_UNIFORM 2
#define SHADOW_SAMPLER 1
#include "shadow.glsl"
#include "ao.glsl"

layout(location = 1) in vec2 inUv;

layout(set = 2, binding = 0) uniform sampler2D distances;  // half size

layout(std140, set = 3, binding = 3) uniform Occlusion
{
    vec4 params;  // x: strength, y: reach (m), z, w: distances between which it fades out (m)
}
occlusion;

layout(location = 0) out vec4 outColor;

const float MOST_PX  = 110.0;  // the farthest a search goes across the (half-size) screen

// The distances were kept as 16-bit floats: neighbours can differ by this part of themselves and
// still be one flat surface. Next to a pixel's own width (some 1/600 of the distance) that is a
// good deal, and unless allowed for it draws rings on the ground close by.
const float GRAIN = 1.0 / 1024.0;

float distanceAt(vec2 uv) { return textureLod(distances, uv, 0.0).r; }

// The step in 1 / distance per pixel along one axis, given it at -4, -1, +1 and +4 pixels: over as
// long a way as the surface runs straight, to be rid of the grain.
float slopeAlong(vec4 inverse, float here)
{
    float grain  = 2.0 * GRAIN * here;
    float before = here - inverse.x;
    float after  = inverse.w - here;
    if (abs(after - before) < grain)
    {
        return (inverse.w - inverse.x) * 0.125;
    }
    float one  = steadyStep(inverse.y, here, inverse.z);
    float four = 0.25 * (abs(before) < abs(after) ? before : after);
    return abs(four - one) < grain ? four : one;
}

void main()
{
    vec2  size  = vec2(textureSize(distances, 0));
    vec2  pixel = 1.0 / size;
    float d     = distanceAt(inUv);
    outColor    = vec4(1.0);
    float fade  = 1.0 - smoothstep(occlusion.params.z, occlusion.params.w, d);
    if (d > AO_SKY || fade <= 0.0)
    {
        return;
    }
    vec3 ray = normalize(viewRay(inUv));
    vec3 p   = ray * d;

    // The surface's normal, from the neighbours on the sides where it carries on.
    vec2  px = vec2(pixel.x, 0.0);
    vec2  py = vec2(0.0, pixel.y);
    float di = 1.0 / d;
    float sx = slopeAlong(1.0 / vec4(distanceAt(inUv - 4.0 * px), distanceAt(inUv - px),
                                     distanceAt(inUv + px), distanceAt(inUv + 4.0 * px)), di);
    float sy = slopeAlong(1.0 / vec4(distanceAt(inUv - 4.0 * py), distanceAt(inUv - py),
                                     distanceAt(inUv + py), distanceAt(inUv + 4.0 * py)), di);
    vec3  dx = normalize(viewRay(inUv + px)) / max(di + sx, 1e-6) - p;
    vec3  dy = normalize(viewRay(inUv + py)) / max(di + sy, 1e-6) - p;
    vec3  n  = normalize(cross(dy, dx));  // uv.y runs down the screen
    vec3  v  = -ray;
    if (dot(n, v) < 0.0)
    {
        n = -n;
    }

    // Four by four pixels share the work: each takes its own slices and its own places along them,
    // and the blur that follows averages exactly those sixteen.
    ivec2 cell  = ivec2(gl_FragCoord.xy) & 3;
    float turn  = float(((cell.x ^ cell.y) << 2) | (cell.x & 3)) / 16.0 + 0.5 / 16.0;
    float along = float(((cell.y & 1) << 1 | (cell.x & 1)) ^ ((cell.x >> 1) * 3)) / 4.0 + 0.125;

    int   slices = highDetail() ? 4 : 2;
    int   steps  = highDetail() ? 10 : 6;
    float reach  = occlusion.params.y;
    float focal  = 0.5 * size.y * length(vec3(frame.viewProjection[0][1], frame.viewProjection[1][1],
                                              frame.viewProjection[2][1]));
    float across = min(reach * focal / d, MOST_PX);
    vec3  ex     = normalize(viewRay(vec2(1.0, 0.5)) - viewRay(vec2(0.0, 0.5)));
    vec3  ey     = normalize(viewRay(vec2(0.5, 0.0)) - viewRay(vec2(0.5, 1.0)));

    float visible = 0.0;
    for (int s = 0; s < slices; ++s)
    {
        float phi  = (float(s) + turn) * PI / float(slices);
        vec2  way  = vec2(cos(phi), sin(phi));
        vec3  dir  = way.x * ex + way.y * ey;
        vec3  flatDir = dir - v * dot(dir, v);
        vec3  axis    = normalize(cross(flatDir, v));
        vec3  nSlice  = n - axis * dot(n, axis);
        float nLength = max(length(nSlice), 1e-4);
        float cosN    = clamp(dot(nSlice, v) / nLength, 0.0, 1.0);
        float angleN  = sign(dot(flatDir, nSlice)) * acos(cosN);
        // Each side starts from the surface's own plane.
        float low0  = cos(angleN + 0.5 * PI);
        float low1  = cos(angleN - 0.5 * PI);
        vec2  horizon = vec2(low0, low1);
        for (int k = 0; k < steps; ++k)
        {
            float f      = (float(k) + along) / float(steps);
            float offset = max(across * f * f * f, float(k) + 1.0 + along);
            vec2  step   = vec2(way.x, -way.y) * offset * pixel;
            vec2  there  = vec2(distanceAt(inUv + step), distanceAt(inUv - step));
            vec3  a      = normalize(viewRay(inUv + step)) * there.x - p;
            vec3  b      = normalize(viewRay(inUv - step)) * there.y - p;
            vec2  far    = vec2(length(a), length(b));
            vec2  weight = clamp(1.0 - far / reach, 0.0, 1.0);
            vec2  high   = (vec2(dot(a, v), dot(b, v)) - GRAIN * d) / max(far, vec2(1e-4));
            horizon      = max(horizon, mix(vec2(low0, low1), high, weight));
        }
        float h0 = -acos(clamp(horizon.y, -1.0, 1.0));
        float h1 = acos(clamp(horizon.x, -1.0, 1.0));
        h0 = angleN + max(h0 - angleN, -0.5 * PI);
        h1 = angleN + min(h1 - angleN, 0.5 * PI);
        float arc = (cosN + 2.0 * h0 * sin(angleN) - cos(2.0 * h0 - angleN)) +
                    (cosN + 2.0 * h1 * sin(angleN) - cos(2.0 * h1 - angleN));
        visible += nLength * arc * 0.25;
    }
    visible = clamp(visible / float(slices), 0.0, 1.0);
    // What closes a corner in also reflects some light into it (the same paper's fit, for surfaces
    // that return 0.3), so no corner goes quite black.
    visible = max(visible, ((visible * 0.280 - 0.797) * visible + 1.517) * visible);

    // How much of the light here comes from all round.
    vec3  place   = p + frame.cameraPosition.xyz;
    vec3  ambient = ambientLight(place, n);
    vec3  direct  = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3 beam = beamLight(place, n, i);
        if (beam.g > 0.0)
        {
            direct += beam * treeShadow(p, n, i);
        }
    }
    float share   = ambient.g / max(ambient.g + direct.g, 1e-6);
    float through = aerialPerspective(frame.cameraPosition.xyz, place).transmittance.g;
    outColor = vec4(1.0 - (1.0 - visible) * occlusion.params.x * share * through * fade);
}
