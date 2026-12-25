#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/MeridianProfile.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/trees.h"

// Towns and farms. Villages of whitewashed houses with tiled roofs line the rivers, around a
// square with a fountain and a hall with a bell tower, like the settlements in the 1970s paintings
// of O'Neill's habitats; farmsteads stand out in the fields. Everything is laid out on the valley
// floor unrolled flat: a cylinder unrolls without stretching, so distances on the plan are true.
namespace StarshipSimulator
{

/// A patch of the floor unrolled flat around an origin, laid out like its band of land (see
/// `LandBand`). In a valley running along the axis, x is metres around the habitat (in the spin
/// direction, increasing theta) and y metres along the axis (+z). On a band running around the
/// axis, x is metres along the floor toward -z and y metres around it, which keeps the same
/// handedness, so the towns come out the same way up.
struct FloorPlane
{
    double   z0     = 0.0;
    double   theta0 = 0.0;
    double   radius = 1.0;  // of the floor at the origin
    BandAxis axis   = BandAxis::ALONG_Z;
    double   u0     = 0.0;  // AROUND: the floor profile's arc length at z0
    std::shared_ptr<const MeridianProfile> profile =
        nullptr;  // AROUND: the floor, to walk along it
    // AROUND, where the floor curves up across the band (a sphere, a torus's tube): the plan is a
    // level sheet through the origin instead of the floor itself. x is metres along the axis, and
    // heights are measured from that sheet, so what is built to one height is level.
    bool level = false;

    /// A plan centred on (z, theta), laid out like `band`.
    [[nodiscard]] static FloorPlane onBand(const LandBand& band, double z, double theta);
    /// The same, but level where the band's floor is not.
    [[nodiscard]] static FloorPlane levelOnBand(const LandBand& band, double z, double theta);
    /// How far a floor this far from the axis lies above the plan's own level (nothing unless the
    /// plan is a level sheet over a curving floor).
    [[nodiscard]] double riseOf(double floorRadius) const
    {
        return level ? radius - floorRadius : 0.0;
    }
    /// Where the plan's point (x, y) lies on the floor.
    [[nodiscard]] SurfaceSpot surface(const Vec2d& p) const;
    /// The point on the plan at (x, y), `height` above the floor (toward the axis).
    [[nodiscard]] Vec3d point(const Vec2d& p, double height) const;
    /// Where (z, theta) lies on the plan.
    [[nodiscard]] Vec2d toPlan(double z, double theta) const;
    /// The direction of the plan's +y at (x, y), in the habitat frame.
    [[nodiscard]] Vec3d alongDirection(const Vec2d& p) const;
};

enum class RoofKind : std::uint8_t
{
    HIP,
    GABLE,
    FLAT,     // a roof terrace behind a parapet
    PYRAMID,  // bell towers
};

enum class BuildingUse : std::uint8_t
{
    HOUSE,
    SHOP,  // shop windows and an awning on the ground floor
    HALL,  // the town hall on the square
    TOWER,
    FARMHOUSE,
    BARN,
    CHURCH,     // a nave with tall windows
    BOATHOUSE,  // boarded walls standing in the shallows, open to the water
};

enum class RoofCover : std::uint8_t
{
    TILE,
    SLATE,
    SHINGLE,
};

/// What crowns a church tower.
enum class SpireKind : std::uint8_t
{
    NEEDLE,  // a tall eight-sided point over four gables
    ONION,
    TENT,  // a plain pyramid
};

/// How a building of a drawn world (HillTownBuilder) is finished. The older worlds' plain houses
/// leave `detailed` unset, and are drawn as they always were.
struct Finish
{
    bool      detailed      = false;
    bool      ridgeAcross   = false;  // the ridge runs along the footprint's y, not its x
    double    eaveM         = 0.8;    // how far the roof overhangs at its eaves
    double    vergeM        = 0.6;    // and at its gables
    double    halfHip       = 0.0;    // how much of the gables' height is hipped away (0..0.6)
    RoofCover cover         = RoofCover::TILE;
    SpireKind spire         = SpireKind::NEEDLE;  // towers
    double    spireM        = 14.0;               // how tall it is
    double    boardedFrom   = 1.0e3;  // walls above this height (m over the floor) are timber
    double    plinthM       = 0.5;    // stone up to here
    int       dormers       = 0;      // on each slope of the roof
    int       chimneys      = 1;
    int       apseSide      = -1;  // the end of a church with its choir
    int       balconySide   = -1;  // the wall with a balcony (as Building::frontSide), -1: none
    int       balconyStorey = 1;
    double    balconyShare  = 0.8;    // of the wall's width
    bool      surrounds     = false;  // pale bands painted round the windows
    bool      flowers       = false;  // boxes of geraniums at them
    double    windowWidthM  = 1.0;
    double    windowHeightM = 1.35;
    double    bayM          = 2.7;  // between one window and the next
    // Linear albedos.
    Vec3f wall{0.5F};
    Vec3f trim{0.5F};
    Vec3f shutter{0.0F};  // black: no shutters
    Vec3f timber{0.1F};
    // The ground at the footprint's corners (-x -y, +x -y, +x +y, -x +y), from the ground floor up.
    std::array<double, 4> ground{-0.3, -0.3, -0.3, -0.3};
};

/// A building: storeys on a rectangular footprint, and a roof.
struct Building
{
    BuildingUse   use        = BuildingUse::HOUSE;
    std::size_t   settlement = 0;
    Vec2d         centre{0.0};          // on the settlement's plan
    double        angle = 0.0;          // radians from the plan's x axis to the footprint's x axis
    Vec2d         halfSize{5.0};        // along the footprint's own x and y axes (m)
    double        floorHeight   = 0.0;  // ground floor level, terrain height (m, toward the axis)
    double        foundation    = 1.0;  // the walls reach this far below the ground floor (m)
    int           storeys       = 1;
    double        storeyHeightM = 3.0;
    RoofKind      roof          = RoofKind::HIP;
    double        roofPitchDeg  = 30.0;
    std::uint8_t  wallColour    = 0;
    std::uint8_t  roofColour    = 0;
    std::uint8_t  shutterColour = 0;  // 0: none
    int           frontSide     = 0;  // the wall with the door: 0 -y, 1 +x, 2 +y, 3 -x; -1 none
    std::uint32_t seed          = 0;
    Finish        finish;

