#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/astro/ephemeris.h"
#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/TerrainLod.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/quality_level.h"

// C++ mirrors of the std140 uniform blocks in shaders/include/*.glsl. Only vec4 and mat4 members
// (and arrays of them), so C++ and GLSL layouts agree without padding rules. Keep both sides in
// sync.
namespace StarshipSimulator::gpu
{

/// Per-frame camera data (shaders/include/frame.glsl, block "Frame").
struct alignas(16) FrameUniforms
{
    Mat4f viewProjection{1.0F};  // projection * rotation-only view; positions are camera-relative
    Mat4f inverseViewProjection{1.0F};  // for reconstructing view rays from NDC
    Vec4f cameraPosition{0.0F};         // xyz: camera in the habitat frame, w: near plane (m)
    Vec4f viewport{0.0F};               // xy: size in pixels, zw: 1 / size
    Vec4f time{0.0F};  // x: seconds for animation (ripples, leaves), wraps every hour; y: the time
                       // of day here, for the clocks (seconds); z: QualityLevel, 0 to 2; w: how far
                       // the wind has carried the gusts (m)
};
static_assert(sizeof(FrameUniforms) == 176);
static_assert(offsetof(FrameUniforms, cameraPosition) == 128);

inline constexpr std::size_t kMaxSunBeams = 6;

/// The habitat's shape, lighting and air (shaders/include/habitat.glsl, block "Habitat").
struct alignas(16) HabitatUniforms
{
    Vec4f shape{0.0F};   // x: hull radius, y: floor z min, z: floor z max, w: window half-angle
    Vec4f strips{0.0F};  // x: strip angle, y: strip count, z: habitat z min, w: habitat z max
    std::array<Vec4f, kMaxSunBeams> beams{};  // xyz: toward the sun image (window i), w: intensity
    Vec4f                           sunColor{0.0F};  // rgb: full sunlight (linear, scene units)
    Vec4f ambientUp{0.0F};                           // rgb: light from the sunlit far side overhead
    Vec4f ambientDown{0.0F};                         // rgb: light bounced up from the ground
    Vec4f atmosphere{
        0.0F};           // x: density falloff k (1/m^2), y: pressure / 1 atm, z: haze, w: daylight
    Vec4f mirror{0.0F};  // x: opening angle, y: mirror length, z: half width, w: hinge z
    Vec4f sun{0.0F};     // xyz: direction to the Sun, w: its angular radius (rad)
    // x: radius of the cloud deck's top (nearest the axis), y: its base, z: cover, w: how much
    // light the deck lets through
    Vec4f cloud{0.0F};
    // x: rain, y: mist, z: how wet the ground is, w: how far the clouds have drifted along the
    // axis (m; they also turn, see cloudTurn)
    Vec4f weather{0.0F};
    // x: fresh green, y: autumn gold, z: spring blossom, w: how far the clouds have turned (rad)
    Vec4f season{1.0F, 0.0F, 0.0F, 0.0F};
    // x: 1 when the sun images are points (beams' xyz is where), 0 when they are directions (the
    // mirrors of an O'Neill cylinder); y: how many images there are; z: the radius of the glass's
    // rim, where the mirrors outside it are hinged (point images only); w: the hull's radius when
    // it is a sphere, whose walls let light in only through its polar windows, else 0
    Vec4f light{0.0F};
    // x: 1 when the land runs round the axis (its patterns must wrap), y: the round's length (m),
    // z: how far the cloud deck fades in from the ends of the land (m)
    Vec4f band{0.0F};
    // x: what the dust and damp in the air scatter, per metre at the floor; y: how strongly the
    // glass ends scatter light (MirrorSpec::skyGlass); z: 1 where lakes are drawn by hand, with a
    // path round them; w: spare
    Vec4f air{3.0e-6F, 0.0F, 0.0F, 0.0F};
    // The cloud deck (see cloud_field.glsl). x: metres from a cloud's outline per unit of the
    // cloud map, y, z: how often the lumps' noise repeats round the habitat and along it, w: how
    // much light a metre of cloud takes out
    Vec4f deck{0.0F};
};
static_assert(sizeof(HabitatUniforms) == 16 * (2 + kMaxSunBeams + 13));

/// Uniform slot 2 of the cloud and rain passes: see shaders/include/cloud_uniforms.glsl.
struct alignas(16) CloudUniforms
{
    // Where the passing shower is, before the clouds' drift. x: turn round the axis (rad), y: z
    // (m), z: how wide it is (m; 0: none), w: how hard it rains at the camera, 0..1
    Vec4f shower{0.0F};
    // For the light volume, one slice at a time (CloudPass). x: the slice's height in the deck,
    // y, z: 1 / the volume's size round and along
    Vec4f slice{0.0F};
};
static_assert(sizeof(CloudUniforms) == 32);
static_assert(offsetof(HabitatUniforms, sunColor) == 16 * (2 + kMaxSunBeams));

/// The starry sky (shaders/include/sky.glsl, block "Sky").
struct alignas(16) SkyUniforms
{
    Mat4f habitatFromInertial{1.0F};  // rotates fixed (EQJ) directions into the spinning habitat
    Vec4f params{1.0F, 0.0F, 0.0F, 0.0F};  // x: star brightness, y: Milky Way brightness
};
static_assert(sizeof(SkyUniforms) == 80);

/// Earth or the Moon, drawn as a lit sphere (shaders/body.vert and body.frag, block "Body").
struct alignas(16) BodyUniforms
{
    Vec4f direction{0.0F, 0.0F, 1.0F, 0.0F};  // xyz: toward the body (habitat frame), w: radius
                                              // (angular, radians)
    Vec4f towardSun{0.0F, 0.0F, 1.0F, 0.0F};  // xyz: from the body toward the Sun (habitat frame)
    Vec4f sunlight{0.0F};  // rgb: sunlight falling on the body (scene units), a: albedo scale
    Vec4f params{0.0F};    // x: 1 = has an atmosphere, y: night lights, z: ambient (earthshine)
    Mat4f bodyFromHabitat{1.0F};  // habitat directions -> body-fixed (x: prime meridian, z: north)
};
static_assert(sizeof(BodyUniforms) == 128);

inline constexpr std::size_t kMaxPlanets = 8;

/// The planets as points of light (shaders/planets.vert, block "Planets"): GpuStar pairs.
struct alignas(16) PlanetUniforms
{
    std::array<Vec4f, 2 * kMaxPlanets> stars{};      // per planet: direction + size, colour
    Vec4f                              count{0.0F};  // x: number of planets
};
static_assert(sizeof(PlanetUniforms) == 16 * ((2 * kMaxPlanets) + 1));

/// Where a habitat's exterior (mirrors, hull) is drawn (shaders/mirror.vert, block "Placement").
struct alignas(16) PlacementUniforms
{
    Mat4f model{1.0F};  // habitat frame -> camera-relative
};
static_assert(sizeof(PlacementUniforms) == 64);

inline constexpr std::size_t kMaxTerrainLevels = 12;

/// The level-of-detail terrain (shaders/include/landscape.glsl, block "Landscape").
struct alignas(16) LandscapeUniforms
{
    // x: columns, y: rows (along the profile), z: metres per row, w: 2 pi / columns
    Vec4f grid{0.0F};
    // x: height at texel value 0, y: at 1 (the UNORM range), z: water level, w: floor radius
    Vec4f heights{0.0F};
    // Per level: x: morph start (m), y: morph end, z: 1 / (end - start)
    std::array<Vec4f, kMaxTerrainLevels> morph{};
    // x: 0 = ground, 1 = water surface; for the water: y: the wind (m/s), z: which row of the
    // viaduct image to mirror (viaduct_image.h; -1: none), w: where its train is
    Vec4f mode{0.0F};
    Vec4f extent{0.0F};  // x, y: z range of the profile (for the arc-by-z table); z: 1 when the
                         // water lies at one radius, w (from the axis) below a floor that is not
                         // level (a sphere), else 0
};
static_assert(sizeof(LandscapeUniforms) == 16 * (4 + kMaxTerrainLevels));

inline constexpr std::size_t kShadowCascades = 4;

/// The sun's shadow maps (shaders/include/shadow.glsl, block "Shadow"): cascades that all lie on
/// one light plane (see shadow_cascades.h, whose makeShadowUniforms fills this in).
struct alignas(16) ShadowUniforms
{
    // Camera-relative position -> the light plane, measured from where the camera is on it (xy),
    // depth (z), all times w
    Mat4f lightFromCameraRelative{1.0F};
    // Per cascade: x: light plane -> texture coordinate scale (y runs down, so -x for it), y, z:
    // offset, w: a texel's size on the light plane
    std::array<Vec4f, kShadowCascades> cascades{};
    // x: 1 = in use, y: the window whose beam it is for, z, w: turn depths into metres apart
    Vec4f params{0.0F};
    // The light plane's axes and the light's way in the habitat frame. w: where the camera is on
    // the plane when the light is a point (else 0); of `forward`: 1 when it is a point, else 0
    Vec4f right{0.0F};
    Vec4f up{0.0F};
    Vec4f forward{0.0F};
    // The map of the hills' shade: x, y: its range of z (m), z: the radius it holds as 1, w: the
    // tangent of the Sun's angular radius, which softens the shadows
    Vec4f hills{0.0F};
};
static_assert(sizeof(ShadowUniforms) == 64 + (16 * (kShadowCascades + 5)));

/// How the trees are drawn (shaders/include/tree.glsl, block "Trees").
struct alignas(16) TreeUniforms
{
    static constexpr std::size_t kSpecies = 8;

