// What grows and lies on the ground close to you: grass, reeds, flowers, ferns, stones, driftwood.
// Nothing about it is stored. The land is divided into tiles, and instance i of a tile always has
// the same place, size and colour, worked out here from the tile's numbers alone; the maps of the
// land say whether it can be there at all. The CPU only chooses which tiles to draw and how many
// instances of each (StarshipSimulator::GroundCover).
//
// For vertex shaders. Define UNIFORM_SET as 1 and include frame.glsl, habitat.glsl, landscape.glsl,
// no_pixels.glsl, noise.glsl and clouds.glsl first.

// Must match StarshipSimulator::gpu::CoverUniforms.
layout(std140, set = UNIFORM_SET, binding = 3) uniform Cover
{
    vec4 tile;     // x: metres round the axis, y: metres along the profile, z: instances per tile
                   // in this draw, w: the draw's first tile in the buffer
    vec4 thin;     // x: instances in a full tile, y: full out to here (m), z: how fast they thin
                   // out beyond (a power of the distance), w: none beyond here (m)
    vec4 variant;  // x: which mesh this draw has, y: how many meshes share the tile's instances,
                   // z: what grows (KIND_*), w: how densely, 0..1
    vec4 wind;     // xy: which way it blows (round, along), z: m/s, w: spare
    vec4 extra;    // x: segments of a blade of grass, y: 1 where the lakes drawn by hand have a
                   // gravel path round them; z, w: spare
}
coverDraw;

layout(set = 0, binding = 0) uniform sampler2D heightMap;
layout(set = 0, binding = 1) uniform sampler2D profileMap;  // z, radius, inward normal (z, r)
layout(set = 0, binding = 2) uniform sampler2D coverMap;    // woods, wetness, near a town
layout(set = 0, binding = 3) uniform sampler2D shoreMap;    // distance to the nearest shore
layout(set = 0, binding = 4) uniform sampler2D arcMap;      // profile arc length u by z
layout(set = 0, binding = 5) uniform sampler2D cloudMap;

// Must match StarshipSimulator::GroundCover's tiles: how far round the axis its corner lies from
// the camera (m at the floor), its number round, its number along, and the bits of the 4 x 4
// squares of it where nothing may be (streets are looked up in the towns' maps instead).
layout(std430, set = 0, binding = 7) readonly buffer CoverTiles
{
    vec4 data[];
}
coverTiles;

#define TOWN_SET 0
#define TOWN_ATLAS_BINDING 6
#define TOWN_RECORDS_BINDING 8
#include "town_ground.glsl"

// Must match StarshipSimulator::CoverKind.
const int KIND_GRASS     = 0;
const int KIND_FLOWERS   = 1;
const int KIND_REEDS     = 2;
const int KIND_SEDGE     = 3;
const int KIND_FERNS     = 4;
const int KIND_GRAVEL    = 5;
const int KIND_COBBLES   = 6;
const int KIND_BOULDERS  = 7;
const int KIND_DRIFTWOOD = 8;
const int KIND_LITTER    = 9;

// Three random numbers in [0, 1) for an instance (Jarzynski and Olano's pcg3d): the same for the
// same tile and instance on every machine.
vec3 coverRandom(uvec3 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return vec3(v >> 8u) / 16777216.0;
}

// One instance: which it is and where in its tile.
struct CoverSeed
{
    vec4  tile;
    uvec3 key;   // for coverRandom: add to key.z for more numbers
    float rank;  // 0 .. 1: instances with a higher rank are the first to go with distance
    vec2  at;    // where in the tile, 0 .. 1
};

CoverSeed coverSeed(int instance)
{
    int perTile = int(coverDraw.tile.z + 0.5);
    int number  = instance % perTile;
    int index   = number * int(coverDraw.variant.y + 0.5) + int(coverDraw.variant.x + 0.5);
    CoverSeed seed;
    seed.tile = coverTiles.data[int(coverDraw.tile.w + 0.5) + instance / perTile];
    seed.key  = uvec3(uint(seed.tile.y), uint(seed.tile.z),
                      uint(index) * 16u + uint(coverDraw.variant.z) * 7000003u);
    seed.rank = (float(index) + 0.5) / coverDraw.thin.x;
    // The R2 sequence: any first part of it is spread evenly over the tile, so a tile thins out
    // without gaps. Each mesh has its own, from a random start in each tile, and a jitter by the
    // spacing the first so many of them have hides how regular it is.
    vec3 shift  = coverRandom(uvec3(seed.key.xy, 9001u + 64u * uint(coverDraw.variant.z) +
                                                     uint(coverDraw.variant.x + 0.5)));
    vec3 jitter = coverRandom(seed.key + uvec3(0u, 0u, 15u)) - 0.5;
    seed.at     = fract(shift.xy + float(number) * vec2(0.7548776662, 0.5698402910) +
                        jitter.xy * 1.1 / sqrt(float(number) + 1.0));
    return seed;
}