    [[nodiscard]] double wallHeight() const { return storeys * storeyHeightM; }
};

enum class FurnitureKind : std::uint8_t
{
    LAMP,  // a street lamp, lit at night
    BENCH,
    PLANTER,   // a stone trough of flowers
    FOUNTAIN,  // the square's fountain
    STALL,     // a market stall with an awning
    // Only in the towns of drawn worlds.
    ROWING_BOAT,  // afloat, or drawn up on the shore
    BICYCLE,
    LAUNDRY,  // a line of washing between two posts
    PARASOL,  // over a cafe table
    HANDCART,
    WOODPILE,    // split logs, stacked against a wall
    VEGETABLES,  // a bed of them in a kitchen garden
};

struct Furniture
{
    FurnitureKind kind       = FurnitureKind::LAMP;
    std::size_t   settlement = 0;
    Vec2d         position{0.0};  // on the plan
    double        angle  = 0.0;   // radians, like Building::angle
    double        height = 0.0;   // terrain height under it (m)
};

/// An arched stone bridge over a river, from bank to bank.
struct Bridge
{
    std::size_t settlement = 0;
    Vec2d       from{0.0};  // on the plan: the two ends, on dry land
    Vec2d       to{0.0};
    double      fromHeight = 0.0;  // terrain height at the ends (m)
    double      toHeight   = 0.0;
    double      halfWidth  = 3.0;
    double      rise       = 2.5;  // how far the arch's middle rises above the ends' mean (m)
};

/// A street: a paved strip between two points on the plan.
struct Street
{
    Vec2d  from{0.0};
    Vec2d  to{0.0};
    double halfWidth = 3.0;
};

/// What lies on top of a piece of masonry.
enum class TopCover : std::uint8_t
{
    GRASS,
    COBBLES,
    FLAGSTONES,
    GRAVEL,
};

/// Stonework along a run between two points of the plan: a retaining wall and the fill behind it,
/// the terrace a square stands on, the forecourt that carries a door out over a slope. It reaches
/// from `nearM` to `farM` to the left of the run; its near face is the one that is seen.
struct Masonry
{
    std::size_t settlement = 0;
    Vec2d       from{0.0};
    Vec2d       to{0.0};
    double      topFrom  = 0.0;  // terrain heights (m)
    double      topTo    = 0.0;
    double      footFrom = 0.0;  // the faces go down to here, under the ground
    double      footTo   = 0.0;
    double      nearM    = 0.0;
    double      farM     = 0.4;
    double      parapetM = 0.0;  // a parapet along the near side, this high
    TopCover    cover    = TopCover::GRASS;
};

/// A flight of stone steps.
struct Stairs
{
    std::size_t settlement = 0;
    Vec2d       from{0.0};        // the foot
    Vec2d       to{0.0};          // the head
    double      lowM      = 0.0;  // terrain heights at the foot and the head
    double      highM     = 0.0;
    double      halfWidth = 0.9;
};

enum class BoundaryKind : std::uint8_t
{
    HEDGE,
    PICKETS,  // a low garden fence
    RAILS,    // posts and two rails, round a meadow or along a drop
    VINES,    // a row of them, on wires
};

/// What stands round gardens and along terraces.
struct Boundary
{
    BoundaryKind kind       = BoundaryKind::HEDGE;
    std::size_t  settlement = 0;
    Vec2d        from{0.0};
    Vec2d        to{0.0};
    double       fromHeight = 0.0;  // terrain heights at its ends
    double       toHeight   = 0.0;
    double       heightM    = 1.2;
};

/// A wooden landing stage, from the shore out over the water.
struct Jetty
{
    std::size_t settlement = 0;
    Vec2d       from{0.0};
    Vec2d       to{0.0};
    double      deckM     = 0.2;  // terrain height of its deck
    double      halfWidth = 0.9;
};

/// What the ground of a town looks like, 1 m per texel over its plan (RGBA8): R the signed
/// distance to paving (streets, squares, footpaths and the ground under buildings; 128 at the
/// edge, 16 per metre, negative inside), G the paving's style (0 street, 255 stone), B how
/// built-up the ground is (gardens and lawns rather than fields), A the light of street lamps at
/// night.
struct GroundMap
{
    Vec2d                     origin{0.0};  // plan position of texel (0, 0)'s corner
    double                    texelM = 1.0;
    std::uint32_t             width  = 0;
    std::uint32_t             height = 0;
    std::vector<std::uint8_t> texels;

