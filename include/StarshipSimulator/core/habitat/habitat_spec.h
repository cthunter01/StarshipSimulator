#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/units.h"

namespace StarshipSimulator
{

/// The kinds of spinning habitat the simulator can build. They share one spec (HabitatSpec); the
/// fields a kind does not use are ignored and not written to its file.
enum class HabitatKind : std::uint8_t
{
    ONEILL_CYLINDER,   // land strips along the axis alternating with window strips (Island Three)
    KALPANA_CYLINDER,  // a short cylinder without windows, lit through its glass end caps
    STANFORD_TORUS,    // a tube around a wheel, with windows on the tube's hub-facing side
    BERNAL_SPHERE,     // a sphere with a band of land around its equator and windows at the poles
    BISHOP_RING,       // an open-topped ring whose walls hold the air in (M10)
};

/// Where the daylight comes in, which follows from the kind of habitat.
enum class DaylightKind : std::uint8_t
{
    MIRROR_STRIPS,    // a hinged mirror outside each window strip (O'Neill cylinder)
    END_CAPS,         // mirrors outside the transparent end caps (Kalpana One)
    POLAR_WINDOWS,    // mirrors outside the windows at the poles (Bernal sphere)
    OVERHEAD_MIRROR,  // a mirror over the hub, louvres over the ceiling windows (Stanford torus)
    OPEN_SKY,         // the Sun itself (open rings)
};

enum class EndcapShape : std::uint8_t
{
    FLAT,          // a flat end wall (vertical under spin gravity)
    HEMISPHERE,    // a dome beyond the end of the cylinder: a bowl that curves up overhead
    CONICAL_RAMP,  // mountains built inside the end: walkable slopes up toward the axis
};

struct EndcapSpec
{
    EndcapShape shape                 = EndcapShape::FLAT;
    double      rampSlopeDeg          = 25.0;  // conical ramp: slope of the lower part
    double      rampTopRadiusFraction = 0.5;   // radius (fraction of R) where the lower part ends
    double      upperSlopeDeg         = 35.0;  // slope from there up to the hub
    double      hubRadiusM            = 60.0;  // open hub around the axis
};

/// An endcap of the given shape with default ramp parameters.
[[nodiscard]] constexpr EndcapSpec makeEndcap(EndcapShape shape)
{
    EndcapSpec endcap;
    endcap.shape = shape;
    return endcap;
}

/// The mirrors that bring the sunlight in. Their opening angle sets how much light gets in: on an
/// O'Neill cylinder it is the hinged mirrors' angle to the hull (45 = noon, 90 = sunset); the other
/// kinds turn their mirrors or louvres the same way, so one angle runs the day in every habitat.
struct MirrorSpec
{
    double openingAngleDeg = 60.0;
    double reflectivity    = 0.9;
    // A cylinder lit through its glass ends: how strong the light through the -Z end is beside the
    // +Z end's. 1 lights both alike; less leaves the +Z end the one sun, and the shadows one way.
    double farEndShare = 1.0;
    // The highest such a sun image stands above the glass's rim, seen from the rim opposite.
    double highestSunDeg = 40.0;
    // How strongly the glass of such an end scatters sunlight: 0 is plain glass onto the stars, 1
    // glows like a sky by day, reddens as the light goes and clears at night.
    double skyGlass = 0.0;
};

/// Island Three comes as a counter-rotating pair: their spins cancel, so the pair can be turned to
/// keep facing the Sun without fighting gyroscopic torque. The partner flies alongside, its axis
/// parallel to ours (both point at the Sun), offset along the ecliptic. O'Neill cylinders only.
struct PartnerSpec
{
    bool   enabled     = true;
    double separationM = 80000.0;  // axis to axis; the mirrors of both must clear each other
};

struct AtmosphereSpec
{
    double surfacePressurePa = units::kStandardAtmosphere;
    double temperatureK      = 293.0;
    // How much the dust and damp in the air scatter, per km at the floor. Very clean by default; a
    // clear day in the country is about 0.03.
    double aerosolPerKm = 0.003;
};

/// A stroke of a shape drawn on the land's plan (x across the band, y along it, metres from the
/// shape's own centre): a capsule whose half-width goes from r0 at one end to r1 at the other.
struct PlanStroke
{
    double x0 = 0.0;
    double y0 = 0.0;
    double r0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    double r1 = 0.0;
};

/// A point on the land's plan that a route passes through.
struct PlanStop
{
    double acrossM = 0.0;
    double alongM  = 0.0;
};

/// A lake with a shape of its own, for a habitat file that wants landmarks one can tell apart from
/// across the habitat: strokes of water run together, less strokes of island. A band of land with
/// any of these has no lakes placed by chance.
struct LakeSpec
{
    int                     band    = 0;    // which band of land it lies on (a cylinder's valley)
    double                  alongM  = 0.0;  // where its centre lies on the band
    double                  acrossM = 0.0;
    std::vector<PlanStroke> water;
    std::vector<PlanStroke> islands;
};

/// A hill put in a chosen place: an ellipse on the plan, rising smoothly to its height.
struct HillSpec
{
    int    band        = 0;
    double alongM      = 0.0;
    double acrossM     = 0.0;
    double halfAlongM  = 300.0;
    double halfAcrossM = 300.0;
    double heightM     = 40.0;
};

/// A tree planted by hand, where a view wants one.
struct TreeSite
{
    int         band    = 0;
    double      alongM  = 0.0;
    double      acrossM = 0.0;
    TreeSpecies species = TreeSpecies::BROADLEAF;
    double      heightM = 16.0;
    double      turnDeg = 0.0;  // which way round it stands
};

/// Ground kept free of trees other than those planted by hand, to leave a view open.
struct GladeSpec
{
    int    band    = 0;
    double alongM  = 0.0;
    double acrossM = 0.0;
    double radiusM = 20.0;
};

struct TerrainSpec
{
    std::uint64_t seed            = 1975;
    double        hillHeightM     = 40.0;   // rolling hills on the floor
    double        mountainHeightM = 120.0;  // extra relief off the floor (endcaps, slopes)
    double        featureSizeM    = 800.0;  // typical hill spacing
    double        riverWidthM     = 40.0;   // a meandering river along each band; 0 for none
    int           lakesPerValley  = 2;      // shallow lakes on the river's course, per band
    double        lakeRadiusM     = 300.0;  // typical lake half-width across the band
    double        forestCover     = 0.35;   // share of the floor under woods
    // What a file can add by hand, on a cylinder's land.
    double                 lakeDepthM  = 1.1;    // the deepest water, far from any shore
    double                 floodplainM = 220.0;  // how far the level meadows by the water reach
    double                 rimHeightM  = 0.0;    // ranges of mountains along the glass; 0: none
    double                 rimWidthM   = 900.0;  // how far in from it they reach
    std::vector<LakeSpec>  lakes;
    std::vector<HillSpec>  hills;
    std::vector<TreeSite>  trees;
    std::vector<GladeSpec> glades;
};

/// A town put in a chosen place, its main street along `headingDeg` (0 along the band toward plan
/// +y, 90 across it toward plan +x).
struct TownSite
{
    int    band        = 0;
    double alongM      = 0.0;
    double acrossM     = 0.0;
    double headingDeg  = 0.0;
    double halfLengthM = 160.0;  // along the main street
    double halfWidthM  = 90.0;
    // Where its boats lie: a spot by the water it has a lane down to, with a jetty and a boathouse.
    std::optional<PlanStop> landing;
};

/// A railway on a band of land: the points its line passes through, in order, as (across, along) on
/// the band. The line closes on itself: once round the axis where the land runs round it, or in a
/// ring down one side of a valley and back up the other.
struct RailwaySpec
{
    int                   band = 0;
    std::vector<PlanStop> route;
    double                trainPassesAtS = -1.0;  // a train is at `showAlongM` this long after the
    double                showAlongM     = 0.0;   // visit starts (negative: whenever it is due)
    // Which side, for a ring that comes by there twice. (The braces let a spec leave it out.)
    std::optional<double> showAcrossM{};  // NOLINT(readability-redundant-member-init)
    int                   carsPerTrain = 1;
    // The sharpest curve it is laid with: corners drawn tighter are eased to this radius. A little
    // mountain line makes do with 45 m, slowly.
    double tightestCurveM = 120.0;
};

/// Towns and farms: villages of houses along the rivers, farmsteads out in the fields.
struct SettlementSpec
{
    int    townsPerValley = 4;      // per band of land
    double townRadiusM    = 260.0;  // typical half-length of a town along its main street
    int    farmsPerValley = 14;     // per band of land
    // Towns in chosen places; the rest of townsPerValley are placed by chance, clear of them.
    std::vector<TownSite> towns;
};

/// A Stanford torus: a tube (minor radius a) bent into a wheel. The floor is the outer half of the
/// tube, HabitatSpec::radiusM from the axis at its lowest point; the ceiling is the half facing the
/// hub, with the windows.
struct TorusSpec
{
    double tubeRadiusM        = 65.0;  // the 130 m tube
    double hubRadiusM         = 65.0;  // the 130 m hub
    int    spokes             = 6;
    double spokeRadiusM       = 7.5;    // 15 m spokes
    double landHalfAngleDeg   = 30.0;   // the floor is land where the tube slopes less than this
    double ceilingWindowShare = 0.333;  // share of the tube's circumference that is window
    int    sections           = 6;      // alternating farmland and towns around the ring (0: mixed)
    double shieldM            = 1.7;    // the non-rotating regolith shield (almanac only)
};

/// A Bernal sphere: land in a band around the equator, windows at the poles.
struct SphereSpec
{
    double landLatitudeDeg   = 35.0;  // the band of land reaches this far north and south
    double windowLatitudeDeg = 55.0;  // beyond this the caps around the poles are glass
};

/// An open-topped ring (M10): no roof, the air held down by spin gravity between two walls. With a
/// ring's width in HabitatSpec::lengthM.
struct RingSpec
{
    double wallHeightM = 200000.0;
    double sunTiltDeg  = 0.0;  // a Banks orbital leans on its star so that the spin is the day
};

/// One spinning habitat, whatever its kind. Coordinates: spin axis +Z, the sun toward +Z, the
/// middle of the habitat at z = 0; "up" is toward the axis everywhere.
struct HabitatSpec
{
    HabitatKind    kind            = HabitatKind::ONEILL_CYLINDER;
    double         radiusM         = 4000.0;   // spin axis to the floor (a torus: its lowest point)
    double         lengthM         = 32000.0;  // cylinders: the length; a ring: its width
    double         surfaceGravityG = 1.0;      // spin gravity on the floor, in standard g
    int            stripPairs      = 3;    // O'Neill: land + window pairs around the circumference
    double         windowFraction  = 0.5;  // O'Neill: share of the circumference that is window
    EndcapSpec     sunwardEndcap   = makeEndcap(EndcapShape::HEMISPHERE);  // O'Neill
    EndcapSpec     antisunwardEndcap = makeEndcap(EndcapShape::CONICAL_RAMP);
    TorusSpec      torus;
    SphereSpec     sphere;
    RingSpec       ring;
    MirrorSpec     mirrors;
    PartnerSpec    partner;  // O'Neill
    AtmosphereSpec atmosphere;
    TerrainSpec    terrain;
    SettlementSpec settlements;
    // At most one to a band; the bands without have a plain straight line.
    std::vector<RailwaySpec> railways;
    double                   populationDensityPerKm2 = 5000.0;  // of land
};

/// Problems that make a spec unbuildable, as human-readable messages (empty when valid).
[[nodiscard]] std::vector<std::string> validate(const HabitatSpec& spec);

/// Whether the simulator can build a world of this kind yet (every kind can be read and written).
[[nodiscard]] bool habitatKindBuilt(HabitatKind kind);

/// Smallest axis-to-axis distance at which two such cylinders' mirrors cannot touch, however they
/// are turned: each mirror reaches out at most a cylinder length beyond the hull.
[[nodiscard]] double minimumPartnerSeparation(const HabitatSpec& spec);

/// Axial depth of an endcap inside the cylinder section (0 for flat and hemisphere endcaps).
[[nodiscard]] double endcapDepthInside(const EndcapSpec& endcap, double radiusM);

[[nodiscard]] const char* endcapShapeName(EndcapShape shape);

[[nodiscard]] const char*                habitatKindKey(HabitatKind kind);   // "stanford_torus"
[[nodiscard]] const char*                habitatKindName(HabitatKind kind);  // "Stanford torus"
[[nodiscard]] std::optional<HabitatKind> habitatKindFromKey(std::string_view key);
[[nodiscard]] std::vector<HabitatKind>   allHabitatKinds();
[[nodiscard]] DaylightKind               daylightKindFor(HabitatKind kind);

/// Whether the habitat's spin axis points at the Sun (to catch its light along the axis). Kalpana
/// One's points out of the plane of the solar system instead, to the ecliptic's north pole, so the
/// Sun shines on it from the side and lights its end caps all the time; so does a Stanford torus's,
/// which never has to be turned to follow the Sun: a mirror over its hub, turned once a year, sends
/// the light down the axis.
[[nodiscard]] bool axisPointsAtSun(HabitatKind kind);

/// The habitat with the fields its kind fixes filled in: a Kalpana cylinder's ends are flat glass,
/// and only an O'Neill cylinder has a partner.
[[nodiscard]] HabitatSpec normalizedForKind(const HabitatSpec& spec);

/// The railway drawn on a band of land, if there is one.
[[nodiscard]] const RailwaySpec* railwayOn(const HabitatSpec& spec, int band);

/// How many bands of land the habitat has (the O'Neill cylinder's valleys; one elsewhere).
[[nodiscard]] int bandCount(const HabitatSpec& spec);

/// How far above the floor the air goes before it meets the far side, the ceiling or the top of the
/// walls: room for clouds, birds and flight.
[[nodiscard]] double headroomM(const HabitatSpec& spec);

/// Which of a torus's sections a place at angle theta round the axis lies in: section k is centred
/// on the angle k * 2 pi / sections, and the even ones are towns, the odd ones farmland. -1 when
/// the torus is not divided into sections.
[[nodiscard]] int torusSectionAt(const TorusSpec& torus, double theta);

/// Whether a torus keeps towns (true) or farms (false) out of the section at angle theta; always
/// false when it has no sections.
[[nodiscard]] bool torusKeepsOut(const TorusSpec& torus, double theta, bool towns);

}  // namespace StarshipSimulator
