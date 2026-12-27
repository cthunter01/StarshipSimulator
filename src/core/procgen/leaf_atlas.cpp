#include "StarshipSimulator/core/procgen/leaf_atlas.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator
{

namespace
{

constexpr std::uint32_t kSmallestTile = 4;     // texels: mips stop before tiles run together
constexpr double        kMargin       = 0.03;  // of a tile, kept clear round its edge

/// One texel while a tile is being drawn.
struct Texel
{
    float light = 0.6F;  // the leaf's lightness, or 0 on a twig
    Vec2f lean{0.0F};
    float cover = 0.0F;
};

/// How one kind of leaf is cut.
struct LeafCut
{
    double length = 0.1;   // of the tile
    double width  = 0.5;   // of its length, both halves together
    double blunt  = 1.0;   // below 1 the leaf is widest toward its tip, above 1 toward its stalk
    double full   = 0.75;  // the outline's power: small values fill the leaf out, 1 points it
    double lobes  = 0.0;   // how deeply its edge is lobed
    double fold   = 0.35;  // how far its halves fold up along the midrib
};

/// A canvas one tile large. Coordinates run 0..1 to the right (x) and up from the twig (y).
class Canvas
{
public:
    explicit Canvas(std::uint32_t size)
      : size_(size), texels_(static_cast<std::size_t>(size) * size)
    {
    }

    /// A twig: a tapering line from a to b.
    void twig(const Vec2d& a, const Vec2d& b, double r0, double r1)
    {
        const double reach = std::max(r0, r1) + (2.0 / size_);
        const Vec2d  ab    = b - a;
        const double along = std::max(glm::dot(ab, ab), 1e-12);
        forEach(glm::min(a, b) - Vec2d(reach), glm::max(a, b) + Vec2d(reach),
                [&](const Vec2d& p, Texel& texel) {
                    const double t      = std::clamp(glm::dot(p - a, ab) / along, 0.0, 1.0);
                    const double radius = std::max(glm::mix(r0, r1, t), 0.6 / size_);
                    const double off    = glm::distance(p, a + (ab * t));
                    const auto   cover  = coverage(radius - off);
                    if (cover > 0.5F)
                    {
                        const Vec2d side = glm::normalize(Vec2d(ab.y, -ab.x));
                        texel.light      = 0.0F;
                        texel.lean       = Vec2f(side * glm::dot(p - a, side) / radius);
                    }
                    texel.cover = std::max(texel.cover, cover);
                });
    }

    /// A leaf from its stalk at `base` along the unit vector `along`; `lean` tips its face and
    /// `light` is how pale it is.
    void leaf(const Vec2d& base, const Vec2d& along, const LeafCut& cut, double size, double squash,
              const Vec2d& lean, double light)
    {
        const double length = cut.length * size;
        const double half   = 0.5 * cut.width * length * squash;
        const Vec2d  tip    = base + (along * length);
        const Vec2d  across(along.y, -along.x);
        const double reach = half + (0.02 * size);
        const Vec2d  low   = glm::min(base, tip) - Vec2d(reach);
        const Vec2d  high  = glm::max(base, tip) + Vec2d(reach);
        // What lies under a leaf is in its shade: a soft dark halo, a little down the tile.
        const double halo = 0.10 * length;
        forEach(low - Vec2d(halo), high + Vec2d(halo), [&](const Vec2d& p, Texel& texel) {
            const double inside =
                distanceIn(p + Vec2d(0.0, 0.5 * halo), base, along, cut, length, half);
            const double shade = glm::smoothstep(-halo, halo, inside);
            texel.light *= static_cast<float>(1.0 - (0.45 * shade));
        });
        forEach(low, high, [&](const Vec2d& p, Texel& texel) {
            const double inside = distanceIn(p, base, along, cut, length, half);
            const float  cover  = coverage(inside);
            if (cover > 0.5F)
            {
                const double u    = glm::dot(p - base, along) / length;
                const double v    = glm::dot(p - base, across) / std::max(half, 1e-6);
                const double vein = std::cos(2.0 * kPi * ((u * 7.0) + std::abs(v * 1.6)));
                const double rib  = 1.0 - glm::smoothstep(0.03, 0.10, std::abs(v));
                const double shade =
                    light * (0.94 + (0.06 * vein) + (0.16 * rib)) * glm::mix(0.88, 1.06, u);
                texel.light = static_cast<float>(std::clamp(shade, 0.25, 1.0));
                texel.lean  = Vec2f(lean + (across * cut.fold * std::clamp(3.0 * v, -1.0, 1.0)) +
                                    (along * 0.10 * vein));
            }
            texel.cover = std::max(texel.cover, cover);
        });
    }

    /// A needle: a thin line, pale along its length.
    void needle(const Vec2d& a, const Vec2d& b, double radius, const Vec2d& lean, double light)
    {
        const double reach = radius + (1.5 / size_);
        const Vec2d  ab    = b - a;
        const double along = std::max(glm::dot(ab, ab), 1e-12);
        forEach(glm::min(a, b) - Vec2d(reach), glm::max(a, b) + Vec2d(reach),
                [&](const Vec2d& p, Texel& texel) {
                    const double t     = std::clamp(glm::dot(p - a, ab) / along, 0.0, 1.0);
                    const double off   = glm::distance(p, a + (ab * t));
                    const float  cover = coverage((radius * (1.0 - (0.5 * t))) - off);
                    if (cover > 0.4F)
                    {
                        texel.light = static_cast<float>(light * glm::mix(0.8, 1.1, t));
                        texel.lean  = Vec2f(lean);
                    }
                    texel.cover = std::max(texel.cover, cover);
                });
    }

    /// Puts everything drawn so far into the shade, as leaves behind the ones drawn next.
    void pushBack()
    {
        for (Texel& texel : texels_)
        {
            texel.light *= 0.62F;
        }
    }

    [[nodiscard]] const std::vector<Texel>& texels() const { return texels_; }

private:
    [[nodiscard]] float coverage(double inside) const
    {
        return static_cast<float>(std::clamp((inside * size_) + 0.5, 0.0, 1.0));
    }

    /// How far inside the leaf's outline a point lies (tile units; negative outside).
    [[nodiscard]] static double distanceIn(const Vec2d& p, const Vec2d& base, const Vec2d& along,
                                           const LeafCut& cut, double length, double half)
    {
        const double u = glm::dot(p - base, along) / length;
        const double v = std::abs(glm::dot(p - base, Vec2d(along.y, -along.x)));
        if (u <= 0.0 || u >= 1.0)
        {
            return -std::max({v, -u * length, (u - 1.0) * length}) - 1e-3;
        }
        const double outline = std::pow(std::sin(kPi * std::pow(u, cut.blunt)), cut.full);
        const double lobes   = 1.0 - (cut.lobes * (0.5 + (0.5 * std::cos(2.0 * kPi * u * 4.0))));
        return (half * outline * lobes) - v;
    }

    /// Visits the texels in a rectangle that lie clear of the tile's margin.
    template <typename Visit>
    void forEach(const Vec2d& low, const Vec2d& high, const Visit& visit)
    {
        const auto last  = static_cast<double>(size_ - 1);
        const auto texel = [&](double t) {
            return static_cast<std::uint32_t>(
                std::clamp(std::clamp(t, kMargin, 1.0 - kMargin) * size_, 0.0, last));
        };
        for (std::uint32_t y = texel(low.y); y <= texel(high.y); ++y)
        {
            for (std::uint32_t x = texel(low.x); x <= texel(high.x); ++x)
            {
                visit(Vec2d(x + 0.5, y + 0.5) / static_cast<double>(size_),
                      texels_[(static_cast<std::size_t>(y) * size_) + x]);
            }
        }
    }

    std::uint32_t      size_;
    std::vector<Texel> texels_;
};

Vec2d turned(const Vec2d& v, double angle)
{
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {(v.x * c) - (v.y * s), (v.x * s) + (v.y * c)};
}

/// One leaf on a twig, with everything about it that varies.
void addLeaf(Canvas& canvas, SplitMix64& random, const Vec2d& base, const Vec2d& along,
             const LeafCut& cut)
{
    const double size   = random.uniform(0.70, 1.15);
    const double squash = random.uniform(0.45, 1.0);  // seen part edge on
    const double light  = random.uniform(0.45, 0.95);
    const double turn   = random.uniform(-0.35, 0.35);
    const double leanX  = random.uniform(-0.55, 0.55);
    const double leanY  = random.uniform(-0.55, 0.55);
    canvas.leaf(base, turned(along, turn), cut, size, squash, Vec2d(leanX, leanY), light);
}

/// Leaves strung along a twig on alternating sides, and one at its end.
void leafyTwig(Canvas& canvas, SplitMix64& random, const Vec2d& from, const Vec2d& to,
               const LeafCut& cut, double spacing, double angle, double thickness)
{
    canvas.twig(from, to, thickness, 0.5 * thickness);
    const double length = glm::distance(from, to);
    const Vec2d  along  = (to - from) / std::max(length, 1e-6);
    const int    count  = std::max(1, static_cast<int>(length / spacing));
    for (int i = 0; i < count; ++i)
    {
        const double t    = (i + 0.35) / count;
        const double side = i % 2 == 0 ? 1.0 : -1.0;
        const double open = angle * random.uniform(0.75, 1.2);
        addLeaf(canvas, random, glm::mix(from, to, t), turned(along, side * open), cut);
    }
    addLeaf(canvas, random, to, along, cut);
}

/// A broadleaf's spray: a main twig with side twigs, all in leaf.
void drawBroadSpray(Canvas& canvas, SplitMix64& random, const LeafCut& cut, int sides,
                    double spacing, double spread, double thickness)
{
    Vec2d        at(0.5, 0.0);
    Vec2d        along(0.0, 1.0);
    const double step = 0.70 / sides;
    for (int i = 0; i < sides; ++i)
    {
        const double bend = random.uniform(-0.16, 0.16);
        along             = glm::normalize(turned(along, bend) + Vec2d((0.5 - at.x) * 0.5, 0.0));
        const Vec2d next  = at + (along * step);
        canvas.twig(at, next, thickness * (1.0 - (0.08 * i)), thickness * (0.92 - (0.08 * i)));
        for (const double side : {1.0, -1.0})
        {
            const double t      = (i + 0.5) / sides;
            const double length = glm::mix(0.42, 0.22, t) * random.uniform(0.75, 1.15);
            const double open   = spread * random.uniform(0.75, 1.15);
            const Vec2d  way    = turned(along, side * open);
            const double from   = random.uniform(0.0, 0.8);
            const Vec2d  start  = glm::mix(at, next, from);
            leafyTwig(canvas, random, start, start + (way * length), cut, spacing, 0.9,
                      0.6 * thickness);
        }
        at = next;
    }
    leafyTwig(canvas, random, at, at + (along * 0.12), cut, spacing, 0.8, 0.5 * thickness);
}

/// A curtain of hanging twigs (the tile's top is the way they hang).
void drawHangingSpray(Canvas& canvas, SplitMix64& random, const LeafCut& cut, int twigs,
                      double spacing, double angle)
{
    canvas.twig(Vec2d(0.5, 0.0), Vec2d(0.12, 0.10), 0.006, 0.004);
    canvas.twig(Vec2d(0.5, 0.0), Vec2d(0.88, 0.10), 0.006, 0.004);
    for (int i = 0; i < twigs; ++i)
    {
        const double x      = 0.10 + (0.80 * (i + random.uniform(0.15, 0.85)) / twigs);
        const double y      = 0.02 + (0.20 * std::abs(x - 0.5));
        double       length = random.uniform(0.50, 0.92);
        Vec2d        at(x, y);
        Vec2d        along(0.0, 1.0);
        while (length > 0.0)
        {
            const double sway = random.uniform(-0.12, 0.12);
            along             = glm::normalize(turned(along, sway) + Vec2d(0.0, 0.25));
            const Vec2d next  = at + (along * 0.16);
            leafyTwig(canvas, random, at, next, cut, spacing, angle, 0.0028);
            at = next;
            length -= 0.16;
        }
    }
}

/// A shoot of short needles along a line.
void needledShoot(Canvas& canvas, SplitMix64& random, const Vec2d& from, const Vec2d& to,
                  double needle, double light)
{
    const double length = glm::distance(from, to);
    const Vec2d  along  = (to - from) / std::max(length, 1e-6);
    const int    count  = static_cast<int>(length / 0.0042);
    canvas.twig(from, to, 0.0045, 0.0025);
    for (int i = 0; i < count; ++i)
    {
        const double t     = random.uniform();
        const double side  = i % 2 == 0 ? 1.0 : -1.0;
        const double open  = random.uniform(0.35, 1.05);
        const double reach = needle * random.uniform(0.7, 1.1) * (1.0 - (0.35 * t));
        const double tone  = light * random.uniform(0.7, 1.15);
        const Vec2d  way   = turned(along, side * open);
        const Vec2d  base  = glm::mix(from, to, t);
        canvas.needle(base, base + (way * reach), 0.0027, way * 0.55 * side, tone);
    }
}

/// A spruce's branch seen from above: a spine with shoots either side, longest near the trunk.
void drawSpruceSpray(Canvas& canvas, SplitMix64& random)
{
    const Vec2d spine0(0.5, 0.0);
    const Vec2d spine1(0.5 + random.uniform(-0.05, 0.05), 0.95);
    canvas.twig(spine0, spine1, 0.010, 0.004);
    constexpr int kShoots = 13;
    for (int i = 0; i < kShoots; ++i)
    {
        const double t = (i + 0.4) / kShoots;
        for (const double side : {1.0, -1.0})
        {
            const double open   = random.uniform(0.75, 1.0);
            const double length = 0.47 * std::pow(1.0 - t, 0.62) * random.uniform(0.50, 1.12);
            const double light  = random.uniform(0.40, 0.75);
            const Vec2d  base   = glm::mix(spine0, spine1, t);
            const Vec2d  way    = turned(Vec2d(0.0, 1.0), side * open);
            needledShoot(canvas, random, base, base + (way * length), 0.027, light);
            if (length > 0.20)
            {
                const Vec2d fork = base + (way * length * 0.55);
                needledShoot(canvas, random, fork,
                             fork + (turned(way, -side * 0.55) * length * 0.42), 0.024,
                             light * 1.1);
            }
        }
    }
    needledShoot(canvas, random, glm::mix(spine0, spine1, 0.6), spine1, 0.03, 0.7);
}

/// A pine's branch end: tufts of long needles at the ends of a few bare twigs.
void drawPineSpray(Canvas& canvas, SplitMix64& random)
{
    constexpr int kTufts = 6;
    for (int i = 0; i < kTufts; ++i)
    {
        const double lean = -1.05 + (2.1 * (i + 0.5) / kTufts) + random.uniform(-0.1, 0.1);
        const double far  = random.uniform(0.34, 0.78) * (1.0 - (0.22 * std::abs(lean)));
        const Vec2d  way  = turned(Vec2d(0.0, 1.0), lean);
        const Vec2d  end  = Vec2d(0.5, 0.02) + (way * far);
        canvas.twig(Vec2d(0.5, 0.02), end, 0.009, 0.005);
        const double light = random.uniform(0.45, 0.8);
        for (int k = 0; k < 105; ++k)
        {
            const double back  = random.uniform(-0.13, 0.04);
            const double open  = random.uniform(-1.35, 1.35);
            const double reach = random.uniform(0.07, 0.155);
            const double tone  = light * random.uniform(0.65, 1.2);
            const Vec2d  out   = turned(way, open);
            const Vec2d  base  = end + (way * back);
            canvas.needle(base, base + (out * reach), 0.0026, out * 0.6, tone);
        }
    }
}

void drawLayer(Canvas& canvas, SplitMix64& random, LeafSpray spray)
{
    switch (spray)
    {
        case LeafSpray::OAK:
            drawBroadSpray(canvas, random,
                           {.length = 0.120,
                            .width  = 0.62,
                            .blunt  = 1.25,
                            .full   = 0.70,
                            .lobes  = 0.30,
                            .fold   = 0.30},
                           5, 0.040, 0.95, 0.007);
            break;
        case LeafSpray::BIRCH:
            drawHangingSpray(canvas, random,
                             {.length = 0.066,
                              .width  = 0.76,
                              .blunt  = 0.70,
                              .full   = 0.85,
                              .lobes  = 0.0,
                              .fold   = 0.30},
                             7, 0.036, 0.95);
            break;
        case LeafSpray::WILLOW:
            drawHangingSpray(canvas, random,
                             {.length = 0.120,
                              .width  = 0.17,
                              .blunt  = 0.85,
                              .full   = 0.80,
                              .lobes  = 0.0,
                              .fold   = 0.45},
                             8, 0.028, 0.55);
            break;
        case LeafSpray::SPRUCE:
            drawSpruceSpray(canvas, random);
            break;
        case LeafSpray::PINE:
            drawPineSpray(canvas, random);
            break;
        case LeafSpray::POPLAR:
            drawBroadSpray(canvas, random,
                           {.length = 0.085,
                            .width  = 0.95,
                            .blunt  = 0.65,
                            .full   = 0.80,
                            .lobes  = 0.0,
                            .fold   = 0.25},
                           6, 0.038, 0.70, 0.006);
            break;
        case LeafSpray::ALDER:
            drawBroadSpray(canvas, random,
                           {.length = 0.092,
                            .width  = 0.88,
                            .blunt  = 1.10,
                            .full   = 0.60,
                            .lobes  = 0.0,
                            .fold   = 0.25},
                           5, 0.042, 0.95, 0.006);
            break;
        case LeafSpray::BUSH:
            drawBroadSpray(canvas, random,
                           {.length = 0.066,
                            .width  = 0.70,
                            .blunt  = 1.0,
                            .full   = 0.70,
                            .lobes  = 0.18,
                            .fold   = 0.30},
                           6, 0.028, 1.05, 0.005);
            break;
    }
}

std::vector<Texel> drawTile(LeafSpray spray, std::size_t drawing, std::uint32_t size)
{
    Canvas     canvas(size);
    SplitMix64 random(hashSeed(0x1EAF, (static_cast<std::uint64_t>(spray) * 8) + drawing));
    // Two layers: the spray itself, and another in its shade behind it.
    drawLayer(canvas, random, spray);
    canvas.pushBack();
    drawLayer(canvas, random, spray);
    return canvas.texels();
}

std::uint8_t toByte(double value)
{
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
}

/// The next mip of a square RGBA image: colours averaged by coverage, so what shows through the
/// gaps does not bleed into the leaves.
std::vector<std::uint8_t> halved(const std::vector<std::uint8_t>& from, std::uint32_t size)
{
    const std::uint32_t       half = size / 2;
    std::vector<std::uint8_t> to(static_cast<std::size_t>(half) * half * 4);
    for (std::uint32_t y = 0; y < half; ++y)
    {
        for (std::uint32_t x = 0; x < half; ++x)
        {
            Vec3d  colour(0.0);
            double weight = 0.0;
            double cover  = 0.0;
            for (const std::size_t k : {0U, 1U, 2U, 3U})
            {
                const std::size_t row    = (std::size_t{2} * y) + (k / 2);
                const std::size_t column = (std::size_t{2} * x) + (k % 2);
                const std::size_t i      = ((row * size) + column) * 4;
                const double      a      = from[i + 3] / 255.0;
                colour += (a + 0.002) * Vec3d(from[i], from[i + 1], from[i + 2]) / 255.0;
                weight += a + 0.002;
                cover += 0.25 * a;
            }
            const std::size_t i = ((static_cast<std::size_t>(y) * half) + x) * 4;
            to[i]               = toByte(colour.x / weight);
            to[i + 1]           = toByte(colour.y / weight);
            to[i + 2]           = toByte(colour.z / weight);
            to[i + 3]           = toByte(cover);
        }
    }
    return to;
}

/// A square part of an image, one tile of it.
struct TileArea
{
    std::uint32_t imageSize = 0;
    std::uint32_t x0        = 0;
    std::uint32_t y0        = 0;
    std::uint32_t side      = 0;
};

/// How many of a tile's texels have each alpha.
std::array<std::size_t, 256> alphaCounts(const std::vector<std::uint8_t>& image,
                                         const TileArea&                  area)
{
    std::array<std::size_t, 256> counts{};
    for (std::uint32_t y = area.y0; y < area.y0 + area.side; ++y)
    {
        for (std::uint32_t x = area.x0; x < area.x0 + area.side; ++x)
        {
            ++counts.at(image[(((static_cast<std::size_t>(y) * area.imageSize) + x) * 4) + 3]);
        }
    }
    return counts;
}

/// The share of a tile at or over the 0.5 threshold.
double coveredShare(const std::vector<std::uint8_t>& image, const TileArea& area)
{
    const std::array<std::size_t, 256> counts  = alphaCounts(image, area);
    std::size_t                        covered = 0;
    for (std::size_t a = 128; a < counts.size(); ++a)
    {
        covered += counts.at(a);
    }
    return static_cast<double>(covered) / (static_cast<double>(area.side) * area.side);
}

/// Rescales a tile's alpha so that it covers `target` of itself at the threshold.
void keepCoverage(std::vector<std::uint8_t>& image, const TileArea& area, double target)
{
    // The alpha that `target` of the texels reach becomes the threshold.
    const std::array<std::size_t, 256> counts = alphaCounts(image, area);
    const double                       want   = target * area.side * area.side;
    double                             above  = 0.0;
    std::size_t                        level  = 255;
    while (level > 16 && above + static_cast<double>(counts.at(level)) < want)
    {
        above += static_cast<double>(counts.at(level));
        --level;
    }
    const double scale = 127.5 / static_cast<double>(level);
    for (std::uint32_t y = area.y0; y < area.y0 + area.side; ++y)
    {
        for (std::uint32_t x = area.x0; x < area.x0 + area.side; ++x)
        {
            const std::size_t i = (((static_cast<std::size_t>(y) * area.imageSize) + x) * 4) + 3;
            image[i]            = toByte(image[i] * scale / 255.0);
        }
    }
}

}  // namespace

LeafTile leafTile(LeafSpray spray, std::size_t drawing)
{
    const std::size_t index = (static_cast<std::size_t>(spray) * kSprayDrawings) + drawing;
    const double      side  = 1.0 / kLeafTilesAcross;
    const std::size_t row   = index / kLeafTilesAcross;
    return {.corner = Vec2d(static_cast<double>(index % kLeafTilesAcross) * side,
                            static_cast<double>(row) * side),
            .side   = side};
}

LeafAtlas makeLeafAtlas(std::uint32_t tileSize, unsigned threads)
{
    constexpr std::size_t           kTiles = kLeafSprayCount * kSprayDrawings;
    std::vector<std::vector<Texel>> tiles(kTiles);
    std::atomic<std::size_t>        next{0};
    const auto                      work = [&] {
        for (std::size_t i = next++; i < kTiles; i = next++)
        {
            tiles[i] =
                drawTile(static_cast<LeafSpray>(i / kSprayDrawings), i % kSprayDrawings, tileSize);
        }
    };
    {
        const unsigned count =
            threads > 0 ? threads : std::max(1U, std::thread::hardware_concurrency());
        std::vector<std::jthread> workers;
        for (unsigned t = 1; t < std::min<unsigned>(count, kTiles); ++t)
        {
            workers.emplace_back(work);
        }
        work();
    }

    LeafAtlas atlas;
    atlas.size = tileSize * kLeafTilesAcross;
    std::vector<std::uint8_t> image(static_cast<std::size_t>(atlas.size) * atlas.size * 4);
    std::vector<double>       covered(kTiles);
    for (std::size_t i = 0; i < kTiles; ++i)
    {
        const std::size_t x0 = (i % kLeafTilesAcross) * tileSize;
        const std::size_t y0 = (i / kLeafTilesAcross) * tileSize;
        for (std::uint32_t y = 0; y < tileSize; ++y)
        {
            for (std::uint32_t x = 0; x < tileSize; ++x)
            {
                // Drawn from the twig up; the texture's rows run from the top down.
                const Texel& texel =
                    tiles[i][(static_cast<std::size_t>(tileSize - 1 - y) * tileSize) + x];
                const std::size_t out = (((y0 + y) * atlas.size) + x0 + x) * 4;
                image[out]            = toByte(static_cast<double>(texel.light));
                image[out + 1]        = toByte(0.5 + (0.5 * static_cast<double>(texel.lean.x)));
                image[out + 2]        = toByte(0.5 + (0.5 * static_cast<double>(texel.lean.y)));
                image[out + 3]        = toByte(static_cast<double>(texel.cover));
            }
        }
        covered[i] = coveredShare(image, {.imageSize = atlas.size,
                                          .x0        = static_cast<std::uint32_t>(x0),
                                          .y0        = static_cast<std::uint32_t>(y0),
                                          .side      = tileSize});
    }
    atlas.mips.push_back(std::move(image));
    std::vector<std::uint8_t> plain = atlas.mips.front();
    for (std::uint32_t tile = tileSize / 2; tile >= kSmallestTile; tile /= 2)
    {
        plain                          = halved(plain, tile * 2 * kLeafTilesAcross);
        std::vector<std::uint8_t> kept = plain;
        for (std::uint32_t i = 0; i < kTiles; ++i)
        {
            keepCoverage(kept,
                         {.imageSize = tile * kLeafTilesAcross,
                          .x0        = (i % kLeafTilesAcross) * tile,
                          .y0        = (i / kLeafTilesAcross) * tile,
                          .side      = tile},
                         covered[i]);
        }
        atlas.mips.push_back(std::move(kept));
    }
    return atlas;
}

}  // namespace StarshipSimulator
