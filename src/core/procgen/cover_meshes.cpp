#include "StarshipSimulator/core/procgen/cover_meshes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numbers>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/SimplexNoise.h"
#include "StarshipSimulator/core/procgen/ground_cover.h"
#include "StarshipSimulator/core/procgen/mesh.h"

namespace StarshipSimulator
{

namespace
{

constexpr Vec3d kUp(0.0, 1.0, 0.0);

/// A direction round the stem.
Vec3d heading(double angle)
{
    return {std::cos(angle), 0.0, std::sin(angle)};
}

/// A leaf or blade as an arc that starts `lean` radians off the vertical and bends over by `droop`
/// more by its tip, in the vertical plane of `angle`.
struct Arc
{
    Vec3d  foot{0.0};
    double angle  = 0.0;
    double lean   = 0.0;
    double droop  = 0.0;
    double length = 1.0;

    [[nodiscard]] double tilt(double t) const { return lean + (droop * t); }
    [[nodiscard]] Vec3d  tangent(double t) const
    {
        return (kUp * std::cos(tilt(t))) + (heading(angle) * std::sin(tilt(t)));
    }
    [[nodiscard]] Vec3d at(double t) const
    {
        const double curve = std::abs(droop) < 1e-3 ? 1e-3 : droop;
        const double out   = (std::cos(lean) - std::cos(lean + (curve * t))) / curve;
        const double up    = (std::sin(lean + (curve * t)) - std::sin(lean)) / curve;
        return foot + (((heading(angle) * out) + (kUp * up)) * length);
    }
};

/// How a leaf's width runs from its foot (t = 0) to its tip (1), as a share of its widest.
double bladeWidth(double t)
{
    return (0.55 + (0.45 * glm::smoothstep(0.0, 0.3, t))) * (1.0 - std::pow(t, 2.6));
}
double ovalWidth(double t)
{
    return std::pow(std::sin(kPi * std::clamp(0.04 + (0.96 * t), 0.0, 1.0)), 0.75);
}

/// How thick a bulrush's cob is along it: a sausage, as wide all the way but for its round ends.
double cobWidth(double t)
{
    return std::sqrt(std::max(1.0 - std::pow(std::abs((2.0 * t) - 1.0), 7.0), 0.0)) *
           (1.0 - (0.10 * t));
}

class PlantBuilder
{
public:
    /// A leaf along an arc, `halfWidth` at its widest and `segments` long. With a fold its two
    /// halves rise from the midrib (radians), which costs twice the triangles.
    void leaf(const Arc& arc, double halfWidth, int segments, std::uint32_t material,
              double (*shape)(double) = bladeWidth, double fold = 0.0)
    {
        const auto   first  = static_cast<std::uint32_t>(mesh_.vertices.size());
        const Vec3d  across = glm::normalize(glm::cross(kUp, heading(arc.angle)));
        const bool   folded = fold > 0.0;
        const int    sides  = folded ? 3 : 2;
        const double away   = glm::length(Vec2d(arc.foot.x, arc.foot.z));
        for (int i = 0; i <= segments; ++i)
        {
            const double t       = static_cast<double>(i) / segments;
            const Vec3d  centre  = arc.at(t);
            const Vec3d  normal  = glm::normalize(glm::cross(across, arc.tangent(t)));
            const double width   = halfWidth * shape(t);
            const double flutter = away + (arc.length * t);
            for (int side = 0; side < sides; ++side)
            {
                const double s = folded ? side - 1.0 : (side * 2.0) - 1.0;
                const Vec3d  outward =
                    (across * (s * std::cos(fold))) + (normal * (std::abs(s) * std::sin(fold)));
                const Vec3d facing = folded ? glm::normalize((normal * std::cos(fold)) -
                                                             (across * (s * std::sin(fold))))
                                            : glm::normalize(normal + (across * (s * 0.45)));
                add(centre, outward * width, facing, {flutter, centre.y}, material);
            }
        }
        for (int i = 0; i < segments; ++i)
        {
            for (int side = 0; side + 1 < sides; ++side)
            {
                const auto a = first + static_cast<std::uint32_t>((i * sides) + side);
                const auto b = a + static_cast<std::uint32_t>(sides);
                quad(a, a + 1, b + 1, b);
            }
        }
    }

    /// A stem along an arc: a tube of three sides, or a flat strip from far away.
    void stem(const Arc& arc, double footRadius, double tipRadius, int segments, bool tube,
              std::uint32_t material)
    {
        if (!tube)
        {
            strip(arc, footRadius, tipRadius, segments, material);
            return;
        }
        const auto  first = static_cast<std::uint32_t>(mesh_.vertices.size());
        const Vec3d side  = glm::normalize(glm::cross(kUp, heading(arc.angle)));
        for (int i = 0; i <= segments; ++i)
        {
            const double t      = static_cast<double>(i) / segments;
            const Vec3d  centre = arc.at(t);
            const Vec3d  front  = glm::normalize(glm::cross(side, arc.tangent(t)));
            const double radius = std::lerp(footRadius, tipRadius, t);
            for (int k = 0; k < 3; ++k)
            {
                const double turn    = 2.0 * kPi * k / 3.0;
                const Vec3d  outward = (side * std::cos(turn)) + (front * std::sin(turn));
                add(centre, outward * radius, outward, {0.0, centre.y}, material);
            }
        }
        for (int i = 0; i < segments; ++i)
        {
            for (int k = 0; k < 3; ++k)
            {
                const auto a = first + static_cast<std::uint32_t>((i * 3) + k);
                const auto b = first + static_cast<std::uint32_t>((i * 3) + ((k + 1) % 3));
                quad(a, b, b + 3, a + 3);
            }
        }
    }

