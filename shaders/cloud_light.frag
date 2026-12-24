#version 450

// How much cloud the sunlight has come through to reach each part of the deck: one slice of a
// volume wrapped round the habitat, at one height in the deck. The clouds are lit from it, and the
// shade below them comes out of its lowest slice.
//   r: optical depth toward the brightest beam (of two suns, the one beyond +z)
//   g: the same toward the sun beyond -z, where there are two
#define UNIFORM_SET 3
#include "frame.glsl"
#include "habitat.glsl"
#include "cloud_field.glsl"

layout(set = 2, binding = 0) uniform sampler2D cloudMap;
layout(set = 2, binding = 1) uniform sampler3D cloudNoise;

// Must match StarshipSimulator::CloudPass's VolumeUniforms.
layout(std140, set = 3, binding = 2) uniform Volume
{
    vec4 slice;  // x: the slice's height in the deck, yz: 1 / the volume's size round and along
}
volume;

layout(location = 0) out vec4 outColor;

const int STEPS = 12;

float depthToward(vec3 p, vec3 towardSun)
{
    // To the deck's top, inward along the beam.
    float a    = dot(towardSun.xy, towardSun.xy);
    float b    = dot(p.xy, towardSun.xy);
    float c    = dot(p.xy, p.xy) - (habitat.cloud.x * habitat.cloud.x);
    float disc = (b * b) - (a * c);
    float most = 4.0 * deckDepth();
    float path = a > 1e-8 && disc > 0.0 && b < 0.0 ? min((-b - sqrt(disc)) / a, most) : most;
    float sum  = 0.0;
    float last = 0.0;
    for (int i = 0; i < STEPS; ++i)
    {
        // Short steps first: what is close by matters most to how a cloud is shaded.
        float to     = path * pow(float(i + 1) / float(STEPS), 1.5);
        vec3  q      = p + (towardSun * 0.5 * (last + to));
        float height = deckHeight(q);
        CloudColumn column = cloudColumn(cloudMap, q, 1.0);
        float body   = cloudBody(column, height);
        if (body > -lumpReach() && height < 1.0)
        {
            float lump;
            float fray;
            float inside = cloudLumps(cloudNoise, lumpCoords(column.uv, height), body, height, 1.0,
                                      lump, fray);
            sum += cloudDensity(inside, height, cloudBase(column, lump), fray) * (to - last);
        }
        last = to;
    }
    return sum * cloudExtinction();
}

void main()
{
    // The volume is laid out as the clouds were before the wind moved them, so it only changes as
    // fast as the light does.
    vec2  uv     = gl_FragCoord.xy * volume.slice.yz;
    float along  = habitat.strips.w - habitat.strips.z;
    float angle  = (uv.x * 2.0 * PI) + habitat.season.w;
    float radius = habitat.cloud.y - (volume.slice.x * deckDepth());
    vec3  p      = vec3(radius * cos(angle), radius * sin(angle),
                        habitat.strips.z + mod((uv.y * along) + habitat.weather.w, along));
    vec2  depth  = vec2(0.0);
    if (pointImages())
    {
        depth.r = depthToward(p, beamDirection(p, 0));
        depth.g = beamCount() > 1 && habitat.beams[1].w > 0.0 ? depthToward(p, beamDirection(p, 1))
                                                              : depth.r;
    }
    else
    {
        // Whichever window's beam reaches here.
        int   brightest = 0;
        float most      = -1.0;
        for (int i = 0; i < beamCount(); ++i)
        {
            float reach = beamAperture(p, beamDirection(p, i), i);
            if (reach > most)
            {
                most      = reach;
                brightest = i;
            }
        }
        depth = vec2(depthToward(p, beamDirection(p, brightest)));
    }
    outColor = vec4(depth, 0.0, 1.0);
}
