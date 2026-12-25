// What grows and lies on the ground close to you: grass, reeds, flowers, ferns, stones, driftwood.
// Nothing about it is stored. The land is divided into tiles, and instance i of a tile always has
// the same place, size and colour, worked out here from the tile's numbers alone; the maps of the
// land say whether it can be there at all. The CPU only chooses which tiles to look at and how many
// instances of each (StarshipSimulator::GroundCover).
//
// For cover.comp, which places it all. Define UNIFORM_SET as 2 and include frame.glsl,
// habitat.glsl, landscape.glsl, no_pixels.glsl, noise.glsl, clouds.glsl, rock.glsl and
// cover_instance.glsl first.

// Must match StarshipSimulator::gpu::CoverUniforms.
layout(std140, set = UNIFORM_SET, binding = 3) uniform Cover
{
    vec4 tile;  // x: metres round the axis, y: metres along the profile, z: instances per tile
                // looked at, w: the first tile in the buffer
    vec4 thin;  // x: instances in a full tile, y: full out to here (m), z: how fast they thin out
                // beyond (a power of the distance), w: none beyond here (m)
    vec4 kind;  // x: KIND_*, y: how many meshes share the tile's instances, z: how densely, 0 .. 1,
                // w: 1 where the lakes drawn by hand have a gravel path round them
    vec4 mesh;  // x: the finest mesh to here (m), y: the next to there, z: the kind's first slot in
                // the draw arguments, w: its slot for contact shadows, or 0
    vec4 wind;  // xy: which way it blows (round, along), z: m/s, w: how many instances to look at
}
cover;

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
#include "shore_edge.glsl"

// One instance: which it is and where in its tile.
struct CoverSeed
{
    vec4  tile;
    uvec2 who;      // for coverRandomOf: add 1 .. 15 for more numbers
    int   variant;  // which of the kind's meshes it has
    float rank;     // 0 .. 1: instances with a higher rank are the first to go with distance
    vec2  at;       // where in the tile, 0 .. 1
};

CoverSeed coverSeed(uint instance)
{
    uint perTile  = uint(cover.tile.z + 0.5);
    uint index    = instance % perTile;
    uint variants = uint(cover.kind.y + 0.5);
    uint variant  = index % variants;
    uint number   = index / variants;
    uint kind     = uint(cover.kind.x + 0.5);
    CoverSeed seed;
    seed.tile    = coverTiles.data[uint(cover.tile.w + 0.5) + instance / perTile];
    seed.who     = uvec2(uint(seed.tile.y) | (uint(seed.tile.z) << 16u), index * 16u + kind * 7000003u);
    seed.variant = int(variant);
    seed.rank    = (float(index) + 0.5) / cover.thin.x;
    // The R2 sequence: any first part of it is spread evenly over the tile, so a tile thins out
    // without gaps. Each mesh has its own, from a random start in each tile, and a jitter by the
    // spacing the first so many of them have hides how regular it is.
    vec3 shift  = coverRandomOf(uvec2(seed.who.x, 0x9E370000u + 64u * kind + variant), 0u);
    vec3 jitter = coverRandomOf(seed.who, 15u) - 0.5;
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
    float strand;    // the same for its beach and path, which keep off high and steep ground
    vec4  cover;     // the land-cover map; a: 0 at a tree's foot
    float distance;  // from the camera (m)
    bool  barred;    // a railway, a yard or the face of a rock: nothing may be here
    float bed;       // from the edge of a railway's crushed stone (m), negative on it
};

const float TRACK_BED_M = 2.02;  // GroundCover::kTrackBedM

// How far from the edge of a railway's bed a place on a tile is. code: packTrack (ground_cover.h),
// the track's line; or, not below zero, which of the tile's squares nothing may be on.
float bedEdge(float code, vec2 within, vec2 size)
{
    if (code < -0.5)
    {
        float number = -code - 1.0;
        float turn   = floor(number / 4096.0);
        float offset = ((number - turn * 4096.0) * (2.0 / 4095.0) - 1.0) * (size.x + size.y);
        float angle  = turn * (2.0 * PI / 2048.0);
        return abs(dot(within - 0.5 * size, vec2(cos(angle), sin(angle))) - offset) - TRACK_BED_M;
    }
    ivec2 square = ivec2(clamp(within / size, 0.0, 0.999) * 4.0);
    return ((int(code + 0.5) >> (square.y * 4 + square.x)) & 1) != 0 ? -TRACK_BED_M : 1000.0;
}