    /// A spindle standing on `foot`: a bulrush's cob, a clover's head.
    void spindle(const Vec3d& foot, const Vec3d& axis, double length, double radius, int sides,
                 int rings, std::uint32_t material, double (*shape)(double) = ovalWidth)
    {
        const Vec3d side  = glm::normalize(glm::cross(axis, Vec3d(0.31, 0.12, 0.94)));
        const Vec3d front = glm::cross(side, axis);
        const auto  first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (int i = 0; i <= rings; ++i)
        {
            const double t = static_cast<double>(i) / rings;
            for (int k = 0; k < sides; ++k)
            {
                const double turn    = 2.0 * kPi * k / sides;
                const Vec3d  outward = (side * std::cos(turn)) + (front * std::sin(turn));
                const Vec3d  centre  = foot + (axis * (length * t));
                add(centre, outward * (radius * shape(t)),
                    glm::normalize(outward + (axis * (1.4 * (t - 0.5)))),
                    {glm::length(Vec2d(centre.x, centre.z)), centre.y}, material);
            }
        }
        tube(first, sides, rings);
    }

    /// A bulrush's cob. Its normals are 1 long at its foot and 2 at its tip: how far along it a
    /// pixel lies, for its felt (leaf.frag).
    void cob(const Vec3d& foot, const Vec3d& axis, double length, double radius, int sides,
             int rings)
    {
        const Vec3d side  = glm::normalize(glm::cross(axis, Vec3d(0.31, 0.12, 0.94)));
        const Vec3d front = glm::cross(side, axis);
        const auto  first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (int i = 0; i <= rings; ++i)
        {
            // Closer together toward the ends, where it is rounded off.
            const double t = 0.5 - (0.5 * std::cos(kPi * i / rings));
            const double w = cobWidth(t);
            const double e = std::pow(std::abs((2.0 * t) - 1.0), 5.0) * (t < 0.5 ? -1.0 : 1.0);
            for (int k = 0; k < sides; ++k)
            {
                const double turn    = 2.0 * kPi * k / sides;
                const Vec3d  outward = (side * std::cos(turn)) + (front * std::sin(turn));
                const Vec3d  centre  = foot + (axis * (length * t));
                add(centre, outward * (radius * w),
                    glm::normalize((outward * (1.0 - (0.75 * std::abs(e)))) + (axis * e)) *
                        (1.0 + t),
                    {glm::length(Vec2d(centre.x, centre.z)), centre.y}, cover_material::kCob);
            }
        }
        tube(first, sides, rings);
    }

    /// Petals round a centre, each a kite, opened `open` radians from the axis.
    void petals(const Vec3d& centre, const Vec3d& axis, int count, double length, double halfWidth,
                double open, double turn0, std::uint32_t material)
    {
        const Vec3d side  = glm::normalize(glm::cross(axis, Vec3d(0.31, 0.12, 0.94)));
        const Vec3d front = glm::cross(side, axis);
        const Vec2d uv(glm::length(Vec2d(centre.x, centre.z)) + 0.02, centre.y);
        for (int k = 0; k < count; ++k)
        {
            const double turn   = turn0 + (2.0 * kPi * k / count);
            const Vec3d  radial = (side * std::cos(turn)) + (front * std::sin(turn));
            const Vec3d  across = glm::cross(axis, radial);
            const Vec3d  out    = (radial * std::sin(open)) + (axis * std::cos(open));
            const Vec3d  normal = glm::normalize(glm::cross(across, out));
            const Vec3d  facing = glm::dot(normal, axis) < 0.0 ? -normal : normal;
            const Vec3d  none(0.0);
            const auto   first = static_cast<std::uint32_t>(mesh_.vertices.size());
            add(centre, none, facing, uv, material);
            add(centre + (out * (0.68 * length)), across * -halfWidth, facing, uv, material);
            add(centre + (out * length), none, facing, uv, material);
            add(centre + (out * (0.68 * length)), across * halfWidth, facing, uv, material);
            quad(first, first + 1, first + 2, first + 3);
        }
    }

    /// A fern's frond: pairs of narrow leaflets, longest a third of the way out, along a rib.
    void frond(const Arc& arc, double halfWidth, int pairs, std::uint32_t material)
    {
        const Vec3d across = glm::normalize(glm::cross(kUp, heading(arc.angle)));
        for (int i = 0; i < pairs; ++i)
        {
            const double t      = 0.12 + (0.88 * (i + 0.5) / pairs);
            const double next   = 0.88 * 0.86 / pairs;
            const Vec3d  a      = arc.at(t - (0.5 * next));
            const Vec3d  b      = arc.at(std::min(t + (0.5 * next), 1.0));
            const Vec3d  along  = arc.tangent(t);
            const Vec3d  normal = glm::normalize(glm::cross(across, along));
            const double spread =
                halfWidth * glm::smoothstep(0.0, 0.3, t) * std::pow(1.0 - (0.94 * t), 0.8) * 1.5;
            for (const double s : {-1.0, 1.0})
            {
                const Vec3d tip    = ((a + b) * 0.5) + (across * (s * spread)) +
                                     (along * (0.32 * spread)) - (normal * (0.16 * spread));
                const Vec3d facing = glm::normalize(normal + (across * (s * 0.25)));
                const Vec2d uv(arc.length * t, a.y);
                const Vec3d none(0.0);
                const auto  first = static_cast<std::uint32_t>(mesh_.vertices.size());
                add(a, none, facing, uv, material);
                add(b, none, facing, uv, material);
                add(tip, none, facing, uv, material);
                mesh_.indices.insert(mesh_.indices.end(), {first, first + 1, first + 2});
            }
        }
    }

