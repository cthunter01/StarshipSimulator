#include "StarshipSimulator/core/procgen/clouds.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <thread>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/SimplexNoise.h"

namespace StarshipSimulator
{

namespace
{

constexpr int kShapeOctaves  = 4;
constexpr int kDetailOctaves = 3;

std::uint8_t toByte(double value)
{
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
}

/// Runs row(0) .. row(count - 1) on several threads (0: as many as the machine has).
void forEachRow(std::uint32_t count, unsigned threads,
                const std::function<void(std::uint32_t)>& row)
{
    std::atomic<std::uint32_t> next{0};
    const auto                 work = [&] {
        for (std::uint32_t y = next++; y < count; y = next++)
        {
            row(y);
        }
    };
    const unsigned workers =
        threads > 0 ? threads : std::max(1U, std::thread::hardware_concurrency());
    std::vector<std::jthread> pool;
    pool.reserve(workers - 1);
    for (unsigned t = 1; t < workers; ++t)
    {
        pool.emplace_back(work);
    }
    work();
}

/// Noise over a surface that wraps both ways. It is sampled on a circle for u, so it wraps around
/// the axis; along v it is blended with a shifted copy of itself, so it wraps along the axis too.
class WrappedNoise
{
public:
    WrappedNoise(std::uint64_t seed, double aroundM, double alongM, double featureM)
      : noise_(seed), radius_(aroundM / (2.0 * kPi) / featureM), along_(alongM / featureM)
    {
    }

