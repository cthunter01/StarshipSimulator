#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/buildings.h"
#include "StarshipSimulator/core/procgen/settlements.h"

// The meshes of the drawn worlds' settlements (Settlement::drawnWorld): houses with thick tiled
// roofs over deep eaves, dormers, chimneys and balconies; churches; the stone walls, steps, hedges
// and fences between them; the landing with its boats. shaders/town.frag paints them: a wall is a
// single quad, and the shader finds its windows, doors and shutters in the wall's record.
namespace StarshipSimulator
{

/// Vertex materials of these meshes: the surface in the low 4 bits, the rest depends on it.
/// Must match shaders/town.frag.
namespace town_material
{

inline constexpr std::uint32_t kFacade  = 0;  // bits 4-31: which record of SettlementMesh::facades
inline constexpr std::uint32_t kRoof    = 1;
inline constexpr std::uint32_t kPaint   = 2;  // one colour, and a pattern
inline constexpr std::uint32_t kMasonry = 3;
inline constexpr std::uint32_t kGround  = 4;  // what the land itself is covered with there

enum class Pattern : std::uint8_t
{
    PLAIN,
    BOARDS,    // uv.x across the planks (m)
    FOLIAGE,   // leaves
    STRIPES,   // awnings, uv.x across the stripes
    LOG_ENDS,  // a woodpile
    CLOTH,
    WATER,     // a fountain's
    LAMP,      // glows at night
    WINDOW,    // uv from -1 to 1: a small framed window
    LOUVRES,   // dark, slatted
    FLOWERS,   // leaves with blossom of the colour
    FRETWORK,  // boards with a cut-out pattern: balconies
    CLOCK,     // uv from -1 to 1
};

enum class Stonework : std::uint8_t
{
    RUBBLE,
    COPING,  // dressed slabs
    COBBLES,
    FLAGSTONES,
    STEPS,  // seen as a slope: uv.y up it (m)
};

/// Bits 4-18 colour, 19-22 pattern, 23-26 gloss (0..15), 27-31 seed.
[[nodiscard]] std::uint32_t paint(const Vec3f& colour, Pattern pattern = Pattern::PLAIN,
                                  int gloss = 2, std::uint32_t seed = 0);
/// Bits 4-18 colour, 19-20 cover, 21-25 seed, 26-31 length of the slope in 0.4 m.
[[nodiscard]] std::uint32_t roof(const Vec3f& colour, RoofCover cover, std::uint32_t seed,
                                 double slopeM);
/// Bits 4-18 colour, 19-22 kind, 23-26 moss (0..15), 27-31 seed.
[[nodiscard]] std::uint32_t masonry(const Vec3f& colour, Stonework kind, int moss = 5,
                                    std::uint32_t seed = 0);
/// 5 bits a channel, of the square root: fine enough steps for dark paint.
[[nodiscard]] std::uint32_t packColour(const Vec3f& colour);

}  // namespace town_material

/// How far (m, at a field of view of 50 degrees) each level of detail is drawn.
inline constexpr double kTownFineM = 270.0;
inline constexpr double kTownMidM  = 1700.0;

/// The linear albedo of a roof (Building::roofColour).
[[nodiscard]] Vec3f roofColour(std::uint8_t which);

/// Adds the meshes of settlement `place` to `out`, in all their levels of detail.
void buildTownMeshes(const Settlements& settlements, std::size_t place,
                     std::vector<SettlementMesh>& out);

/// Collision shapes for what only the drawn worlds build: walls, steps, jetties.
void addTownColliders(const Settlements& settlements, StaticColliders& out);

/// Collision shapes for one of the drawn worlds' buildings.
void addTownCollider(const Settlements& settlements, const Building& building,
                     StaticColliders& out);

}  // namespace StarshipSimulator
