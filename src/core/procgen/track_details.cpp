#include "StarshipSimulator/core/procgen/track_details.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/MeshWriter.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/quality_level.h"

namespace StarshipSimulator
{

namespace
{

using namespace transit_material;  // NOLINT(google-build-using-namespace): the names, just here

constexpr Vec3d kX(1.0, 0.0, 0.0);
constexpr Vec3d kY(0.0, 1.0, 0.0);
constexpr Vec3d kZ(0.0, 0.0, 1.0);

/// One face of a stone.
struct Facet
{
    std::array<Vec3d, 3> corners;
    Vec3d                normal{0.0, 0.0, 1.0};
};

/// The triangle through three of the points as a face of their hull, if it is one: all the others
/// lie to one side of it.
std::optional<Facet> hullFace(const std::vector<Vec3d>& points, std::size_t a, std::size_t b,
                              std::size_t c)
{
    Vec3d        normal = glm::cross(points[b] - points[a], points[c] - points[a]);
    const double size   = glm::length(normal);
    if (size < 1e-12)
    {
        return std::nullopt;
    }
    normal /= size;
    bool above = false;
    bool below = false;
    for (std::size_t other = 0; other < points.size(); ++other)
    {
        if (other != a && other != b && other != c)
        {
            const bool up = glm::dot(points[other] - points[a], normal) > 0.0;
            above         = above || up;
            below         = below || !up;
        }
    }
    if (above && below)
    {
        return std::nullopt;
    }
    return Facet{.corners = {points[a], points[b], points[c]}, .normal = above ? -normal : normal};
}

/// A broken stone about its own middle: the hull of a block whose corners have been knocked about,
/// flat faces and sharp edges as a crusher leaves them. `half` is about half its size.
std::vector<Facet> breakStone(SplitMix64& rng, double half)
{
    const double         flat = rng.uniform(0.55, 0.85);
    const double         slim = rng.uniform(0.70, 1.0);
    std::array<Vec3d, 3> axes{kX, kY, kZ};
    {
        const double turn  = rng.uniform(0.0, 2.0 * kPi);
        const double tip   = rng.uniform(-0.55, 0.55);
        const double lean  = rng.uniform(-0.55, 0.55);
        const Mat3d  spin  = Mat3d(glm::rotate(Mat4d(1.0), turn, kZ));
        const Mat3d  tilt  = Mat3d(glm::rotate(Mat4d(1.0), tip, kX));
        const Mat3d  tilt2 = Mat3d(glm::rotate(Mat4d(1.0), lean, kY));
        const Mat3d  all   = spin * tilt * tilt2;
        axes               = {all[0], all[1], all[2]};
    }
    std::vector<Vec3d>      points;
    constexpr std::uint32_t kCorners = 10;
    for (std::uint32_t k = 0; k < kCorners; ++k)
    {
        // The corners of a block, each cut or pulled its own way; the last two are anywhere.
        const double jx = rng.uniform(0.45, 1.05);
        const double jy = rng.uniform(0.45, 1.05);
        const double jz = rng.uniform(0.50, 1.05);
        const double ax = rng.uniform(-1.0, 1.0);
        const double ay = rng.uniform(-1.0, 1.0);
        Vec3d p((k & 1U) != 0U ? jx : -jx, (k & 2U) != 0U ? jy : -jy, (k & 4U) != 0U ? jz : -jz);
        if (k >= 8)
        {
            p = Vec3d(ax, ay, k == 8 ? 1.05 : -1.05);
        }
        points.push_back((axes[0] * (p.x * half)) + (axes[1] * (p.y * half * slim)) +
                         (axes[2] * (p.z * half * flat)));
    }
    std::vector<Facet> facets;
    for (std::size_t a = 0; a < points.size(); ++a)
    {
        for (std::size_t b = a + 1; b < points.size(); ++b)
        {
            for (std::size_t c = b + 1; c < points.size(); ++c)
            {
                if (const auto face = hullFace(points, a, b, c))
                {
                    facets.push_back(*face);
                }
            }
        }
    }
    return facets;
}

/// The relief while it is being heaped up.
struct Heap
{
    std::uint32_t              size = 0;
    std::vector<float>         height;  // metres, 0 the highest
    std::vector<Vec3f>         normal;
    std::vector<std::uint16_t> stone;