    [[nodiscard]] double at(double u, double v, int octaves, double scale = 1.0) const
    {
        const double angle = 2.0 * kPi * u;
        const Vec2d  ring(radius_ * std::cos(angle), radius_ * std::sin(angle));
        const Vec3d  here(ring / scale, (v * along_) / scale);
        const Vec3d  wrapped(ring / scale, ((v - 1.0) * along_) / scale);
        return std::lerp(noise_.fbm(here, octaves), noise_.fbm(wrapped, octaves), v);
    }

private:
    SimplexNoise noise_;
    double       radius_;
    double       along_;
};

// ---- Cumulus ----------------------------------------------------------------------------------

/// One dome of a heap.
struct Dome
{
    double around = 0.0;  // m
    double along  = 0.0;
    double radius = 0.0;
    double vigour = 0.0;  // how readily it forms: the first to appear as the sky clouds over
    double height = 0.0;  // how much of the deck it fills, 0..1
};

/// Every dome of every heap: a jittered grid of clusters, big ones few and small ones many.
std::vector<Dome> scatterDomes(std::uint64_t seed, double aroundM, double alongM, double heapM)
{
    const double      cell   = 1.15 * heapM;
    const auto        across = std::max(2, static_cast<int>(std::lround(aroundM / cell)));
    const auto        down   = std::max(2, static_cast<int>(std::lround(alongM / cell)));
    std::vector<Dome> domes;
    for (int j = 0; j < down; ++j)
    {
        for (int i = 0; i < across; ++i)
        {
            SplitMix64   random(hashSeed(hashSeed(seed, static_cast<std::uint64_t>(i)),
                                         static_cast<std::uint64_t>(j) + 0x9000));
            const double size    = random.uniform();
            const double jitterU = random.uniform(-0.45, 0.45);
            const double jitterV = random.uniform(-0.45, 0.45);
            const double vigour  = random.uniform(0.45, 1.0);
            const double lean    = random.uniform(0.0, 2.0 * kPi);
            const double stretch = random.uniform(1.0, 1.7);
            const double reach   = heapM * std::lerp(0.16, 0.62, size * size);
            const double centreU = (i + 0.5 + jitterU) * aroundM / across;
            const double centreV = (j + 0.5 + jitterV) * alongM / down;
            const int    count   = 3 + static_cast<int>(std::lround(9.0 * size));
            // The heap's own crown first, then smaller domes crowding round it.
            domes.push_back({.around = centreU,
                             .along  = centreV,
                             .radius = 0.72 * reach,
                             .vigour = vigour,
                             .height = std::lerp(0.45, 1.0, size)});
            for (int k = 0; k < count; ++k)
            {
                const double turn  = random.uniform(0.0, 2.0 * kPi);
                const double out   = std::sqrt(random.uniform()) * reach;
                const double share = random.uniform(0.30, 0.62);
                const double tall  = random.uniform(0.55, 1.05);
                const double keen  = random.uniform(0.80, 1.05);
                const Vec2d  along(std::cos(lean), std::sin(lean));
                const Vec2d  side(-along.y, along.x);
                const Vec2d  offset = (along * (out * std::cos(turn) * stretch)) +
                                      (side * (out * std::sin(turn) / stretch));
                domes.push_back({.around = centreU + offset.x,
                                 .along  = centreV + offset.y,
                                 .radius = share * reach,
                                 .vigour = vigour * keen * (1.0 - (0.25 * out / reach)),
                                 .height = std::lerp(0.40, 1.0, size) * tall});
            }
        }
    }
    return domes;
}

/// Spreads values evenly over 0..1 by rank, so that a share c of them lies over 1 - c.
void spreadByRank(std::vector<double>& values)
{
    constexpr std::size_t kBins = 4096;
    const auto [low, high]      = std::ranges::minmax(values);
    const double scale          = high > low ? static_cast<double>(kBins - 1) / (high - low) : 0.0;
    std::vector<std::size_t> below(kBins + 1, 0);
    for (const double value : values)
    {
        ++below[static_cast<std::size_t>((value - low) * scale) + 1];
    }
    for (std::size_t bin = 1; bin <= kBins; ++bin)
    {
        below[bin] += below[bin - 1];
    }
    const auto total = static_cast<double>(values.size());
    for (double& value : values)
    {
        const double at   = (value - low) * scale;
        const auto   bin  = static_cast<std::size_t>(at);
        const double part = at - static_cast<double>(bin);
        value =
            std::lerp(static_cast<double>(below[bin]), static_cast<double>(below[bin + 1]), part) /
            total;
    }
}

/// a - b on a round of the given length, taken the short way.
double wrappedGap(double a, double b, double length)
{
    return std::remainder(a - b, length);
}

// ---- The noise cube ---------------------------------------------------------------------------

/// Rounded billows, `cells` to a side, tiling: distance to the nearest of one point per cell,
/// turned over so that each point is the crown of a bulge.
class Billows
{
public:
    Billows(std::uint64_t seed, int cells)
      : cells_(cells), points_(static_cast<std::size_t>(cells * cells * cells))
    {
        SplitMix64 random(hashSeed(seed, static_cast<std::uint64_t>(cells)));
        for (Vec3f& point : points_)
        {
            const double x = random.uniform();
            const double y = random.uniform();
            const double z = random.uniform();
            point          = Vec3f(Vec3d(x, y, z));
        }
    }

    [[nodiscard]] float at(const Vec3f& where) const
    {
        const Vec3f p     = where * static_cast<float>(cells_);
        const Vec3f base  = glm::floor(p);
        float       least = 4.0F;
        for (int k = -1; k <= 1; ++k)
        {
            for (int j = -1; j <= 1; ++j)
            {
                for (int i = -1; i <= 1; ++i)
                {
                    const Vec3f cell = base + Vec3f(static_cast<float>(i), static_cast<float>(j),
                                                    static_cast<float>(k));
                    const Vec3f gap  = cell + point(cell) - p;
                    least            = std::min(least, glm::dot(gap, gap));
                }
            }
        }
        return 1.0F - std::min(1.0F, 1.15F * least);
    }

private:
    [[nodiscard]] const Vec3f& point(const Vec3f& cell) const
    {
        const auto wrap = [this](float v) {
            return static_cast<std::size_t>((static_cast<int>(v) + cells_) % cells_);
        };
        const auto n = static_cast<std::size_t>(cells_);
        return points_[(((wrap(cell.z) * n) + wrap(cell.y)) * n) + wrap(cell.x)];
    }

