#pragma once

#include <cstdint>
#include <span>
#include <vector>

// The habitat's clouds as a map over its whole inside surface: the deck of cloud a few hundred
// metres above the valleys, seen from below, from inside and from the far side. The map wraps
// around the axis and along it, and the renderer scrolls it with the wind. The map says where the
// clouds are and how tall; a small tiling block of noise (makeCloudNoise) gives them their lumps.
namespace StarshipSimulator
{

/// Cloud cover over the habitat, two channels (RG8). x runs once around the axis, y once along it.
/// The first channel is how readily cloud forms at a place: cloud stands wherever it is over
/// 1 - cover. The second is how far up the deck the tops reach there.
struct CloudMap
{
    std::uint32_t             width  = 0;
    std::uint32_t             height = 0;
    std::vector<std::uint8_t> texels;
    // How far in from a cloud's outline (m) the first channel has risen by 1, near the outline.
    double metresPerUnit = 1500.0;
};

/// Draws the map as rolling banks of cloud. `featureM` is the size of a bank (m) and
/// `aroundM`/`alongM` the habitat's circumference and length, so clouds come out the same size in
/// any habitat. Deterministic.
[[nodiscard]] CloudMap makeCloudMap(std::uint64_t seed, double aroundM, double alongM,
                                    double featureM = 900.0, std::uint32_t width = 1024,
                                    std::uint32_t height = 1024, unsigned threads = 0);

/// A heap or a clearing put into the sky by hand: `amount` over 0 piles cloud up there, highest in
/// the middle, under 0 keeps it clear. Its edges, about at the ellipse, are as ragged as any other
/// cloud's. Places are in the map's own metres.
struct CloudMark
{
    double aroundM     = 0.0;
    double alongM      = 0.0;
    double halfAroundM = 300.0;
    double halfAlongM  = 300.0;
    double amount      = 0.0;  // -1..1, in units of cover
};

/// Draws the map as separate heaps: fair-weather cumulus of all sizes, each a cluster of domes,
/// gathered into loose groups with clear lanes between them. The first channel is spread evenly
/// over 0..1, so a cover of 0.4 covers 40% of the sky (before the marks are added). `aroundM` is
/// the circumference at the deck, where the heaps are round. Deterministic.
[[nodiscard]] CloudMap makeCumulusMap(std::uint64_t seed, double aroundM, double alongM,
                                      double heapM, std::span<const CloudMark> marks = {},
                                      std::uint32_t width = 1024, std::uint32_t height = 1024,
                                      unsigned threads = 0);

/// The first channel of a map at a place, read the way the renderer reads it: `u` turns round the
/// habitat and `v` lengths along it, both wrapping.
[[nodiscard]] double cloudMapAt(const CloudMap& map, double u, double v);

/// A cube of noise that tiles all three ways, two channels (RG8): rounded billows with creases
/// between them, like a cauliflower's (0 in the creases, 1 on the bulges), and soft wisps.
struct CloudNoise
{
    std::uint32_t             size = 0;
    std::vector<std::uint8_t> texels;
};

/// The same noise in every habitat. `size` has to be a power of two.
[[nodiscard]] CloudNoise makeCloudNoise(std::uint32_t size = 128, unsigned threads = 0);

}  // namespace StarshipSimulator