    // x: metres away -> metres as seen through a 50 degree lens on 1080 lines, y: samples to a
    // pixel, z: how hard the wind blows, w: 1 = drawing the shadow map
    Vec4f view{1.0F, 4.0F, 1.0F, 0.0F};
    // x: where the distant trees have taken over from the near ones (seen metres), y: over how far
    Vec4f canopy{0.0F};
    // The crown as a solid: its middle's height, half height and radius (shares of the tree's
    // height), and whether it is a cone.
    std::array<Vec4f, kSpecies> crowns{};
};
static_assert(sizeof(TreeUniforms) == 16 * (2 + TreeUniforms::kSpecies));

/// Per-draw data for meshes (shaders/mesh.vert, block "Draw").
struct alignas(16) DrawUniforms
{
    Mat4f modelViewProjection{1.0F};  // model includes the camera-relative translation
    Mat4f model{1.0F};                // camera-relative model matrix
};
static_assert(sizeof(DrawUniforms) == 128);

/// Marker colours (shaders/marker.frag, block "Material").
struct alignas(16) MaterialUniforms
{
    Vec4f color{1.0F};     // linear RGB, a: unused
    Vec4f emission{0.0F};  // linear RGB added after lighting
};
static_assert(sizeof(MaterialUniforms) == 32);

/// One run of tiles for cover.comp to place grass, reeds, stones or the like on
/// (shaders/include/cover.glsl, block "Cover").
struct alignas(16) CoverUniforms
{
    // x: a tile's metres round the axis, y: along the profile, z: instances per tile looked at,
    // w: the first tile
    Vec4f tile{1.0F};
    // x: instances in a full tile, y: full out to here (m), z: the power of the distance by which
    // they thin out beyond, w: none beyond here (m)
    Vec4f thin{1.0F};
    // x: CoverKind, y: how many meshes share the instances, z: density 0..1, w: 1 with a gravel
    // path round the lakes
    Vec4f kind{0.0F, 1.0F, 1.0F, 0.0F};
    // x: the finest mesh to here (m), y: the next to there, z: the kind's first draw, w: its draw
    // of contact shadows, or 0
    Vec4f mesh{0.0F};
    // xy: the wind's direction (round, along), z: m/s, w: instances to look at in all
    Vec4f wind{1.0F, 0.0F, 0.0F, 0.0F};
};
static_assert(sizeof(CoverUniforms) == 80);

/// One draw of what covers the ground (shaders/include/cover_draw.glsl, block "CoverDraw").
struct alignas(16) CoverDrawUniforms
{
    // x: CoverKind, y: which of its meshes, z: segments of a blade of grass, w: none beyond (m)
    Vec4f what{0.0F};
};
static_assert(sizeof(CoverDrawUniforms) == 16);

/// Tonemapping (shaders/tonemap.frag, block "Tonemap").
struct alignas(16) TonemapUniforms
{
    Vec4f params{1.0F, 1.0F, 0.0F, 0.0F};  // x: exposure, y: 1 = encode sRGB, z: grade strength
};
static_assert(sizeof(TonemapUniforms) == 16);

/// How the eye adapts (shaders/adapt.frag, block "Eye").
struct alignas(16) EyeUniforms
{
    // x: the meter's reading (stops) that needs no correction, y: how much of the difference is
    // made up, z, w: at most this far down and up (stops)
    Vec4f params{0.0F};
    Vec4f pace{1.0F, 0.0F, 0.0F, 0.0F};  // x: how far to go this frame, y: the meter's top mipmap
};
static_assert(sizeof(EyeUniforms) == 32);

/// Builds the per-frame uniforms for a camera and a render target size in pixels; `localHour` is
/// what the habitat's clocks show, `gustDriftM` how far the wind has carried the gusts (gusts.h).
[[nodiscard]] FrameUniforms makeFrameUniforms(const Camera& camera, std::uint32_t width,
                                              std::uint32_t height, double animationSeconds = 0.0,
                                              double       localHour  = 0.0,
                                              QualityLevel quality    = QualityLevel::STANDARD,
                                              double       gustDriftM = 0.0);

/// Artistic lighting controls on top of the physical model.
struct LightingSettings
{
    double sunIntensity = 3.2;  // scene units for full sunlight on a surface facing it
    double ambient      = 1.0;  // scales light from the far side and ground
    double haze         = 1.0;  // scales aerial perspective
};

/// Where the clouds are and how far they have drifted, for the habitat uniforms.
struct CloudSettings
{
    double baseM         = 420.0;  // the deck, above the floor
    double topM          = 820.0;
    double driftM        = 0.0;     // how far they have blown along the axis
    double turnRad       = 0.0;     // and around the habitat
    double metresPerUnit = 1500.0;  // the cloud map's (CloudMap::metresPerUnit)
    // The passing shower: where it was before the drift, and how wide it is (0: none).
    double showerTheta   = 0.0;
    double showerZ       = 0.0;
    double showerRadiusM = 0.0;
};

/// How much of the passing shower is left in this weather, 0..1: it belongs to a wet, broken sky,
/// not to a dry one, nor to rain that falls everywhere.
[[nodiscard]] double showerStrength(const Weather& weather);

/// The passing shower for the cloud and rain passes; `rainHere` is how hard the shower rains on the
/// camera (see showerAt).
[[nodiscard]] CloudUniforms makeCloudUniforms(const Weather& weather, const CloudSettings& clouds,
                                              double rainHere);

/// How much of the mirrors' light reaches the ground on average under this much cloud (1 clear,
/// 0.25 under a solid deck): what dims the air's glow and the eye's adaptation. The beams
/// themselves are not dimmed: each cloud's own shadow does that where it falls (clouds.glsl).
[[nodiscard]] double cloudShade(double cloudCover);

/// Builds the habitat uniforms for a mirror opening angle (radians), in this weather.
[[nodiscard]] HabitatUniforms makeHabitatUniforms(const HabitatGeometry&  geometry,
                                                  double                  openingAngle,
                                                  const LightingSettings& lighting,
                                                  const Weather&          weather,
                                                  const CloudSettings&    clouds);

/// The sky seen from the habitat: habitatFromInertial rotates EQJ directions into the habitat frame
/// (see astro::habitatFromEqj).
[[nodiscard]] SkyUniforms makeSkyUniforms(const Mat3d& habitatFromInertial, double starBrightness,
                                          double milkyWayBrightness);

/// The terrain grid and its level-of-detail morph distances.
[[nodiscard]] LandscapeUniforms makeLandscapeUniforms(const TerrainGrid&               grid,
                                                      const std::vector<TerrainMorph>& morphs);

/// Earth or the Moon as seen from the habitat. Sunlight is in the same scene units as the light
/// in the habitat (LightingSettings::sunIntensity).
[[nodiscard]] BodyUniforms makeBodyUniforms(const astro::VisibleBody& body,
                                            const Mat3d&              habitatFromInertial,
                                            const LightingSettings&   lighting);

/// The planets as points: brightness from their magnitudes.
[[nodiscard]] PlanetUniforms makePlanetUniforms(const astro::SkyState& sky);

}  // namespace StarshipSimulator::gpu