    int                cells_;
    std::vector<Vec3f> points_;
};

/// Smooth value noise, `cells` to a side, tiling.
class Wisps
{
public:
    Wisps(std::uint64_t seed, int cells)
      : cells_(cells), values_(static_cast<std::size_t>(cells * cells * cells))
    {
        SplitMix64 random(hashSeed(seed, static_cast<std::uint64_t>(cells) + 0x700));
        for (float& value : values_)
        {
            value = static_cast<float>(random.uniform());
        }
    }

    [[nodiscard]] float at(const Vec3f& where) const
    {
        const Vec3f p    = where * static_cast<float>(cells_);
        const Vec3f base = glm::floor(p);
        const Vec3f f    = p - base;
        const Vec3f u    = f * f * f * (f * (f * 6.0F - 15.0F) + 10.0F);
        const auto  at   = [&](float i, float j, float k) { return value(base + Vec3f(i, j, k)); };
        const auto  row  = [&](float j, float k) {
            return std::lerp(at(0.0F, j, k), at(1.0F, j, k), u.x);
        };
        return std::lerp(std::lerp(row(0.0F, 0.0F), row(1.0F, 0.0F), u.y),
                         std::lerp(row(0.0F, 1.0F), row(1.0F, 1.0F), u.y), u.z);
    }

private:
    [[nodiscard]] float value(const Vec3f& cell) const
    {
        const auto wrap = [this](float v) {
            return static_cast<std::size_t>((static_cast<int>(v) + cells_) % cells_);
        };
        const auto n = static_cast<std::size_t>(cells_);
        return values_[(((wrap(cell.z) * n) + wrap(cell.y)) * n) + wrap(cell.x)];
    }

