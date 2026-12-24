#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace StarshipSimulator
{

enum class TreeSpecies : std::uint8_t
{
    BROADLEAF,  // oak and beech: a broad crown of rounded clumps
    CONIFER,    // spruce: a dark spire
    POPLAR,     // tall, narrow: along rivers
    BIRCH,      // slender and light, white-stemmed, its twigs hanging
    WILLOW,     // low and wide over the water, in curtains
    ALDER,      // dark and upright along the shores
    PINE,       // Scots pine: a bare orange stem under a flat, broken crown
    BUSH,       // hazel and thorn, at the edges of woods
};
inline constexpr std::size_t kTreeSpeciesCount = 8;

/// The species' names in habitat files, in the order of the enum.
inline constexpr std::array<std::string_view, kTreeSpeciesCount> kTreeSpeciesKeys{
    "oak", "spruce", "poplar", "birch", "willow", "alder", "pine", "bush"};

}  // namespace StarshipSimulator