// The ground at an instance's foot.
struct CoverSpot
{
    vec3  relative;  // from the camera
    vec3  p;         // in the habitat
    vec3  up;        // toward the axis
    vec3  round;     // the way the angle grows
    vec3  along;     // the way the profile runs, level with the ground's plan
    vec3  normal;    // of the ground
    vec2  uv;        // metres round and along, as landscape.frag has it
    vec2  cell;      // on the terrain's grid
    float height;    // above the datum (m)
    float depth;     // below the water's surface (m), negative above it
    float shore;     // to the nearest shore (m), negative in the water
    vec4  cover;     // the land-cover map
    float distance;  // from the camera (m)
    bool  barred;    // a railway or a yard: nothing may be here
};

float heightTexel(ivec2 cell)
{
    ivec2 size = textureSize(heightMap, 0);
    cell.x     = ((cell.x % size.x) + size.x) % size.x;
    cell.y     = clamp(cell.y, 0, size.y - 1);
    return decodeHeight(texelFetch(heightMap, cell, 0).r);
}

// at: where in the tile (0 .. 1); nudge: metres round and along from there.
CoverSpot coverSpot(vec4 tile, vec2 at, vec2 nudge)
{
    float cellRound = landscape.heights.w * landscape.grid.w;  // metres
    float cellAlong = landscape.grid.z;
    vec2  within    = at * coverDraw.tile.xy + nudge;
    CoverSpot spot;
    spot.uv   = tile.yz * coverDraw.tile.xy + within;
    spot.cell = spot.uv / vec2(cellRound, cellAlong);

    // The height exactly as the terrain's triangles have it (split as TerrainGrid::heightAt is),
    // so nothing floats or sinks, and the ground's slope from the same four corners.
    vec2  corner = floor(spot.cell);
    vec2  f      = spot.cell - corner;
    ivec2 c      = ivec2(corner);
    float h00    = heightTexel(c);
    float h10    = heightTexel(c + ivec2(1, 0));
    float h01    = heightTexel(c + ivec2(0, 1));
    float h11    = heightTexel(c + ivec2(1, 1));
    spot.height  = f.x + f.y <= 1.0 ? h00 + (h10 - h00) * f.x + (h01 - h00) * f.y
                                    : h11 + (h01 - h11) * (1.0 - f.x) + (h10 - h11) * (1.0 - f.y);
    vec2 slope   = vec2(mix(h10 - h00, h11 - h01, f.y) / cellRound,
                        mix(h01 - h00, h11 - h10, f.x) / cellAlong);

    vec4 profile = textureLod(profileMap, profileUv(spot.cell.y), 0.0);
    spot.depth   = waterLevel(profile) - spot.height;

    // Placed from the camera outward in small numbers: positions from the axis would be a
    // millimetre out, and a blade of grass is four across.
    vec3  eye     = frame.cameraPosition.xyz;
    vec3  eyeUp   = localUp(eye);
    vec3  eyeRound = vec3(eyeUp.y, -eyeUp.x, 0.0);
    float angle   = (tile.x + within.x) / landscape.heights.w;
    float r       = profile.y - spot.height;
    float halfSin = sin(0.5 * angle);
    spot.relative = eyeRound * (r * sin(angle)) +
                    eyeUp * ((length(eye.xy) - r) + 2.0 * r * halfSin * halfSin) +
                    vec3(0.0, 0.0, profile.x - eye.z);
    spot.p        = eye + spot.relative;
    spot.up       = eyeUp * cos(angle) - eyeRound * sin(angle);
    spot.round    = eyeRound * cos(angle) + eyeUp * sin(angle);
    spot.along    = vec3(0.0, 0.0, 1.0);
    vec3 profileAlong = normalize(vec3(0.0, 0.0, -profile.w) - spot.up * profile.z);
    spot.normal   = normalize(cross(profileAlong + spot.up * slope.y, spot.round + spot.up * slope.x));
    spot.normal *= dot(spot.normal, spot.up) < 0.0 ? -1.0 : 1.0;
    spot.distance = length(spot.relative);

    vec2 map   = heightUv(spot.cell);
    spot.cover = textureLod(coverMap, map, 0.0);
    spot.shore = textureLod(shoreMap, map, 0.0).r * SHORE_REACH;

    ivec2 square = ivec2(clamp(within / coverDraw.tile.xy, 0.0, 0.999) * 4.0);
    int   bits   = int(tile.w + 0.5);
    spot.barred  = ((bits >> (square.y * 4 + square.x)) & 1) != 0;
    return spot;
}

// How many of the instances there are at this distance, as a share of a full tile.
float coverShare(float distance)
{
    float near = pow(min(coverDraw.thin.y / max(distance, 0.01), 1.0), coverDraw.thin.z);
    return near * coverDraw.variant.w;
}