    int                cells_;
    std::vector<float> values_;
};

}  // namespace

CloudMap makeCloudMap(std::uint64_t seed, double aroundM, double alongM, double featureM,
                      std::uint32_t width, std::uint32_t height, unsigned threads)
{
    CloudMap map;
    map.width  = std::max(4U, width);
    map.height = std::max(4U, height);
    map.texels.resize(static_cast<std::size_t>(map.width) * map.height * 2);
    map.metresPerUnit = 1.6 * featureM;

    const WrappedNoise shape(hashSeed(seed, 0xC10D), aroundM, alongM, featureM);
    const WrappedNoise detail(hashSeed(seed, 0xC10E), aroundM, alongM, featureM);
    forEachRow(map.height, threads, [&](std::uint32_t y) {
        const double v = static_cast<double>(y) / map.height;
        for (std::uint32_t x = 0; x < map.width; ++x)
        {
            const double      u     = static_cast<double>(x) / map.width;
            const double      big   = 0.5 + (0.6 * shape.at(u, v, kShapeOctaves));
            const double      small = 0.5 + (0.7 * detail.at(u, v, kDetailOctaves, 0.28));
            const std::size_t at    = ((static_cast<std::size_t>(y) * map.width) + x) * 2;
            map.texels[at]          = toByte(big);
            map.texels[at + 1]      = toByte(small);
        }
    });
    return map;
}

namespace
{

/// Calls `visit(texel, du, dv)` for the texels of a map that wraps round both ways which are within
/// `reach` of a dome's middle, or nearly: du and dv from there in its radii.
template <typename Visit>
void forEachWithin(const CloudMap& map, const Dome& dome, double reach, double stepU, double stepV,
                   const Visit& visit)
{
    const auto wrap = [](std::int64_t i, std::uint32_t n) {
        const auto size = static_cast<std::int64_t>(n);
        return static_cast<std::size_t>(((i % size) + size) % size);
    };
    const auto fromY = static_cast<std::int64_t>(std::floor((dome.along - reach) / stepV));
    const auto toY   = static_cast<std::int64_t>(std::ceil((dome.along + reach) / stepV));
    const auto fromX = static_cast<std::int64_t>(std::floor((dome.around - reach) / stepU));
    const auto toX   = static_cast<std::int64_t>(std::ceil((dome.around + reach) / stepU));
    for (std::int64_t y = fromY; y <= toY; ++y)
    {
        const double dv = ((static_cast<double>(y) * stepV) - dome.along) / dome.radius;
        for (std::int64_t x = fromX; x <= toX; ++x)
        {
            const double du = ((static_cast<double>(x) * stepU) - dome.around) / dome.radius;
            visit((wrap(y, map.height) * map.width) + wrap(x, map.width), du, dv);
        }
    }
}

/// How many metres the map's first channel takes to rise by 1 just inside a typical outline.
double metresPerUnitOf(const std::vector<double>& ready, const CloudMap& map, double stepU,
                       double stepV, double otherwise)
{
    double      slope = 0.0;
    std::size_t taken = 0;
    for (std::uint32_t y = 0; y + 1 < map.height; ++y)
    {
        for (std::uint32_t x = 0; x + 1 < map.width; ++x)
        {
            const std::size_t at = (static_cast<std::size_t>(y) * map.width) + x;
            if (ready[at] > 0.5 && ready[at] < 0.8)
            {
                const double du = (ready[at + 1] - ready[at]) / stepU;
                const double dv = (ready[at + map.width] - ready[at]) / stepV;
                slope += std::sqrt((du * du) + (dv * dv));
                ++taken;
            }
        }
    }
    return slope > 0.0 ? static_cast<double>(taken) / slope : otherwise;
}

/// How much of a mark is felt `r` of its halves from its middle. A heap rises to its middle like
/// any other; a clearing is clear all through.
double gathering(const CloudMark& mark, double r)
{
    return mark.amount > 0.0 ? std::max(0.0, 1.35 - (0.75 * std::max(r * r, 0.0)))
                             : 1.0 - glm::smoothstep(0.6, 1.25, r);
}

}  // namespace

CloudMap makeCumulusMap(std::uint64_t seed, double aroundM, double alongM, double heapM,
                        std::span<const CloudMark> marks, std::uint32_t width, std::uint32_t height,
                        unsigned threads)
{
    CloudMap map;
    map.width               = std::max(4U, width);
    map.height              = std::max(4U, height);
    const std::size_t count = static_cast<std::size_t>(map.width) * map.height;
    map.texels.resize(count * 2);

    // Each dome is laid on the map as a paraboloid, 1 at its crown and 0 at its rim. Where domes
    // meet the higher wins, softly: a sum of exponentials, whose logarithm is a smooth maximum.
    constexpr double    kBlend = 7.0;
    constexpr double    kFloor = -1.6;  // as low as the sky between the heaps goes
    std::vector<double> weight(count, std::exp(kBlend * kFloor));
    std::vector<double> tall(count, 0.45 * std::exp(kBlend * kFloor));
    const double        stepU = aroundM / map.width;
    const double        stepV = alongM / map.height;
    for (const Dome& dome : scatterDomes(hashSeed(seed, 0xC0), aroundM, alongM, heapM))
    {
        const double reach = dome.radius * std::sqrt(1.0 - (kFloor / dome.vigour));
        forEachWithin(map, dome, reach, stepU, stepV, [&](std::size_t at, double du, double dv) {
            const double here = dome.vigour * (1.0 - (du * du) - (dv * dv));
            if (here > kFloor)
            {
                const double w = std::exp(kBlend * here);
                weight[at] += w;
                tall[at] += w * dome.height;
            }
        });
    }

    // Heaps gather in groups with clear lanes between them, and their outlines are ragged.
    const WrappedNoise  groups(hashSeed(seed, 0xC1), aroundM, alongM, 4.2 * heapM);
    const WrappedNoise  ragged(hashSeed(seed, 0xC2), aroundM, alongM, 0.5 * heapM);
    std::vector<double> ready(count);
    forEachRow(map.height, threads, [&](std::uint32_t y) {
        const double v = static_cast<double>(y) / map.height;
        for (std::uint32_t x = 0; x < map.width; ++x)
        {
            const double      u  = static_cast<double>(x) / map.width;
            const std::size_t at = (static_cast<std::size_t>(y) * map.width) + x;
            ready[at]            = (std::log(weight[at]) / kBlend) + (0.75 * groups.at(u, v, 2)) +
                                   (0.22 * ragged.at(u, v, 3));
            tall[at] /= weight[at];
        }
    });
    spreadByRank(ready);

    // How fast it rises just inside a typical outline, which the renderer needs to turn the
    // channel into metres.
    map.metresPerUnit = metresPerUnitOf(ready, map, stepU, stepV, heapM);

    forEachRow(map.height, threads, [&](std::uint32_t y) {
        for (std::uint32_t x = 0; x < map.width; ++x)
        {
            const std::size_t at     = (static_cast<std::size_t>(y) * map.width) + x;
            double            marked = ready[at];
            const double rough = marks.empty() ? 0.0
                                               : ragged.at(static_cast<double>(x) / map.width,
                                                           static_cast<double>(y) / map.height, 2);
            for (const CloudMark& mark : marks)
            {
                const double du = wrappedGap(x * stepU, mark.aroundM, aroundM) / mark.halfAroundM;
                const double dv = wrappedGap(y * stepV, mark.alongM, alongM) / mark.halfAlongM;
                const double r  = std::sqrt((du * du) + (dv * dv)) + (0.45 * rough);
                // A heap rises to its middle like any other; a clearing is clear all through.
                marked += mark.amount * gathering(mark, r);
            }
            map.texels[at * 2]       = toByte(marked);
            map.texels[(at * 2) + 1] = toByte(tall[at]);
        }
    });
    return map;
}

double cloudMapAt(const CloudMap& map, double u, double v)
{
    if (map.texels.empty())
    {
        return 0.0;
    }
    const double x  = (u * map.width) - 0.5;
    const double y  = (v * map.height) - 0.5;
    const double x0 = std::floor(x);
    const double y0 = std::floor(y);
    const auto   at = [&](double i, double j) {
        const auto column =
            static_cast<std::size_t>(i - (std::floor(i / map.width) * map.width)) % map.width;
        const auto row =
            static_cast<std::size_t>(j - (std::floor(j / map.height) * map.height)) % map.height;
        return static_cast<double>(map.texels[((row * map.width) + column) * 2]) / 255.0;
    };
    return std::lerp(std::lerp(at(x0, y0), at(x0 + 1.0, y0), x - x0),
                     std::lerp(at(x0, y0 + 1.0), at(x0 + 1.0, y0 + 1.0), x - x0), y - y0);
}

CloudNoise makeCloudNoise(std::uint32_t size, unsigned threads)
{
    constexpr std::uint64_t kSeed = 0xC10D5;  // clouds are lumpy the same way everywhere
    CloudNoise              noise;
    noise.size = std::max(8U, size);
    noise.texels.resize(static_cast<std::size_t>(noise.size) * noise.size * noise.size * 2);

    const std::array<Billows, 3> billows{Billows(kSeed, 4), Billows(kSeed, 9), Billows(kSeed, 19)};
    const std::array<Wisps, 4>   wisps{Wisps(kSeed, 5), Wisps(kSeed, 11), Wisps(kSeed, 23),
                                       Wisps(kSeed, 32)};
    const float                  cell = 1.0F / static_cast<float>(noise.size);
    forEachRow(noise.size, threads, [&](std::uint32_t z) {
        std::size_t at = static_cast<std::size_t>(z) * noise.size * noise.size * 2;
        for (std::uint32_t y = 0; y < noise.size; ++y)
        {
            for (std::uint32_t x = 0; x < noise.size; ++x)
            {
                const Vec3f p =
                    (Vec3f(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)) +
                     0.5F) *
                    cell;
                const float bulges = (0.70F * billows[0].at(p)) + (0.21F * billows[1].at(p)) +
                                     (0.09F * billows[2].at(p));
                const float soft   = (0.50F * wisps[0].at(p)) + (0.27F * wisps[1].at(p)) +
                                     (0.15F * wisps[2].at(p)) + (0.08F * wisps[3].at(p));
                noise.texels[at++] = toByte(static_cast<double>(bulges));
                noise.texels[at++] = toByte(((static_cast<double>(soft) - 0.5) * 1.5) + 0.5);
            }
        }
    });
    return noise;
}

}  // namespace StarshipSimulator
