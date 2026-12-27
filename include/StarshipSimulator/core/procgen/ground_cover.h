#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/quality_level.h"

// What covers the ground within a stone's throw of the eye and is smaller than a bush: grass,
// reeds, flowers, ferns, stones and driftwood. There are hundreds of millions of blades of grass in
// a habitat, so none of them is stored: the land is divided into tiles, and what stands in a tile
// follows from the tile's numbers and the maps of the land, worked out on the GPU
// (shaders/cover.comp). Here is only what the CPU decides: which tiles are drawn, how many
// instances of each, and in how much detail.
namespace StarshipSimulator
{

/// Must match the KIND_ constants in shaders/include/cover_instance.glsl.
enum class CoverKind : std::uint8_t
{
    GRASS,
    FLOWERS,
    REEDS,
    SEDGE,
    FERNS,
    GRAVEL,
    COBBLES,
    BOULDERS,
    DRIFTWOOD,
    LITTER,  // fallen leaves
};
inline constexpr std::size_t kCoverKindCount = 10;

/// How densely one kind of thing covers the ground it likes, and how that thins with distance.
struct CoverRecipe
{
    bool   coarse     = false;  // laid out on the coarse tiles (things seen from far) or the fine
    double perM2      = 1.0;    // instances on a square metre at the camera's feet
    double fullOutToM = 5.0;    // as dense as that out to here
    double thinPower  = 1.5;    // beyond, by this power of the distance
    double reachM     = 75.0;   // and none from here on
    // The finest mesh to here, the next to there: for a stone of the usual size of its kind.
    std::array<double, 2> detailEndM{8.0, 22.0};
    std::uint32_t         variants = 1;  // meshes that share the instances (cover_meshes.h)
};
/// The lighter recipes let the small and the many go sooner; the high ones keep everything as it is
/// at the camera's feet out to farther off, with more blades to the grass.
[[nodiscard]] const CoverRecipe& coverRecipe(CoverKind    kind,
                                             QualityLevel level = QualityLevel::STANDARD);

/// Stones of any size, and driftwood: lying on the ground, not growing out of it.
[[nodiscard]] bool isStone(CoverKind kind);

/// How many of a kind's detail levels are ever drawn: not those that would begin past its reach.
[[nodiscard]] std::uint32_t    coverDetails(CoverKind    kind,
                                            QualityLevel level = QualityLevel::STANDARD);
inline constexpr std::uint32_t kCoverDetails = 3;  // of each mesh, 0 the finest

struct CoverSettings
{
    double density = 1.0;  // 0 none .. 1 all of it
    double windMS  = 4.0;
    // Which recipes: the renderer's own level of detail.
    QualityLevel level = QualityLevel::STANDARD;
};

/// A run of tiles thinned out alike: `tileCount` of them from `firstTile` in CoverSelection::tiles,
/// each with the first `instancesPerTile` of its instances.
struct CoverBatch
{
    CoverKind     kind             = CoverKind::GRASS;
    std::uint32_t firstTile        = 0;
    std::uint32_t tileCount        = 0;
    std::uint32_t instancesPerTile = 0;
};

/// Room for what covers the ground: instances placed in view at once, and entries in the lists of
/// them, for every one that might be there in every mesh it might be drawn with. Must match
/// MOST_PLACED in shaders/cover.comp.
struct CoverRoom
{
    std::uint32_t placed = 0;
    std::uint32_t listed = 0;
};
[[nodiscard]] CoverRoom coverRoom(QualityLevel level);
/// How many instances of a batch each of its kind's meshes might have to draw.
[[nodiscard]] std::uint32_t coverCandidates(const CoverBatch& batch);
/// What a batch takes of the lists' room: for each mesh in each detail, and the stones' shade.
[[nodiscard]] std::uint32_t coverListed(const CoverBatch& batch);

/// What to draw this frame. A tile is: how far round the axis its corner lies from the camera (m at
/// the floor's radius), its number round the axis, its number along the profile, and which of its
/// 4 x 4 squares nothing may be on, a bit each.
struct CoverSelection
{
    std::vector<Vec4f>      tiles;
    std::vector<CoverBatch> batches;  // nearest first within a kind
};

/// The land's tiles, of one size.
struct CoverTiling
{
    std::uint32_t round  = 1;  // tiles round the axis: a whole number, so they close on themselves
    std::uint32_t along  = 1;  // and along the profile
    double        roundM = 1.0;
    double        alongM = 1.0;
};

/// Where on a tile nothing may grow or lie, as one number that a float holds exactly: either which
/// of its 4 x 4 squares, or, where all there is is a track running straight across it, the line it
/// takes, so that the grass comes right up to the stones. coverSpot (cover.glsl) reads it.
struct TrackAcross
{
    double angle   = 0.0;  // which way is square to the track: 0 is round the axis
    double offsetM = 0.0;  // how far that way it passes the tile's middle
};
[[nodiscard]] float       packTrack(const TrackAcross& track, const CoverTiling& tiling);
[[nodiscard]] TrackAcross unpackTrack(float packed, const CoverTiling& tiling);

class GroundCover
{
public:
    /// How far (z, theta) is from the edge of what nothing may grow or lie on, railways and yards
    /// (m, negative on it), if that is within `reachM`; farther off, any distance beyond that.
    using KeepOff = std::function<double(double z, double theta, double reachM)>;
    /// From the middle of a track to where its stones end and plants begin: TRACK_BED_M in
    /// cover.glsl.
    static constexpr double kTrackBedM = 2.02;

