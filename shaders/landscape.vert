#version 450

// The terrain (or, in water mode, the water surface at its level) as square patches of one grid mesh, placed and scaled per instance by the
// level-of-detail quadtree (CDLOD). Vertices take their height from the height map and slide onto
// the next coarser grid as they near the edge of their level's distance band, so nothing pops.
#define UNIFORM_SET 1
#include "frame.glsl"
#include "habitat.glsl"
#include "landscape.glsl"
#include "no_pixels.glsl"
#include "noise.glsl"
#include "rock.glsl"

layout(location = 0) in vec2 inGrid;  // 0..quads on each side

layout(set = 0, binding = 0) uniform sampler2D heightMap;
layout(set = 0, binding = 1) uniform sampler2D profileMap;  // z, radius, inward normal (z, r)

// Must match StarshipSimulator::TerrainPatch as uploaded by GpuLandscape: column, row, level (less
// than 0: quads halved so many times), and for those the distance they have morphed by (m).
layout(std430, set = 0, binding = 2) readonly buffer Patches
{
    vec4 data[];
}
patches;

layout(location = 0) out vec2 outCell;
layout(location = 1) out vec3 outCameraRelative;

vec3 groundPosition(vec2 cell)
{
    vec4  profile = textureLod(profileMap, profileUv(cell.y), 0.0);
    float h       = landscape.mode.x > 0.5 ? waterLevel(profile)  // the water surface
                                           : decodeHeight(textureLod(heightMap, heightUv(cell), 0.0).r);
    float theta   = cell.x * landscape.grid.w;
    float r       = profile.y - h;
    return vec3(r * cos(theta), r * sin(theta), profile.x);
}

// Bare rock close by is pushed out into the ledges it is painted with (never the water's surface).
vec3 rockStandsOut(vec2 cell, vec3 at, float away)
{
    if (landscape.mode.x > 0.5 || away > ROCK_SHAPED_M || at.z < habitat.shape.y || at.z > habitat.shape.z)
    {
        return vec3(0.0);
    }
    vec2 slope = vec2(decodeHeight(textureLod(heightMap, heightUv(cell + vec2(1.0, 0.0)), 0.0).r) -
                          decodeHeight(textureLod(heightMap, heightUv(cell - vec2(1.0, 0.0)), 0.0).r),
                      decodeHeight(textureLod(heightMap, heightUv(cell + vec2(0.0, 1.0)), 0.0).r) -
                          decodeHeight(textureLod(heightMap, heightUv(cell - vec2(0.0, 1.0)), 0.0).r)) /
                 (2.0 * vec2(landscape.grid.w * landscape.heights.w, landscape.grid.z));
    float steep = length(slope);
    if (steep < 0.5)
    {
        return vec3(0.0);
    }
    float bare = rockBare(steep, at);
    if (bare <= 0.0)
    {
        return vec3(0.0);
    }
    float h      = textureLod(profileMap, profileUv(cell.y), 0.0).y - length(at.xy);
    vec3  q      = vec3(cell * vec2(landscape.grid.w * landscape.heights.w, landscape.grid.z), h);
    vec2  out_   = -slope / steep * rockShape(q, steep).stands * bare * rockShaped(away);
    vec2  radial = normalize(at.xy);
    return vec3(vec2(-radial.y, radial.x) * out_.x, out_.y);
}

void main()
{
    vec4  tile    = patches.data[gl_InstanceIndex];
    float spacing = exp2(tile.z);  // cells per quad: less than one where rock is drawn finely
    vec4  morph   = tile.z < -0.5 ? vec4(0.65 * tile.w, tile.w, 1.0 / (0.35 * tile.w), 0.0)
                                  : landscape.morph[int(tile.z + 0.5)];

    vec2  cell = tile.xy + inGrid * spacing;
    float k    = clamp((distance(groundPosition(cell), frame.cameraPosition.xyz) - morph.x) * morph.z,
                       0.0, 1.0);
    // Odd vertices slide onto their even neighbours: at k = 1 this is the coarser level's grid.
    cell = tile.xy + (inGrid - mod(inGrid, 2.0) * k) * spacing;

    outCell           = cell;
    vec3 at           = groundPosition(cell);
    outCameraRelative = at - frame.cameraPosition.xyz;
    outCameraRelative += rockStandsOut(cell, at, length(outCameraRelative));
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
}