float heightTexel(ivec2 cell)
{
    ivec2 size = textureSize(heightMap, 0);
    cell.x     = ((cell.x % size.x) + size.x) % size.x;
    cell.y     = clamp(cell.y, 0, size.y - 1);
    return decodeHeight(texelFetch(heightMap, cell, 0).r);
}

// at: where in the tile, 0 .. 1.
CoverSpot coverSpot(vec4 tile, vec2 at)
{
    float cellRound = landscape.heights.w * landscape.grid.w;  // metres
    float cellAlong = landscape.grid.z;
    vec2  within    = at * cover.tile.xy;
    CoverSpot spot;
    spot.uv   = tile.yz * cover.tile.xy + within;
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

    // The shore's stones lie low, and its path keeps off banks (shoreGround in land.glsl): there it
    // is as if the water were farther off.
    float steep = length(slope);
    spot.strand = spot.shore + ((steep > 0.47 && -spot.depth > 0.8) || -spot.depth > 3.3 ? 14.0 : 0.0);

    // On bare rock things grow on the ledges only, which stand out from the height field.
    bool  onFace = false;
    float bare   = steep > 0.5 ? rockBare(steep, spot.p) : 0.0;
    if (bare > 0.0 && spot.distance < ROCK_SHAPED_M)
    {
        vec3      q     = vec3(spot.uv, spot.height);
        RockBlock block = rockShape(q, slope);
        vec2      out_  = -slope / steep * block.stands * bare * rockShaped(spot.distance);
        spot.relative += spot.round * out_.x + spot.along * out_.y;
        spot.normal = normalize(mix(spot.normal, spot.up, bare * block.tread));
        onFace      = bare > 0.35 && block.tread < 0.55;
    }

    // The grass has a root here and there under the lowest stones (placeGrass; StarshipSimulator::
    // kRootsUnderBedM).
    spot.bed    = bedEdge(tile.w, within, cover.tile.xy);
    spot.barred = spot.bed < (cover.kind.x < 0.5 ? -0.34 : 0.0) || onFace;
    return spot;
}

// How many of the instances there are at this distance, as a share of a full tile.
float coverShare(float distance)
{
    float near = pow(min(cover.thin.y / max(distance, 0.01), 1.0), cover.thin.z);
    return near * cover.kind.z;
}

// Instances do not pop in and out: they shrink away as their rank comes up, 1 to 0.
float coverPresence(float rank, float distance)
{
    float share = coverShare(distance);
    return smoothstep(0.0, 0.22 * share, share - rank) *
           (1.0 - smoothstep(0.72 * cover.thin.w, cover.thin.w, distance));
}

// ---- What the ground is like --------------------------------------------------------------------

// Lakes drawn in the habitat's file have a gravel path round them (cover.kind.w) and a stony
// beach (insideBeach): landscape.frag paints both, by the same formulas (shore_edge.glsl).

// How far outside the gravel path's edge a point is (m), negative on it.
float pathEdge(vec2 uv, float shore)
{
    return abs(shore - SHORE_PATH) + pathRagged(uv) - SHORE_PATH_HALF_WIDTH;
}

// How near the foot of a tree: 1 at its trunk, 0 a few paces off (StarshipSimulator::stampTreeFeet).
float treeFoot(CoverSpot spot) { return 1.0 - spot.cover.a; }

// Streets, squares and gardens at a spot: as townGround (town_ground.glsl).
vec4 coverTown(CoverSpot spot)
{
    if (spot.cover.b <= 0.0)
    {
        return vec4(4.0, 0.0, 0.0, 0.0);
    }
    float theta = spot.uv.x / landscape.heights.w;
    vec4  town  = townGround(spot.p.z, theta, spot.uv.y, vec3(0.0), vec3(0.0));
    town.z *= gardenEnd(spot.shore);
    return town;
}

// ---- Wind ---------------------------------------------------------------------------------------

// How hard the wind pushes what stands at a spot, 0 .. 1.3 or so: gusts tens of metres across that
// travel with the wind, with smaller ones on their backs.
float gust(vec2 uv)
{
    vec2  back  = cover.wind.xy * frame.time.w;
    float broad = valueNoise((uv - back * 1.15) / 17.0);
    float small = valueNoise((uv - back * 0.85) / 4.1);
    return smoothstep(0.25, 0.9, broad) * (0.55 + 0.7 * small);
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