    GroundCover(std::shared_ptr<const HabitatGeometry> geometry,
                std::shared_ptr<const TerrainGrid> terrain, KeepOff keepOff);

    /// Picks the tiles for a camera (habitat frame) and a camera-relative frustum.
    void select(const Vec3d& camera, const Frustum& frustum, const CoverSettings& settings,
                CoverSelection& out);

    [[nodiscard]] const CoverTiling& tiling(bool coarse) const { return coarse ? coarse_ : fine_; }
    /// How many instances of a kind a full tile has.
    [[nodiscard]] std::uint32_t fullTile(CoverKind    kind,
                                         QualityLevel level = QualityLevel::STANDARD) const;
    /// Whether the habitat's file draws lakes of its own, which have a gravel path round them.
    [[nodiscard]] bool hasShorePath() const { return shorePath_; }

private:
    /// What is known about a tile's ground.
    struct Facts
    {
        Vec3d  centre{0.0};
        double halfHeightM = 0.0;  // how far its ground strays from the centre's height
        float  shoreMin    = 0.0F;
        float  shoreMax    = 0.0F;
        float  woods       = 0.0F;  // the most wooded part, or how near a tree
        float  barred      = 0.0F;  // where nothing may be: packTrack, or bits of squares
        bool   land        = false;
    };
    using FactsCache = std::unordered_map<std::uint64_t, Facts>;

    [[nodiscard]] const Facts& factsOf(bool coarse, std::uint32_t round, std::uint32_t along);
    [[nodiscard]] Facts        survey(const CoverTiling& tiling, std::uint32_t round,
                                      std::uint32_t along) const;
    [[nodiscard]] double       shoreAt(const Vec2d& cell) const;
    [[nodiscard]] double       woodsAt(const Vec2d& cell) const;
    void                       selectFrom(bool coarse, const Vec3d& camera, const Frustum& frustum,
                                          const CoverSettings& settings);
    static bool                likes(CoverKind kind, const Facts& facts, bool shorePath);
    using Recipes = std::array<CoverRecipe, kCoverKindCount>;
    /// Puts a tile whose nearest point is `nearest` metres off among those of each kind it has.
    void fillBuckets(const Recipes& recipes, bool coarse, const Facts& facts, double nearest,
                     double density, const Vec4f& tile);

    std::shared_ptr<const HabitatGeometry> geometry_;
    std::shared_ptr<const TerrainGrid>     terrain_;
    KeepOff                                keepOff_;
    CoverTiling                            fine_;
    CoverTiling                            coarse_;
    bool                                   shorePath_ = false;
    std::array<FactsCache, 2>              facts_;  // fine, coarse

    // Tiles by kind and by how much of a full tile they need, kept between frames.
    static constexpr std::size_t                                        kSteps = 20;
    std::array<std::array<std::vector<Vec4f>, kSteps>, kCoverKindCount> buckets_;
};

/// The share of a full tile's instances that a step of thinning keeps: 1, then a quarter less each.
[[nodiscard]] double coverStepShare(std::size_t step);

}  // namespace StarshipSimulator