    /// Bilinear sample at a plan position, channels 0..1 (zero outside the map).
    [[nodiscard]] Vec4d sample(const Vec2d& p) const;
    /// Signed distance to paving (m) at a plan position (large outside the map).
    [[nodiscard]] double pavingDistance(const Vec2d& p) const;
};

inline constexpr double kGroundMapDistanceRange = 8.0;  // R spans -4..4 m

enum class SettlementKind : std::uint8_t
{
    TOWN,
    FARM,
};

struct Settlement
{
    SettlementKind      kind = SettlementKind::TOWN;
    std::string         name;
    int                 valley = 0;
    FloorPlane          plane;           // centred on the settlement
    double              radiusM = 0.0;   // roughly how far it reaches from its centre
    Vec2d               boundsMin{0.0};  // plan extents of everything built
    Vec2d               boundsMax{0.0};
    std::vector<Street> streets;
    GroundMap           ground;  // towns only
    std::size_t         buildingCount = 0;
    bool                drawnWorld    = false;  // laid out and finished by HillTownBuilder
};

/// A terrain grid point the settlements' builders moved.
struct GroundChange
{
    std::uint32_t column = 0;
    std::uint32_t row    = 0;
    std::uint16_t value  = 0;  // as TerrainGrid::heights holds it
};

/// A tree planted by people: along streets and the river front, in gardens.
struct StandingTree
{
    std::size_t settlement = 0;
    Vec3d       position{0.0};  // habitat frame, on the ground
    TreeSpecies species = TreeSpecies::BROADLEAF;
    double      heightM = 8.0;
};

struct Settlements
{
    std::vector<Settlement>    places;  // towns first, then farms
    std::vector<Building>      buildings;
    std::vector<Furniture>     furniture;
    std::vector<Bridge>        bridges;
    std::vector<PropPlacement> props;
    std::vector<StandingTree>  trees;
    // Only in drawn worlds.
    std::vector<Masonry>      masonry;
    std::vector<Stairs>       stairs;
    std::vector<Boundary>     boundaries;
    std::vector<Jetty>        jetties;
    std::vector<GroundChange> earthworks;  // for gradeForSettlements

    /// Whether wild trees are kept off (z, theta): towns and farmyards.
    [[nodiscard]] bool keepsTreesOff(double z, double theta) const;
    /// The town whose ground map covers (z, theta), if any.
    [[nodiscard]] const Settlement* townAt(double z, double theta) const;
    [[nodiscard]] std::size_t       townCount() const;
};

/// Somewhere nothing may be built: whether (z, theta) is within `clearM` of it.
using KeepClear = std::function<bool(double z, double theta, double clearM)>;

/// Plans the habitat's towns and farms on its terrain (heights from the grid, as drawn).
/// Deterministic for a given habitat. In a habitat that draws its own towns (SettlementSpec::towns)
/// they come first, on level streets and terraces dug into their hillsides, and everything keeps
/// clear of `keepClear` (the railway); the ground they move is in Settlements::earthworks, and the
/// heights planned are those of the ground once it has been moved.
[[nodiscard]] Settlements planSettlements(const HabitatGeometry& geometry, const TerrainGrid& grid,
                                          const KeepClear& keepClear = {});

/// Moves the ground the settlements' builders moved. Before anything else reads the terrain.
void gradeForSettlements(TerrainGrid& grid, const Settlements& settlements);

/// Marks the settlements in the terrain's land-cover map: no painted woods where towns and farms
/// stand, and channel B set over each town's ground map (where the shader looks for streets).
void stampSettlements(TerrainGrid& grid, const Settlements& settlements);

/// Adds the settlements' own trees to a tree layer, one tile per settlement.
void addStandingTrees(TreeLayer& layer, const Settlements& settlements);

}  // namespace StarshipSimulator