// Instances do not pop in and out: they shrink away as their rank comes up, 1 to 0.
float coverPresence(float rank, float distance)
{
    float share = coverShare(distance);
    return smoothstep(0.0, 0.22 * share, share - rank) *
           (1.0 - smoothstep(0.72 * coverDraw.thin.w, coverDraw.thin.w, distance));
}

// Metres a pixel covers at a distance.
float pixelSize(float distance)
{
    float tangent = 1.0 / length(vec3(frame.viewProjection[0].y, frame.viewProjection[1].y,
                                      frame.viewProjection[2].y));
    return 2.0 * tangent * distance * frame.viewport.w;
}

// A half-width (m) kept from getting so thin on screen that it would crawl and break into dashes.
// `pixels`: the least it may be.
float notTooThin(float halfWidth, float distance, float pixels)
{
    return halfWidth > 1e-6 ? max(halfWidth, pixels * pixelSize(distance)) : 0.0;
}

// ---- What the ground is like --------------------------------------------------------------------

// Lakes drawn in the habitat's file have a gravel path round them (coverDraw.extra.y) and a stony
// beach; landscape.frag paints both, and these say the same.

// How far inside the stony beach a point is (m), negative on the turf behind it.
float beachEdge(vec2 uv, float shore)
{
    float wander = valueNoise(uv / 9.0) + 0.5 * valueNoise(uv / 2.3);
    float width  = mix(0.9, 5.2, smoothstep(0.35, 1.15, wander));
    return width - shore + 0.8 * (valueNoise(uv / 0.45) - 0.5);
}

// How far outside the gravel path's edge a point is (m), negative on it.
float pathEdge(vec2 uv, float shore)
{
    float ragged = 0.35 * (valueNoise(uv / 0.8) - 0.5) + 0.22 * (valueNoise(uv / 0.23) - 0.5);
    return abs(shore - SHORE_PATH) + ragged - SHORE_PATH_HALF_WIDTH;
}

// Streets, squares and gardens at a spot: as townGround (town_ground.glsl).
vec4 coverTown(CoverSpot spot)
{
    if (spot.cover.b <= 0.0)
    {
        return vec4(4.0, 0.0, 0.0, 0.0);
    }
    float theta = spot.uv.x / landscape.heights.w;
    return townGround(spot.p.z, theta, spot.uv.y, vec3(0.0), vec3(0.0));
}

// ---- Wind ---------------------------------------------------------------------------------------

// How far over the wind pushes what stands at a spot, -0.3 .. 1.6 or so: gusts tens of metres
// across that travel with the wind, with smaller ones on their backs, and each plant's own sway.
float gust(vec2 uv, float phase)
{
    float speed = coverDraw.wind.z;
    vec2  back  = coverDraw.wind.xy * speed * frame.time.x;
    float broad = valueNoise((uv - back * 1.15) / 17.0);
    float small = valueNoise((uv - back * 0.85) / 4.1);
    float push  = smoothstep(0.25, 0.9, broad) * (0.55 + 0.7 * small);
    float sway  = sin(frame.time.x * (2.1 + 1.7 * fract(phase * 7.31)) + phase * 6.2832);
    return (0.18 + push) * (1.0 + 0.22 * sway) + 0.07 * sway;
}

vec3 windDirection(CoverSpot spot)
{
    return spot.round * coverDraw.wind.x + spot.along * coverDraw.wind.y;
}

// ---- Light, once for each instance ----------------------------------------------------------------

struct CoverLight
{
    vec3 sun;         // the strongest beam's light on a surface facing it, past hills and clouds
    vec4 towardSun;   // w: which beam it is
    vec3 fill;        // light from any other beams, falling on the ground here
    vec3 transmittance;
    vec3 inscatter;
};

CoverLight coverLight(CoverSpot spot)
{
    CoverLight light;
    light.sun       = vec3(0.0);
    light.towardSun = vec4(spot.up, 0.0);
    light.fill      = vec3(0.0);
    for (int i = 0; i < beamCount(); ++i)
    {
        vec3 toward = beamDirection(spot.p, i);
        vec3 beam   = beamLight(spot.p, toward, i);
        if (beam.g <= 0.0)
        {
            continue;
        }
        beam *= terrainShadow(heightMap, profileMap, arcMap, spot.p + spot.up * 0.1, toward, 0.7) *
                cloudShade(cloudMap, spot.p, toward);
        if (beam.g > light.sun.g)
        {
            light.fill += light.sun * max(dot(spot.normal, light.towardSun.xyz), 0.0);
            light.sun       = beam;
            light.towardSun = vec4(toward, float(i));
        }
        else
        {
            light.fill += beam * max(dot(spot.normal, toward), 0.0);
        }
    }
    Haze haze           = aerialPerspective(frame.cameraPosition.xyz, spot.p);
    light.transmittance = haze.transmittance;
    light.inscatter     = haze.inscatter;
    return light;
}

// A vertex that draws nothing.
const vec4 NOWHERE = vec4(0.0, 0.0, -1.0, 0.0);