    [[nodiscard]] PlantMesh take() { return std::move(mesh_); }

private:
    /// The triangles between rings of `sides` vertices each.
    void tube(std::uint32_t first, int sides, int rings)
    {
        for (int i = 0; i < rings; ++i)
        {
            for (int k = 0; k < sides; ++k)
            {
                const auto a = first + static_cast<std::uint32_t>((i * sides) + k);
                const auto b = first + static_cast<std::uint32_t>((i * sides) + ((k + 1) % sides));
                quad(a, b, b + static_cast<std::uint32_t>(sides),
                     a + static_cast<std::uint32_t>(sides));
            }
        }
    }

    void strip(const Arc& arc, double footRadius, double tipRadius, int segments,
               std::uint32_t material)
    {
        // Two strips crossed, so it is as wide from every side.
        for (const double turn : {0.0, 0.5 * kPi})
        {
            const Vec3d across = heading(arc.angle + turn);
            const auto  first  = static_cast<std::uint32_t>(mesh_.vertices.size());
            for (int i = 0; i <= segments; ++i)
            {
                const double t      = static_cast<double>(i) / segments;
                const Vec3d  centre = arc.at(t);
                const double radius = std::lerp(footRadius, tipRadius, t);
                const Vec3d  normal = glm::normalize(glm::cross(across, kUp));
                add(centre, across * -radius, glm::normalize(normal - (across * 0.5)),
                    {0.0, centre.y}, material);
                add(centre, across * radius, glm::normalize(normal + (across * 0.5)),
                    {0.0, centre.y}, material);
            }
            for (int i = 0; i < segments; ++i)
            {
                const auto a = first + static_cast<std::uint32_t>(2 * i);
                quad(a, a + 1, a + 3, a + 2);
            }
        }
    }

    void add(const Vec3d& centre, const Vec3d& offset, const Vec3d& normal, const Vec2d& uv,
             std::uint32_t material)
    {
        mesh_.vertices.push_back({.centre   = Vec3f(centre),
                                  .offset   = Vec3f(offset),
                                  .normal   = Vec3f(normal),
                                  .uv       = Vec2f(uv),
                                  .material = material});
    }
    void quad(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d)
    {
        mesh_.indices.insert(mesh_.indices.end(), {a, b, c, a, c, d});
    }

