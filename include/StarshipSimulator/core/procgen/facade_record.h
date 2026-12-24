#pragma once

#include <cstdint>

#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator
{

/// What shaders/town.frag needs to know of one wall of a drawn world's building to paint its
/// windows, doors and shutters on it: eight vec4 in a storage buffer.
struct FacadeRecord
{
    Vec4f size{0.0F};  // width, height to the eaves, storey height (m), gable pitch (tan; 0: none)
    Vec4f bays{0.0F};  // windows along it, metres between them, the first's middle, half width
    Vec4f seed{0.0F};  // random 0..1, boarded from (m), plinth height, how far the roof overhangs
    Vec4f ground{0.0F};   // the ground at its left and right ends, the bay with the door, flags
    Vec4f wall{0.0F};     // rgb, window height
    Vec4f shutter{0.0F};  // rgb (black: none), window sill above the floor
    Vec4f timber{0.0F};   // rgb, storeys
    Vec4f trim{0.0F};     // rgb, the height a half hip cuts the gable off at
};
static_assert(sizeof(FacadeRecord) == 128, "Must match shaders/town.frag");

/// FacadeRecord::ground.w is a sum of these.
namespace facade_flag
{
inline constexpr std::uint32_t kSurrounds = 1;    // bands painted round the windows
inline constexpr std::uint32_t kShop      = 2;    // shop windows on the ground floor
inline constexpr std::uint32_t kChurch    = 4;    // tall round-headed windows
inline constexpr std::uint32_t kTower     = 8;    // slits, a clock, a belfry
inline constexpr std::uint32_t kBarn      = 16;   // a big door, no windows
inline constexpr std::uint32_t kFlowers   = 32;   // boxes of them at the windows
inline constexpr std::uint32_t kStoneBase = 64;   // rubble below the ground floor, not plaster
inline constexpr std::uint32_t kArcade    = 128;  // round-arched openings on the ground floor
inline constexpr std::uint32_t kBoathouse = 256;  // the side open to the water
}  // namespace facade_flag

}  // namespace StarshipSimulator