    explicit Heap(std::uint32_t of)
      : size(of),
        height(static_cast<std::size_t>(of) * of, static_cast<float>(-kStoneReliefM)),
        normal(static_cast<std::size_t>(of) * of, Vec3f(0.0F, 0.0F, 1.0F)),
        stone(static_cast<std::size_t>(of) * of, 0)
    {
    }

    [[nodiscard]] std::size_t at(std::int64_t x, std::int64_t y) const
    {
        const auto n = static_cast<std::int64_t>(size);
        return static_cast<std::size_t>(((((y % n) + n) % n) * n) + (((x % n) + n) % n));
    }

    /// Lays one face down, where it is higher than what is there.
    void lay(const Facet& facet, const Vec3d& middle, std::uint16_t number)
    {
        if (facet.normal.z < 0.05)
        {
            return;
        }
        const double         perM = size / kStoneTileM;
        std::array<Vec2d, 3> p{};
        for (std::size_t i = 0; i < 3; ++i)
        {
            p.at(i) = Vec2d(facet.corners.at(i) + middle) * perM;
        }
        const Vec2d  low  = glm::floor(glm::min(p[0], glm::min(p[1], p[2])));
        const Vec2d  high = glm::ceil(glm::max(p[0], glm::max(p[1], p[2])));
        const double area =
            ((p[1].x - p[0].x) * (p[2].y - p[0].y)) - ((p[1].y - p[0].y) * (p[2].x - p[0].x));
        if (std::abs(area) < 1e-9)
        {
            return;
        }
        const double top = glm::dot(facet.corners[0] + middle, facet.normal) / facet.normal.z;
        const Vec2d  fall(facet.normal.x / (facet.normal.z * perM),
                          facet.normal.y / (facet.normal.z * perM));
        for (auto y = static_cast<std::int64_t>(low.y); y <= static_cast<std::int64_t>(high.y); ++y)
        {
            for (auto x = static_cast<std::int64_t>(low.x); x <= static_cast<std::int64_t>(high.x);
                 ++x)
            {
                const Vec2d q(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
                const auto  side = [&](const Vec2d& a, const Vec2d& b) {
                    return (((b.x - a.x) * (q.y - a.y)) - ((b.y - a.y) * (q.x - a.x))) / area;
                };
                if (side(p[0], p[1]) < 0.0 || side(p[1], p[2]) < 0.0 || side(p[2], p[0]) < 0.0)
                {
                    continue;
                }
                const auto        z     = static_cast<float>(top - glm::dot(fall, q));
                const std::size_t index = at(x, y);
                if (z > height[index])
                {
                    height[index] = z;
                    normal[index] = Vec3f(facet.normal);
                    stone[index]  = number;
                }
            }
        }
    }
};

std::uint8_t toByte(double unit)
{
    return static_cast<std::uint8_t>(std::clamp((unit * 255.0) + 0.5, 0.0, 255.0));
}

/// A stone lying loose: its faces, with uv the stone's own number and how far above the bed.
void addStone(MeshWriter& mesh, SplitMix64& rng, const Vec3d& at, double half, double bedY)
{
    const double number = rng.uniform();
    for (const Facet& facet : breakStone(rng, half))
    {
        // Broken stones are made with z up; here y is.
        const auto                 up = [](const Vec3d& v) { return Vec3d(v.x, v.z, -v.y); };
        const std::array<Vec3d, 3> corners{at + up(facet.corners[0]), at + up(facet.corners[1]),
                                           at + up(facet.corners[2])};
        const Vec3d                normal = up(facet.normal);
        if (normal.y < -0.35)
        {
            continue;  // it lies on that one
        }
        mesh.triangle(corners, normal,
                      {Vec2d(number, corners[0].y - bedY), Vec2d(number, corners[1].y - bedY),
                       Vec2d(number, corners[2].y - bedY)},
                      kLooseStone);
    }
}

/// An upright drum: a screw's head or a washer, with `sides` flats.
void addStud(MeshWriter& mesh, const Vec3d& foot, const Vec3d& up, double radius, double height,
             int sides, std::uint32_t material)
{
    const Vec3d u = glm::normalize(glm::cross(up, std::abs(up.y) > 0.5 ? kZ : kY));
    const Vec3d v = glm::cross(up, u);
    for (int k = 0; k < sides; ++k)
    {
        const double a   = 2.0 * kPi * k / sides;
        const double b   = 2.0 * kPi * (k + 1) / sides;
        const Vec3d  p   = ((u * std::cos(a)) + (v * std::sin(a))) * radius;
        const Vec3d  q   = ((u * std::cos(b)) + (v * std::sin(b))) * radius;
        const Vec3d  top = foot + (up * height);
        mesh.quad({foot + p, foot + q, top + q, top + p}, glm::normalize(p + q),
                  {Vec2d(0.0), Vec2d(0.02, 0.0), Vec2d(0.02, height), Vec2d(0.0, height)},
                  material);
        mesh.triangle({top, top + p, top + q}, up,
                      {Vec2d(0.0, height), Vec2d(0.02, height), Vec2d(0.02, height)}, material);
    }
}

/// How high above its middle a stone comes.
double topOf(const std::vector<Facet>& stone)
{
    double top = 0.0;
    for (const Facet& facet : stone)
    {
        for (const Vec3d& corner : facet.corners)
        {
            top = std::max(top, corner.z);
        }
    }
    return top;
}

/// The heap as a picture: which way it leans, how high it is and which stone it is.
StoneRelief reliefOf(const Heap& heap)
{
    StoneRelief relief{.size = heap.size, .pixels = {}};
    relief.pixels.resize(heap.height.size() * 4);
    for (std::uint32_t y = 0; y < heap.size; ++y)
    {
        for (std::uint32_t x = 0; x < heap.size; ++x)
        {
            const std::size_t here = heap.at(x, y);
            // Its edges are chipped, not knife-sharp: they lean both ways for a pixel or so.
            Vec3f lean = heap.normal[here] * 2.0F;
            for (const auto& [dx, dy] :
                 {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}})
            {
                const std::size_t beside =
                    heap.at(static_cast<std::int64_t>(x) + dx, static_cast<std::int64_t>(y) + dy);
                if (heap.stone[beside] == heap.stone[here])
                {
                    lean += heap.normal[beside];
                }
            }
            lean                 = glm::normalize(lean);
            const std::size_t p  = here * 4;
            relief.pixels[p]     = toByte(0.5 + (0.5 * static_cast<double>(lean.x)));
            relief.pixels[p + 1] = toByte(0.5 + (0.5 * static_cast<double>(lean.y)));
            relief.pixels[p + 2] =
                toByte(1.0 + (static_cast<double>(heap.height[here]) / kStoneReliefM));
            relief.pixels[p + 3] =
                static_cast<std::uint8_t>(hashSeed(17, heap.stone[here]) & 0xFFU);
        }
    }
    return relief;
}

}  // namespace

TrackReach trackReach(QualityLevel level)
{
    constexpr TrackReach kStandard{};
    const auto           scaled = [&](double by) {
        return TrackReach{.sleeperShapeM = kStandard.sleeperShapeM * by,
                          .fasteningsM   = kStandard.fasteningsM * by,
                          .looseStonesM  = kStandard.looseStonesM * by,
                          .trueBogiesM   = kStandard.trueBogiesM * by};
    };
    switch (level)
    {
        case QualityLevel::LIGHTER:
            return scaled(0.6);
        case QualityLevel::STANDARD:
            return kStandard;
        case QualityLevel::HIGH:
            return scaled(2.0);
    }
    return kStandard;
}

StoneRelief makeStoneRelief(std::uint32_t size)
{
    Heap          heap(size);
    SplitMix64    rng(0x5700E5U);
    std::uint16_t number = 1;
    // Three layers, each sunk between the stones of the one above: large ones at the top, then
    // more of them where those leave gaps, then chips. A jittered grid keeps them evenly spread.
    struct Layer
    {
        double step;
        double least;
        double most;
        double top;     // where the highest point of a stone comes, at most
        double spread;  // and how much lower it may be
    };
    constexpr std::array<Layer, 3> kLayers{
        {{.step = 0.047, .least = 0.023, .most = 0.034, .top = 0.0, .spread = 0.017},
         {.step = 0.040, .least = 0.020, .most = 0.030, .top = -0.014, .spread = 0.012},
         {.step = 0.020, .least = 0.008, .most = 0.013, .top = -0.024, .spread = 0.012}}};
    for (const Layer& layer : kLayers)
    {
        const int    across = static_cast<int>(std::lround(kStoneTileM / layer.step));
        const double step   = kStoneTileM / across;
        for (int row = 0; row < across; ++row)
        {
            for (int column = 0; column < across; ++column)
            {
                const double jx   = rng.uniform(-0.42, 0.42);
                const double jy   = rng.uniform(-0.42, 0.42);
                const double half = rng.uniform(layer.least, layer.most);
                const double low  = rng.uniform(0.0, layer.spread);
                const auto   mine = breakStone(rng, half);
                const Vec3d  middle((column + 0.5 + jx) * step, (row + 0.5 + jy) * step,
                                    layer.top - low - topOf(mine));
                for (const Facet& facet : mine)
                {
                    heap.lay(facet, middle, number);
                }
                number = static_cast<std::uint16_t>(number + 1);
            }
        }
    }
    return reliefOf(heap);
}

const StoneRelief& stoneRelief()
{
    static const StoneRelief kRelief = makeStoneRelief();
    return kRelief;
}

CpuMesh buildCribStones(int variant)
{
    MeshWriter mesh(Vec3d(0.0));
    SplitMix64 rng(hashSeed(0xC21B, static_cast<std::uint64_t>(variant)));
    for (int k = 0; k < 46; ++k)
    {
        const double x    = rng.uniform(-1.24, 1.24);
        const double z    = rng.uniform(0.16, kSleeperStepM - 0.16);
        const double half = rng.uniform(0.014, 0.029);
        const double sunk = rng.uniform(-0.9, 0.25);
        // Not under the rails, where the feet of the men who packed them went.
        if (std::abs(std::abs(x) - (0.5 * kRailGaugeM)) > 0.085)
        {
            addStone(mesh, rng, Vec3d(x, kStonesTopM + (half * sunk), z), half, kStonesTopM);
        }
    }
    // A few kicked up onto the sleeper itself, small ones.
    for (int k = 0; k < 3; ++k)
    {
        const double x    = rng.uniform(-0.92, 0.92);
        const double z    = rng.uniform(-0.07, 0.07);
        const double half = rng.uniform(0.007, 0.014);
        if (std::abs(std::abs(x) - (0.5 * kRailGaugeM)) > 0.20)
        {
            addStone(mesh, rng, Vec3d(x, kSleeperTopM + (0.3 * half), z), half, kSleeperTopM);
        }
    }
    return mesh.take();
}

CpuMesh buildShoulderStones(int variant)
{
    MeshWriter mesh(Vec3d(0.0));
    SplitMix64 rng(hashSeed(0x5A0D, static_cast<std::uint64_t>(variant)));
    for (int k = 0; k < 72; ++k)
    {
        const double side = k % 2 == 0 ? 1.0 : -1.0;
        const double draw = rng.uniform();
        const double z    = rng.uniform(0.0, kSleeperStepM);
        const double size = rng.uniform(0.015, 0.031);
        const double sunk = rng.uniform(-0.9, 0.2);
        // Half lie on the slope; the rest thin out over the ground beyond it.
        const bool   off  = k % 4 > 1;
        const double x    = off ? kBedToeM - 0.10 + (0.72 * draw * draw * draw)
                                : std::lerp(kBedHalfM - 0.05, kBedToeM, draw);
        const double down = std::clamp((x - kBedHalfM) / (kBedToeM - kBedHalfM), 0.0, 1.0);
        const double y    = std::lerp(kStonesTopM, -kFormationDropM, down);
        const double half = off ? size * 0.72 : size;
        addStone(mesh, rng, Vec3d(side * x, y + (half * (off ? 0.05 : sunk)), z), half, y);
    }
    // And many small ones along the foot of the slope, where it would otherwise end in a line.
    for (int k = 0; k < 44; ++k)
    {
        const double side = k % 2 == 0 ? 1.0 : -1.0;
        const double x    = kBedToeM + rng.uniform(-0.40, 0.12);
        const double z    = rng.uniform(0.0, kSleeperStepM);
        const double half = rng.uniform(0.012, 0.027);
        const double down = std::clamp((x - kBedHalfM) / (kBedToeM - kBedHalfM), 0.0, 1.0);
        const double y    = std::lerp(kStonesTopM, -kFormationDropM, down);
        addStone(mesh, rng, Vec3d(side * x, y + (0.55 * half), z), half, y);
    }
    return mesh.take();
}

CpuMesh buildSleeper(bool trueShape)
{
    MeshWriter mesh(Vec3d(0.0));
    if (!trueShape)
    {
        mesh.box(Vec3d(0.0, kSleeperTopM - 0.08, 0.0), kX * 0.94, kY * 0.08, kZ * 0.115, kSleeper);
        return mesh.take();
    }
    // Cast upside down in a mould: it widens downward, its middle is waisted, its ends sloped.
    struct Slice
    {
        double x;
        double top;   // below the rail's seat
        double half;  // of its top
    };
    constexpr std::array<Slice, 8> kSlices{{{.x = -0.94, .top = 0.034, .half = 0.082},
                                            {.x = -0.915, .top = 0.004, .half = 0.092},
                                            {.x = -0.70, .top = 0.0, .half = 0.100},
                                            {.x = -0.30, .top = 0.0, .half = 0.100},
                                            {.x = -0.18, .top = 0.016, .half = 0.084},
                                            {.x = 0.18, .top = 0.016, .half = 0.084},
                                            {.x = 0.30, .top = 0.0, .half = 0.100},
                                            {.x = 0.70, .top = 0.0, .half = 0.100}}};
    std::vector<Slice>             slices(kSlices.begin(), kSlices.end());
    slices.push_back({.x = 0.915, .top = 0.004, .half = 0.092});
    slices.push_back({.x = 0.94, .top = 0.034, .half = 0.082});
    constexpr double kDeepM  = 0.14;
    constexpr double kBevelM = 0.012;
    constexpr double kFlareM = 0.030;
    for (std::size_t i = 0; i + 1 < slices.size(); ++i)
    {
        const Slice& a   = slices[i];
        const Slice& b   = slices[i + 1];
        const auto   top = [](const Slice& s, double z) {
            return Vec3d(s.x, kSleeperTopM - s.top, z);
        };
        const auto edge = [](const Slice& s, double way) {
            return Vec3d(s.x, kSleeperTopM - s.top - kBevelM, way * (s.half + kBevelM));
        };
        const auto foot = [](const Slice& s, double way) {
            return Vec3d(s.x, kSleeperTopM - kDeepM, way * (s.half + kBevelM + kFlareM));
        };
        const Vec3d up = glm::normalize(Vec3d((b.top - a.top) / (b.x - a.x), 1.0, 0.0));
        mesh.quad(
            {top(a, -a.half), top(b, -b.half), top(b, b.half), top(a, a.half)}, up,
            {Vec2d(a.x, -a.half), Vec2d(b.x, -b.half), Vec2d(b.x, b.half), Vec2d(a.x, a.half)},
            kSleeper);
        for (const double way : {-1.0, 1.0})
        {
            const Vec3d slant = glm::normalize(Vec3d(0.0, 1.0, way));
            const Vec3d out   = glm::normalize(Vec3d(0.0, 0.25, way));
            mesh.smoothQuad(
                {top(a, way * a.half), top(b, way * b.half), edge(b, way), edge(a, way)},
                {up, up, slant, slant},
                {Vec2d(a.x, way * a.half), Vec2d(b.x, way * b.half),
                 Vec2d(b.x, way * (b.half + 0.016)), Vec2d(a.x, way * (a.half + 0.016))},
                kSleeper);
            mesh.quad({edge(a, way), edge(b, way), foot(b, way), foot(a, way)}, out,
                      {Vec2d(a.x, way * (a.half + 0.016)), Vec2d(b.x, way * (b.half + 0.016)),
                       Vec2d(b.x, way * (b.half + 0.15)), Vec2d(a.x, way * (a.half + 0.15))},
                      kSleeper);
        }
    }
    for (const double way : {-1.0, 1.0})
    {
        const double y = kSleeperTopM - 0.034;
        mesh.quad({Vec3d(way * 0.94, y, -0.082), Vec3d(way * 0.94, y, 0.082),
                   Vec3d(way * 0.95, kSleeperTopM - kDeepM, 0.115),
                   Vec3d(way * 0.95, kSleeperTopM - kDeepM, -0.115)},
                  kX * way,
                  {Vec2d(way * 0.94, -0.082), Vec2d(way * 0.94, 0.082), Vec2d(way * 1.05, 0.115),
                   Vec2d(way * 1.05, -0.115)},
                  kSleeper);
    }
    return mesh.take();
}

CpuMesh buildFastenings()
{
    MeshWriter mesh(Vec3d(0.0));
    for (const double rail : {-0.5 * kRailGaugeM, 0.5 * kRailGaugeM})
    {
        // The pad under the foot, standing out a little at either side.
        mesh.box(Vec3d(rail, kSleeperTopM + 0.004, 0.0), kX * 0.072, kY * 0.005, kZ * 0.085,
                 kFastening);
        for (const double way : {-1.0, 1.0})
        {
            const auto at = [&](double x, double y, double z) {
                return Vec3d(rail + (way * x), kSleeperTopM + y, z);
            };
            // The angled plate the rail bears on, sideways.
            mesh.quad({at(0.064, 0.022, -0.078), at(0.064, 0.022, 0.078), at(0.150, 0.004, 0.078),
                       at(0.150, 0.004, -0.078)},
                      glm::normalize(Vec3d(way * 0.2, 1.0, 0.0)),
                      {Vec2d(0.0), Vec2d(0.156, 0.0), Vec2d(0.156, 0.09), Vec2d(0.0, 0.09)},
                      kFastening);
            for (const double end : {-1.0, 1.0})
            {
                mesh.quad({at(0.064, 0.022, end * 0.078), at(0.150, 0.004, end * 0.078),
                           at(0.150, -0.004, end * 0.078), at(0.064, -0.004, end * 0.078)},
                          kZ * end, {Vec2d(0.0), Vec2d(0.09, 0.0), Vec2d(0.09, 0.02), Vec2d(0.0)},
                          kFastening);
                // The spring clip: a bent bar, held down in its middle, its ends on the foot.
                const std::array<Vec3d, 5> clip{
                    at(0.086, 0.034, end * 0.014), at(0.136, 0.030, end * 0.030),
                    at(0.142, 0.026, end * 0.056), at(0.100, 0.034, end * 0.068),
                    at(0.044, 0.024, end * 0.060)};
                for (std::size_t i = 0; i + 1 < clip.size(); ++i)
                {
                    mesh.bar(clip.at(i), clip.at(i + 1), kY, Vec2d(0.0065, 0.0065), kFastening);
                }
            }
            // The screw through the plate: a washer and a square-cornered head.
            addStud(mesh, at(0.106, 0.034, 0.0), kY, 0.021, 0.006, 10, kFastening);
            addStud(mesh, at(0.106, 0.040, 0.0), kY, 0.0145, 0.020, 6, kFastening);
        }
    }
    return mesh.take();
}

CpuMesh buildRailJoint()
{
    MeshWriter       mesh(Vec3d(0.0));
    constexpr double kMiddleM = 0.5 * kSleeperStepM;
    for (const double rail : {-0.5 * kRailGaugeM, 0.5 * kRailGaugeM})
    {
        for (const double way : {-1.0, 1.0})
        {
            mesh.box(Vec3d(rail + (way * 0.017), -0.087, kMiddleM), kX * 0.008, kY * 0.040,
                     kZ * 0.215, kFastening, 0.087);
            for (const double z : {-0.165, -0.060, 0.060, 0.165})
            {
                const Vec3d foot(rail + (way * 0.025), -0.087, kMiddleM + z);
                addStud(mesh, foot, kX * way, 0.019, 0.005, 10, kFastening);
                addStud(mesh, foot + (kX * (way * 0.005)), kX * way, 0.0135, 0.014, 6, kFastening);
            }
        }
    }
    return mesh.take();
}

}  // namespace StarshipSimulator