    PlantMesh mesh_;
};

/// How much wider thin parts are drawn at each detail level: there are fewer of them, and they are
/// seen from farther away.
constexpr std::array<double, 3> kFatness{1.0, 1.4, 2.4};

/// Common reed: a cane with leaves to either side, arching over, and on some a plume.
void addReed(PlantBuilder& plant, SplitMix64& random, bool plume, std::uint32_t detail)
{
    const double fat   = kFatness.at(detail);
    const double sway  = random.uniform(0.0, 2.0 * kPi);
    const double lean  = random.uniform(0.0, 0.05);
    const double droop = random.uniform(0.03, 0.12);
    const Arc    cane{.angle = sway, .lean = lean, .droop = droop, .length = 0.94};
    const int    leaves = std::array{12, 8, 5}.at(detail);
    plant.stem(cane, 0.0028 * fat, 0.0011 * fat, std::array{5, 3, 1}.at(detail), detail == 0,
               cover_material::kStem);
    const double side = random.uniform(0.0, 2.0 * kPi);
    for (int i = 0; i < leaves; ++i)
    {
        const double t      = 0.10 + (0.86 * (i + random.uniform(0.0, 0.7)) / leaves);
        const double turn   = side + (i % 2 == 0 ? 0.0 : kPi) + random.uniform(-0.45, 0.45);
        const double raised = random.uniform(0.35, 0.65);
        const double bend   = random.uniform(0.7, 1.7);
        const double length = random.uniform(0.20, 0.34) * (1.15 - (0.35 * t));
        plant.leaf(
            {.foot = cane.at(t), .angle = turn, .lean = raised, .droop = bend, .length = length},
            0.0060 * fat, detail == 0 ? 4 : 2, cover_material::kLeaf);
    }
    if (!plume)
    {
        plant.leaf(
            {.foot = cane.at(0.97), .angle = sway, .lean = 0.1, .droop = 0.7, .length = 0.17},
            0.0040 * fat, detail == 0 ? 3 : 2, cover_material::kLeaf);
        return;
    }
    const int plumes = std::array{16, 7, 3}.at(detail);
    for (int i = 0; i < plumes; ++i)
    {
        const double t      = static_cast<double>(i) / plumes;
        const double turn   = sway + random.uniform(-1.3, 1.3);
        const double length = std::lerp(0.115, 0.05, t) * random.uniform(0.75, 1.2);
        plant.leaf({.foot   = cane.at(0.90 + (0.10 * t)),
                    .angle  = turn,
                    .lean   = random.uniform(0.12, 0.40),
                    .droop  = random.uniform(0.7, 1.5),
                    .length = length},
                   0.0048 * std::sqrt(fat) * (detail == 2 ? 1.6 : 1.0), detail == 0 ? 3 : 1,
                   cover_material::kPlume, ovalWidth);
    }
}

/// Bulrush: a fan of long flat leaves, some of them bowed right over, and a cane with its brown cob
/// and the thin pale spike of last month's pollen above it.
void addBulrush(PlantBuilder& plant, SplitMix64& random, std::uint32_t detail)
{
    const double fat    = kFatness.at(detail);
    const int    leaves = std::array{10, 6, 4}.at(detail);
    for (int i = 0; i < leaves; ++i)
    {
        const bool   bowed  = i % 4 == 3;
        const double turn   = random.uniform(0.0, 2.0 * kPi);
        const double out    = random.uniform(0.0, 0.030);
        const double lean   = random.uniform(0.02, 0.15);
        const double droop  = bowed ? random.uniform(1.0, 2.1) : random.uniform(0.08, 0.65);
        const double length = random.uniform(0.58, 1.0);
        plant.leaf({.foot   = heading(turn) * out,
                    .angle  = turn,
                    .lean   = lean,
                    .droop  = droop,
                    .length = length},
                   random.uniform(0.0040, 0.0056) * std::sqrt(fat) * (detail == 2 ? 1.5 : 1.0),
                   detail == 0 ? 6 : 2, cover_material::kLeaf);
    }
    const Arc    cane{.angle  = random.uniform(0.0, 2.0 * kPi),
                      .lean   = 0.02,
                      .droop  = random.uniform(0.04, 0.10),
                      .length = 0.86};
    const Vec3d  axis = cane.tangent(1.0);
    const Vec3d  foot = cane.at(1.0) - (axis * 0.004);
    const double cob  = 0.100;
    plant.stem(cane, 0.0030 * fat, 0.0020 * fat, detail == 0 ? 4 : 1, detail == 0,
               cover_material::kStem);
    plant.cob(foot, axis, cob, 0.0086 * std::sqrt(fat), detail == 0 ? 11 : 5, detail == 0 ? 8 : 4);
    if (detail < 2)
    {
        plant.stem({.foot   = foot + (axis * (0.96 * cob)),
                    .angle  = cane.angle,
                    .lean   = cane.tilt(1.0),
                    .droop  = 0.12,
                    .length = 0.075},
                   0.0024 * fat, 0.0006 * fat, detail == 0 ? 2 : 1, detail == 0,
                   cover_material::kPlume);
    }
}

/// A tussock of sedge (arching) or rush (straight as needles).
void addTussock(PlantBuilder& plant, SplitMix64& random, bool rush, std::uint32_t detail)
{
    const double fat    = kFatness.at(detail);
    const int    blades = std::array{54, 26, 12}.at(detail);
    for (int i = 0; i < blades; ++i)
    {
        const double turn   = random.uniform(0.0, 2.0 * kPi);
        const double out    = 0.13 * std::sqrt(random.uniform());
        const double lean   = rush ? random.uniform(0.02, 0.38) : random.uniform(0.08, 0.55);
        const double droop  = rush ? random.uniform(0.0, 0.25) : random.uniform(0.35, 1.6);
        const double length = random.uniform(0.55, 1.08);
        const double width  = rush ? 0.0036 : 0.0062;
        plant.leaf({.foot   = heading(turn) * out,
                    .angle  = turn + random.uniform(-0.6, 0.6),
                    .lean   = lean,
                    .droop  = droop,
                    .length = length},
                   width * fat, std::array{4, 2, 1}.at(detail), cover_material::kLeaf);
        if (rush && detail == 0 && i % 5 == 0)
        {
            const Arc arc{.foot   = heading(turn) * out,
                          .angle  = turn,
                          .lean   = lean,
                          .droop  = droop,
                          .length = length};
            plant.spindle(arc.at(0.78), arc.tangent(0.8), 0.045, 0.011, 4, 2,
                          cover_material::kSeed);
        }
    }
}

/// The head of a grass in seed: spikelets up the last of its stem.
void addSeeds(PlantBuilder& plant, SplitMix64& random, const Arc& stem, double fat, bool fine)
{
    const int count = fine ? 9 : 4;
    for (int i = 0; i < count; ++i)
    {
        const double t = 0.72 + (0.28 * i / count);
        plant.leaf({.foot   = stem.at(t),
                    .angle  = random.uniform(0.0, 2.0 * kPi),
                    .lean   = stem.tilt(t) + random.uniform(0.1, 0.45),
                    .droop  = random.uniform(0.2, 0.8),
                    .length = random.uniform(0.05, 0.10)},
                   0.0065 * fat, fine ? 2 : 1, cover_material::kSeed, ovalWidth);
    }
}

/// The head of a cow parsley: an umbel of umbels, each a pinch of tiny flowers.
void addUmbel(PlantBuilder& plant, SplitMix64& random, const Arc& stem, double fat, bool fine)
{
    const int rays    = fine ? 13 : 9;
    const int flowers = fine ? 7 : 3;
    for (int i = 0; i < rays; ++i)
    {
        const double around = (2.399963 * i) + random.uniform(-0.25, 0.25);
        const double wide   = std::sqrt((i + 0.4) / 13.0);
        const Arc    ray{.foot   = stem.at(1.0),
                         .angle  = around,
                         .lean   = 0.10 + (0.85 * wide),
                         .droop  = -0.35,
                         .length = random.uniform(0.070, 0.088)};
        plant.stem(ray, 0.0014 * fat, 0.0009 * fat, 1, false, cover_material::kStem);
        for (int k = 0; k < flowers; ++k)
        {
            const double at     = (2.399963 * k) + around;
            const double spread = 0.0135 * std::sqrt(k / 7.0);
            plant.petals(
                ray.at(1.0) + (heading(at) * spread) + (kUp * (0.006 - (22.0 * spread * spread))),
                kUp, fine ? 4 : 3, fine ? 0.0058 : 0.0115, fine ? 0.0040 : 0.0075, 1.4, at,
                cover_material::kPetal);
        }
    }
}

/// What a flower's stem carries, turned by `spin` about it.
void addHead(PlantBuilder& plant, SplitMix64& random, std::uint32_t variant, const Arc& stem,
             double spin, double fat, bool fine)
{
    const Vec3d top   = stem.at(1.0);
    const Vec3d axis  = stem.tangent(1.0);
    const int   round = fine ? 6 : 4;
    switch (variant)
    {
        case 0:  // ox-eye daisy
            plant.petals(top, axis, fine ? 11 : 5, 0.056, fine ? 0.0105 : 0.022, 1.42, spin,
                         cover_material::kPetal);
            plant.spindle(top - (axis * 0.004), axis, 0.016, 0.019, round, 2,
                          cover_material::kHeart);
            break;
        case 1:  // buttercup
            plant.petals(top, axis, 5, 0.034, 0.019, 1.0, spin, cover_material::kPetal);
            break;
        case 2:  // field scabious
            plant.petals(top, axis, fine ? 10 : 5, 0.040, fine ? 0.011 : 0.020, 1.25, spin,
                         cover_material::kPetal);
            plant.spindle(top - (axis * 0.004), axis, 0.024, 0.022, round, 2,
                          cover_material::kPetal);
            break;
        case 3:  // red clover
            plant.spindle(top - (axis * 0.012), axis, 0.052, 0.027, fine ? 7 : 4, fine ? 4 : 2,
                          cover_material::kPetal);
            break;
        case 4:
            addSeeds(plant, random, stem, fat, fine);
            break;
        default:
            addUmbel(plant, random, stem, fat, fine);
            break;
    }
}

/// How the stems of a flower's variant grow.
struct Stems
{
    int    count  = 3;
    double thickM = 0.0036;
};
Stems stemsOf(std::uint32_t variant)
{
    switch (variant)
    {
        case 4:  // grass in seed
            return {.count = 5, .thickM = 0.0024};
        case 5:  // cow parsley
            return {.count = 1, .thickM = 0.0058};
        default:
            return {};
    }
}

/// Meadow flowers and grass in seed: a few stems, their leaves and what they carry.
void addFlowers(PlantBuilder& plant, SplitMix64& random, std::uint32_t variant,
                std::uint32_t detail)
{
    const bool   fine   = detail == 0;
    const bool   seeds  = variant == 4;
    const double coarse = seeds ? 1.35 : 2.0;
    const double fat    = fine ? 1.0 : coarse;
    const Stems  stems  = stemsOf(variant);
    for (int s = 0; s < stems.count; ++s)
    {
        const double turn   = random.uniform(0.0, 2.0 * kPi);
        const double out    = stems.count == 1 ? 0.0 : random.uniform(0.0, 0.16);
        const double lean   = random.uniform(0.0, 0.16);
        const double droop  = seeds ? random.uniform(0.2, 0.6) : random.uniform(0.0, 0.35);
        const double length = random.uniform(0.70, 1.0);
        const Arc    arc{.foot   = heading(turn) * out,
                         .angle  = turn,
                         .lean   = lean,
                         .droop  = droop,
                         .length = length};
        const double thick = stems.thickM * fat;
        plant.stem(arc, thick, thick * 0.6, fine ? 4 : 2, fine, cover_material::kStem);
        const double spin   = random.uniform(0.0, kPi);
        const int    leaves = fine && !seeds ? 3 : 0;
        for (int i = 0; i < leaves; ++i)
        {
            const double at = random.uniform(0.08, 0.6);
            plant.leaf({.foot   = arc.at(at),
                        .angle  = random.uniform(0.0, 2.0 * kPi),
                        .lean   = random.uniform(0.5, 1.0),
                        .droop  = random.uniform(0.2, 0.9),
                        .length = random.uniform(0.12, 0.24)},
                       0.014, 2, cover_material::kLeaf, ovalWidth);
        }
        addHead(plant, random, variant, arc, spin, fat, fine);
    }
}

/// Young growth at the foot of a tree: shoots standing up from its roots, leafy all the way
/// (variant 3), or a tangle of canes that arch over and root again (4).
void addShoots(PlantBuilder& plant, SplitMix64& random, bool arching, std::uint32_t detail)
{
    const int    canes  = arching ? 6 : 7;
    const int    leaves = detail == 0 ? 9 : 6;
    const double fat    = detail == 0 ? 1.0 : 1.5;
    for (int i = 0; i < canes; ++i)
    {
        const double turn   = (2.0 * kPi * i / canes) + random.uniform(-0.5, 0.5);
        const double out    = random.uniform(0.01, arching ? 0.10 : 0.14);
        const double lean   = arching ? random.uniform(0.25, 0.75) : random.uniform(0.02, 0.32);
        const double droop  = arching ? random.uniform(0.9, 1.9) : random.uniform(0.05, 0.4);
        const double length = arching ? random.uniform(0.85, 1.35) : random.uniform(0.55, 1.05);
        const Arc    cane{.foot   = heading(turn) * out,
                          .angle  = turn,
                          .lean   = lean,
                          .droop  = droop,
                          .length = length};
        plant.stem(cane, 0.0085 * fat, 0.0035 * fat, detail == 0 ? 4 : 2, false,
                   cover_material::kStem);
        const double side = random.uniform(0.0, 2.0 * kPi);
        for (int k = 0; k < leaves; ++k)
        {
            const double t      = 0.16 + (0.84 * (k + random.uniform(0.0, 0.6)) / leaves);
            const double around = side + (2.399963 * k) + random.uniform(-0.3, 0.3);
            const double raised = random.uniform(0.55, 1.15);
            const double bend   = random.uniform(0.3, 1.0);
            const double size   = random.uniform(0.11, 0.17) * (1.2 - (0.45 * t)) * std::sqrt(fat);
            plant.leaf({.foot   = cane.at(std::min(t, 1.0)),
                        .angle  = around,
                        .lean   = raised,
                        .droop  = bend,
                        .length = size},
                       size * 0.30, detail == 0 ? 3 : 2, cover_material::kFrond, ovalWidth);
        }
    }
}

/// What grows in the shade: a fern, a clump of big soft leaves, a carpet of small ones, and young
/// growth.
void addShade(PlantBuilder& plant, SplitMix64& random, std::uint32_t variant, std::uint32_t detail)
{
    if (variant >= 3)
    {
        addShoots(plant, random, variant == 4, detail);
        return;
    }
    if (variant == 0)
    {
        const int fronds = detail == 0 ? 9 : 7;
        for (int i = 0; i < fronds; ++i)
        {
            const double turn = (2.0 * kPi * i / fronds) + random.uniform(-0.25, 0.25);
            plant.frond({.foot   = heading(turn) * 0.03,
                         .angle  = turn,
                         .lean   = random.uniform(0.20, 0.50),
                         .droop  = random.uniform(0.8, 1.45),
                         .length = random.uniform(0.95, 1.25)},
                        0.19, detail == 0 ? 17 : 8, cover_material::kFrond);
        }
        return;
    }
    const int leaves = variant == 1 ? 7 : 16;
    for (int i = 0; i < leaves; ++i)
    {
        const double turn   = random.uniform(0.0, 2.0 * kPi);
        const double out    = variant == 1 ? 0.04 : 0.42 * std::sqrt(random.uniform());
        const double height = variant == 1 ? random.uniform(0.45, 0.85) : random.uniform(0.15, 0.5);
        const Arc    stalk{.foot   = heading(turn) * out,
                           .angle  = turn,
                           .lean   = variant == 1 ? random.uniform(0.15, 0.5) : 0.1,
                           .droop  = 0.35,
                           .length = height};
        plant.stem(stalk, 0.008, 0.006, 2, detail == 0, cover_material::kStem);
        plant.leaf({.foot   = stalk.at(1.0),
                    .angle  = turn + random.uniform(-0.4, 0.4),
                    .lean   = random.uniform(0.85, 1.35),
                    .droop  = random.uniform(0.35, 0.8),
                    .length = variant == 1 ? random.uniform(0.42, 0.62) : random.uniform(0.2, 0.3)},
                   variant == 1 ? 0.20 : 0.085, detail == 0 ? 5 : 3, cover_material::kBroad,
                   ovalWidth, 0.28);
    }
}

/// A ball as triangles of even size.
void makeBall(int divisions, std::vector<Vec3d>& points, std::vector<std::uint32_t>& triangles)
{
    const double g = std::numbers::phi;
    points         = {{-1, g, 0},  {1, g, 0},  {-1, -g, 0}, {1, -g, 0}, {0, -1, g},  {0, 1, g},
                      {0, -1, -g}, {0, 1, -g}, {g, 0, -1},  {g, 0, 1},  {-g, 0, -1}, {-g, 0, 1}};
    triangles      = {0, 11, 5,  0, 5,  1, 0, 1, 7, 0, 7,  10, 0, 10, 11, 1, 5, 9, 5, 11,
                      4, 11, 10, 2, 10, 7, 6, 7, 1, 8, 3,  9,  4, 3,  4,  2, 3, 2, 6, 3,
                      6, 8,  3,  8, 9,  4, 9, 5, 2, 4, 11, 6,  2, 10, 8,  6, 7, 9, 8, 1};
    for (Vec3d& p : points)
    {
        p = glm::normalize(p);
    }
    for (int d = 0; d < divisions; ++d)
    {
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> middles;
        const auto middle = [&](std::uint32_t a, std::uint32_t b) {
            const auto key   = std::minmax(a, b);
            const auto found = middles.find(key);
            if (found != middles.end())
            {
                return found->second;
            }
            const auto index = static_cast<std::uint32_t>(points.size());
            points.push_back(glm::normalize(points[a] + points[b]));
            middles.emplace(key, index);
            return index;
        };
        std::vector<std::uint32_t> finer;
        for (std::size_t i = 0; i < triangles.size(); i += 3)
        {
            const std::uint32_t a  = triangles[i];
            const std::uint32_t b  = triangles[i + 1];
            const std::uint32_t c  = triangles[i + 2];
            const std::uint32_t ab = middle(a, b);
            const std::uint32_t bc = middle(b, c);
            const std::uint32_t ca = middle(c, a);
            finer.insert(finer.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
        }
        triangles = std::move(finer);
    }
}

/// Gives a mesh smooth normals from its triangles, weighted by their size.
CpuMesh meshOf(const std::vector<Vec3d>& points, const std::vector<std::uint32_t>& triangles)
{
    std::vector<Vec3d> normals(points.size(), Vec3d(0.0));
    for (std::size_t i = 0; i < triangles.size(); i += 3)
    {
        const Vec3d a = points[triangles[i]];
        const Vec3d n = glm::cross(points[triangles[i + 1]] - a, points[triangles[i + 2]] - a);
        for (std::size_t k = 0; k < 3; ++k)
        {
            normals[triangles[i + k]] += n;
        }
    }
    CpuMesh mesh;
    for (std::size_t i = 0; i < points.size(); ++i)
    {
        const double length = glm::length(normals[i]);
        mesh.vertices.push_back(
            {.position = Vec3f(points[i]),
             .normal   = Vec3f(length > 1e-12 ? normals[i] / length : glm::normalize(points[i]))});
    }
    mesh.indices = triangles;
    return mesh;
}

/// The triangles of a tube of rings of points, the first of them `first`, and of its broken ends.
void closeTube(std::vector<std::uint32_t>& triangles, std::uint32_t first, int sides, int rings)
{
    for (int i = 0; i < rings; ++i)
    {
        for (int k = 0; k < sides; ++k)
        {
            const auto a = first + static_cast<std::uint32_t>((i * sides) + k);
            const auto b = first + static_cast<std::uint32_t>((i * sides) + ((k + 1) % sides));
            const auto c = a + static_cast<std::uint32_t>(sides);
            const auto d = b + static_cast<std::uint32_t>(sides);
            triangles.insert(triangles.end(), {a, c, b, b, c, d});
        }
    }
    // The broken ends.
    for (const int ring : {0, rings})
    {
        const auto start = first + static_cast<std::uint32_t>(ring * sides);
        for (int k = 1; k + 1 < sides; ++k)
        {
            const auto a = start + static_cast<std::uint32_t>(k);
            if (ring == 0)
            {
                triangles.insert(triangles.end(), {start, a, a + 1});
            }
            else
            {
                triangles.insert(triangles.end(), {start, a + 1, a});
            }
        }
    }
}

}  // namespace

PlantMesh makePlantMesh(CoverKind kind, std::uint32_t variant, std::uint32_t detail)
{
    // The same seed at every detail level, so the levels share their first few leaves' look.
    SplitMix64   random(hashSeed(0xC0FE + static_cast<std::uint64_t>(kind), variant));
    PlantBuilder plant;
    detail = std::min(detail, 2U);
    switch (kind)
    {
        case CoverKind::REEDS:
            if (variant == 3)
            {
                addBulrush(plant, random, detail);
            }
            else
            {
                addReed(plant, random, variant != 0, detail);
            }
            break;
        case CoverKind::SEDGE:
            addTussock(plant, random, variant == 1, detail);
            break;
        case CoverKind::FERNS:
            addShade(plant, random, variant, detail);
            break;
        case CoverKind::LITTER:
            plant.leaf({.foot   = {-0.5, 0.03, 0.0},
                        .angle  = 0.0,
                        .lean   = 1.35,
                        .droop  = 0.45,
                        .length = 1.0},
                       0.27, 2, cover_material::kDeadLeaf, ovalWidth, 0.35);
            break;
        default:
            addFlowers(plant, random, variant, detail);
            break;
    }
    return plant.take();
}

CpuMesh makeStoneMesh(CoverKind kind, std::uint32_t variant, std::uint32_t detail)
{
    const bool gravel  = kind == CoverKind::GRAVEL;
    const bool boulder = kind == CoverKind::BOULDERS;
    const int  large   = boulder ? 4 : 3;
    const int  finest  = gravel ? 1 : large;
    const int  divide  = std::max(finest - static_cast<int>(std::min(detail, 2U)), gravel ? 0 : 1);
    SplitMix64 random(hashSeed(0x57013 + static_cast<std::uint64_t>(kind), variant));
    const SimplexNoise noise(random.next());

    // Planes it broke along long ago, worn since: boulders have more of them.
    struct Cut
    {
        Vec3d  normal{0.0};
        double at = 1.0;
    };
    std::vector<Cut> cuts;
    const int        broken = boulder ? 11 : 6;
    const int        count  = gravel ? 3 : broken;
    for (int i = 0; i < count; ++i)
    {
        const double z    = random.uniform(-1.0, 1.0);
        const double turn = random.uniform(0.0, 2.0 * kPi);
        const double at   = boulder ? random.uniform(0.62, 0.90) : random.uniform(0.72, 0.95);
        const double flat = std::sqrt(1.0 - (z * z));
        cuts.push_back({.normal = {flat * std::cos(turn), z, flat * std::sin(turn)}, .at = at});
    }
    std::vector<Vec3d>         points;
    std::vector<std::uint32_t> triangles;
    makeBall(divide, points, triangles);
    const double worn = boulder ? 0.045 : 0.10;  // how rounded the edges between the planes are
    for (Vec3d& p : points)
    {
        const Vec3d direction = p;
        double      radius    = 1.0 + (0.16 * noise.fbm(direction * 1.1, 2));
        for (const Cut& cut : cuts)
        {
            const double toward = glm::dot(direction, cut.normal);
            if (toward > 0.05)
            {
                // The smaller of the two radii, with the corner between them rounded off.
                const double plane = cut.at / toward;
                const double h     = std::clamp(0.5 + (0.5 * (radius - plane) / worn), 0.0, 1.0);
                radius             = std::lerp(radius, plane, h) - (worn * h * (1.0 - h));
            }
        }
        if (boulder)
        {
            radius *= 1.0 + (0.035 * noise.fbm(direction * 4.2, 3));
        }
        p = direction * (0.5 * radius);
    }
    return meshOf(points, triangles);
}

CpuMesh makeDriftwoodMesh(std::uint32_t variant, std::uint32_t detail)
{
    SplitMix64                 random(hashSeed(0xD21F7, variant));
    const SimplexNoise         noise(random.next());
    const int                  sides = detail == 0 ? 9 : 6;
    std::vector<Vec3d>         points;
    std::vector<std::uint32_t> triangles;

    // A bent limb: a tube whose middle line wanders, its foot thicker than its tip.
    const auto limb = [&](const Vec3d& from, const Vec3d& direction, double length, double thick,
                          double thin, double wander, int rings, double seed) {
        const auto  first = static_cast<std::uint32_t>(points.size());
        const Vec3d side  = glm::normalize(glm::cross(direction, Vec3d(0.1, 1.0, 0.23)));
        const Vec3d front = glm::cross(side, direction);
        for (int i = 0; i <= rings; ++i)
        {
            const double t     = static_cast<double>(i) / rings;
            const double swing = noise.sample(Vec3d(t * 1.7, seed, 0.5)) * wander * t;
            const double heave = noise.sample(Vec3d(t * 1.9, seed, 7.5)) * 0.5 * wander * t;
            const Vec3d  centre =
                from + (direction * (length * t)) + (side * swing) + (front * heave);
            const double taper = std::lerp(thick, thin, std::pow(t, 0.8)) *
                                 (1.0 - (0.55 * glm::smoothstep(0.93, 1.0, t))) *
                                 (1.0 - (0.35 * glm::smoothstep(0.06, 0.0, t)));
            for (int k = 0; k < sides; ++k)
            {
                const double turn    = 2.0 * kPi * k / sides;
                const Vec3d  outward = (side * std::cos(turn)) + (front * std::sin(turn));
                const double knotty =
                    1.0 +
                    (0.22 * noise.sample((outward * 1.3) + (direction * (t * 6.0)) + Vec3d(seed)));
                points.push_back(centre + (outward * (taper * knotty)));
            }
        }
        closeTube(triangles, first, sides, rings);
    };
    const double thick = random.uniform(0.034, 0.055);
    limb({-0.5, thick * 0.8, 0.0}, {1.0, 0.0, 0.0}, 1.0, thick, thick * 0.35, 0.16,
         detail == 0 ? 12 : 6, 1.0);
    const int stubs = variant == 1 ? 1 : 3;
    for (int i = 0; i < stubs; ++i)
    {
        const double along  = random.uniform(-0.25, 0.32);
        const double turn   = random.uniform(-1.0, 1.0);
        const double rise   = random.uniform(0.05, 0.9);
        const double length = random.uniform(0.10, 0.34);
        const Vec3d  way    = glm::normalize(Vec3d(0.8, rise, turn > 0.0 ? 0.6 : -0.6));
        limb({along, thick * 0.8, 0.0}, way, length, thick * 0.5, thick * 0.14, 0.10,
             detail == 0 ? 6 : 3, 11.0 + (5.0 * i));
    }
    return meshOf(points, triangles);
}

std::vector<std::uint32_t> makeTuftIndices(std::uint32_t blades, std::uint32_t segments)
{
    std::vector<std::uint32_t> indices;
    const std::uint32_t        perBlade = (2 * segments) + 1;
    for (std::uint32_t blade = 0; blade < blades; ++blade)
    {
        const std::uint32_t first = blade * perBlade;
        for (std::uint32_t s = 0; s + 1 < segments; ++s)
        {
            const std::uint32_t a = first + (2 * s);
            indices.insert(indices.end(), {a, a + 1, a + 2, a + 2, a + 1, a + 3});
        }
        const std::uint32_t last = first + (2 * (segments - 1));
        indices.insert(indices.end(), {last, last + 1, last + 2});
    }
    return indices;
}

}  // namespace StarshipSimulator
