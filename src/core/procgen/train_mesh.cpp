#include "StarshipSimulator/core/procgen/train_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/MeshWriter.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator
{

namespace
{

using namespace transit_material;  // NOLINT(google-build-using-namespace): the names, just here
using car_layout::Opening;

constexpr double kHalfLengthM = 0.5 * kCarBodyLengthM;

/// The body's cross-section, from the solebar up one side to the middle of the roof: the height,
/// half the width there, and how far a driving car's nose reaches forward at that height.
struct Rib
{
    double y    = 0.0;
    double half = 0.0;
    double nose = 0.0;
};
constexpr std::array<Rib, 14> kRibs{{{.y = 0.78, .half = 1.31, .nose = 1.62},
                                     {.y = 0.92, .half = 1.35, .nose = 1.70},
                                     {.y = 1.30, .half = 1.35, .nose = 1.75},
                                     {.y = 1.72, .half = 1.35, .nose = 1.72},
                                     {.y = 2.05, .half = 1.345, .nose = 1.60},
                                     {.y = 2.45, .half = 1.325, .nose = 1.36},
                                     {.y = 2.78, .half = 1.29, .nose = 1.12},
                                     {.y = 3.00, .half = 1.22, .nose = 0.93},
                                     {.y = 3.17, .half = 1.10, .nose = 0.74},
                                     {.y = 3.31, .half = 0.92, .nose = 0.55},
                                     {.y = 3.42, .half = 0.68, .nose = 0.36},
                                     {.y = 3.49, .half = 0.44, .nose = 0.19},
                                     {.y = 3.525, .half = 0.20, .nose = 0.07},
                                     {.y = 3.53, .half = 0.0, .nose = 0.0}}};
constexpr double              kNoseRound = 2.0 / 2.9;  // how square the nose is, seen from above

constexpr Vec3d kX(1.0, 0.0, 0.0);
constexpr Vec3d kY(0.0, 1.0, 0.0);
constexpr Vec3d kZ(0.0, 0.0, 1.0);

void put(MeshWriter& mesh, const Vec3d& middle, const Vec3d& half, std::uint32_t material)
{
    mesh.box(middle, kX * half.x, kY * half.y, kZ * half.z, material, middle.y);
}

/// A wheel or a drum: a cylinder lying across the car.
void addDrum(MeshWriter& mesh, const Vec3d& middle, double radius, double halfWidth, int sides,
             std::uint32_t material)
{
    for (int k = 0; k < sides; ++k)
    {
        const double a0     = 2.0 * kPi * k / sides;
        const double a1     = 2.0 * kPi * (k + 1) / sides;
        const auto   rim    = [&](double a) { return Vec3d(0.0, std::cos(a), std::sin(a)); };
        const Vec3d  across = kX * halfWidth;
        mesh.smoothQuad(
            {middle - across + (rim(a0) * radius), middle + across + (rim(a0) * radius),
             middle + across + (rim(a1) * radius), middle - across + (rim(a1) * radius)},
            {rim(a0), rim(a0), rim(a1), rim(a1)},
            {Vec2d(0.0, 2.0), Vec2d(1.0, 2.0), Vec2d(1.0, 2.0), Vec2d(0.0, 2.0)}, material);
        for (const double way : {-1.0, 1.0})
        {
            // The disc's uv is where on it a point is, so the shader can dish it.
            mesh.triangle(
                {middle + (across * way), middle + (across * way) + (rim(a0) * radius),
                 middle + (across * way) + (rim(a1) * radius)},
                kX * way,
                {Vec2d(0.0), Vec2d(std::cos(a0), std::sin(a0)), Vec2d(std::cos(a1), std::sin(a1))},
                material);
        }
    }
}

/// A round bar or a pipe from one point to another, with its ends closed.
void addRod(MeshWriter& mesh, const Vec3d& from, const Vec3d& to, double radius, int sides,
            std::uint32_t material)
{
    const Vec3d  ahead = glm::normalize(to - from);
    const Vec3d  u     = glm::normalize(glm::cross(ahead, std::abs(ahead.y) > 0.7 ? kZ : kY));
    const Vec3d  v     = glm::cross(ahead, u);
    const double along = glm::length(to - from);
    for (int k = 0; k < sides; ++k)
    {
        const double a0 = 2.0 * kPi * k / sides;
        const double a1 = 2.0 * kPi * (k + 1) / sides;
        const Vec3d  p  = (u * std::cos(a0)) + (v * std::sin(a0));
        const Vec3d  q  = (u * std::cos(a1)) + (v * std::sin(a1));
        const double u0 = a0 * radius;
        const double u1 = a1 * radius;
        mesh.smoothQuad(
            {from + (p * radius), from + (q * radius), to + (q * radius), to + (p * radius)},
            {p, q, q, p}, {Vec2d(u0, 0.0), Vec2d(u1, 0.0), Vec2d(u1, along), Vec2d(u0, along)},
            material);
        mesh.triangle({from, from + (p * radius), from + (q * radius)}, -ahead,
                      {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, material);
        mesh.triangle({to, to + (p * radius), to + (q * radius)}, ahead,
                      {Vec2d(0.0, along), Vec2d(0.0, along), Vec2d(0.0, along)}, material);
    }
}

/// A hose or a cable hanging between two points.
void addHose(MeshWriter& mesh, const Vec3d& from, const Vec3d& to, double sagM, double radius)
{
    constexpr int kPieces = 6;
    const auto    at      = [&](int k) {
        const double t = static_cast<double>(k) / kPieces;
        return glm::mix(from, to, t) - (kY * (4.0 * sagM * t * (1.0 - t)));
    };
    for (int k = 0; k < kPieces; ++k)
    {
        addRod(mesh, at(k), at(k + 1), radius, 6, kRubber);
    }
}

/// A box with its long edges taken off, as folded sheet steel has them: `half` in all, `bevel` off
/// each edge along z. Its uv is measured from the middle of each face.
void addCase(MeshWriter& mesh, const Vec3d& middle, const Vec3d& half, double bevel,
             std::uint32_t material)
{
    const std::array<Vec2d, 8> round{
        Vec2d(half.x, -half.y + bevel),  Vec2d(half.x, half.y - bevel),
        Vec2d(half.x - bevel, half.y),   Vec2d(-half.x + bevel, half.y),
        Vec2d(-half.x, half.y - bevel),  Vec2d(-half.x, -half.y + bevel),
        Vec2d(-half.x + bevel, -half.y), Vec2d(half.x - bevel, -half.y)};
    for (std::size_t k = 0; k < round.size(); ++k)
    {
        const Vec2d& a = round.at(k);
        const Vec2d& b = round.at((k + 1) % round.size());
        const Vec2d  n = glm::normalize(Vec2d(b.y - a.y, a.x - b.x));
        // Upright faces: v is the height. Level ones: v runs across.
        const bool   upright = std::abs(n.x) > 0.8;
        const double va      = upright ? a.y : a.x;
        const double vb      = upright ? b.y : b.x;
        mesh.quad({middle + Vec3d(a.x, a.y, -half.z), middle + Vec3d(b.x, b.y, -half.z),
                   middle + Vec3d(b.x, b.y, half.z), middle + Vec3d(a.x, a.y, half.z)},
                  Vec3d(n.x, n.y, 0.0),
                  {Vec2d(-half.z, va), Vec2d(-half.z, vb), Vec2d(half.z, vb), Vec2d(half.z, va)},
                  material);
    }
    for (const double end : {-1.0, 1.0})
    {
        for (std::size_t k = 1; k + 1 < round.size(); ++k)
        {
            const auto at = [&](std::size_t i) {
                return middle + Vec3d(round.at(i).x, round.at(i).y, end * half.z);
            };
            mesh.triangle({at(0), at(k), at(k + 1)}, kZ * end,
                          {round.at(0), round.at(k), round.at(k + 1)}, material);
        }
    }
}

/// A wheel turned on a lathe: tread, rim, dished web and hub, seen from outside; its uv is where on
/// the disc a point is, in radii, or (0, 2) on the tread.
void addWheel(MeshWriter& mesh, const Vec3d& middle, double way, double radius)
{
    struct Ring
    {
        double r;
        double x;  // outward
    };
    constexpr int                 kSides = 32;
    constexpr std::array<Ring, 8> kRings{{{.r = 1.0, .x = 0.0},
                                          {.r = 0.99, .x = 0.052},
                                          {.r = 0.965, .x = 0.058},
                                          {.r = 0.84, .x = 0.058},
                                          {.r = 0.80, .x = 0.030},
                                          {.r = 0.40, .x = 0.012},
                                          {.r = 0.33, .x = 0.050},
                                          {.r = 0.0, .x = 0.056}}};
    for (std::size_t k = 0; k + 1 < kRings.size(); ++k)
    {
        const Ring& a     = kRings.at(k);
        const Ring& b     = kRings.at(k + 1);
        const bool  tread = k == 0;
        const Vec2d n = glm::normalize(Vec2d(b.x - a.x, (a.r - b.r) * radius));  // out, sideways
        for (int i = 0; i < kSides; ++i)
        {
            const double a0  = 2.0 * kPi * i / kSides;
            const double a1  = 2.0 * kPi * (i + 1) / kSides;
            const auto   rim = [](double t) { return Vec3d(0.0, std::cos(t), std::sin(t)); };
            const auto   at  = [&](const Ring& ring, double t) {
                return middle + (kX * (way * ring.x)) + (rim(t) * (ring.r * radius));
            };
            const auto facing = [&](double t) { return (rim(t) * n.x) + (kX * (way * n.y)); };
            const auto uv     = [&](const Ring& ring, double t) {
                return tread ? Vec2d(0.0, 2.0) : Vec2d(std::cos(t), std::sin(t)) * ring.r;
            };
            mesh.smoothQuad({at(a, a0), at(a, a1), at(b, a1), at(b, a0)},
                            {facing(a0), facing(a1), facing(a1), facing(a0)},
                            {uv(a, a0), uv(a, a1), uv(b, a1), uv(b, a0)}, kCarWheel);
        }
    }
}

/// Where the cross-section faces at a rib, blending the slopes either side of it.
Vec2d ribNormal(std::size_t r)
{
    const std::size_t below = r > 0 ? r - 1 : r;
    const std::size_t above = r + 1 < kRibs.size() ? r + 1 : r;
    const Vec2d       up(kRibs.at(above).half - kRibs.at(below).half,
                         kRibs.at(above).y - kRibs.at(below).y);
    return r + 1 == kRibs.size() ? Vec2d(0.0, 1.0) : glm::normalize(Vec2d(up.y, -up.x));
}

std::uint32_t ribMaterial(std::size_t r, std::uint32_t side)
{
    return kRibs.at(r).y >= 3.0 ? kCarRoof : side;
}

/// How far a car's doors stand back from its side, and between which ribs.
constexpr double      kDoorDeepM   = 0.038;
constexpr std::size_t kDoorFromRib = 1;
constexpr std::size_t kDoorToRib   = 6;
constexpr double      kLeafInM     = 1.232;  // the flat inner face of a leaf, from the middle
constexpr double      kDoorPaneM   = 1.25;   // a door's glass starts lower than a window's
constexpr double      kPaneMiddleM = 0.30;   // of the pane in a leaf, from where the leaves meet
constexpr double      kPaneHalfM   = 0.22;

constexpr std::array<Vec2d, 4> kNoUv{Vec2d(0.0), Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)};

/// How far a car's side is from its middle at a height: it leans in toward the roof.
double sideAt(double y)
{
    std::size_t r = 0;
    while (r + 2 < kRibs.size() && kRibs.at(r + 1).y < y)
    {
        ++r;
    }
    const Rib& low  = kRibs.at(r);
    const Rib& high = kRibs.at(r + 1);
    return std::lerp(low.half, high.half, std::clamp((y - low.y) / (high.y - low.y), 0.0, 1.0));
}

/// The depth of an opening in a lining at `in` from the car's middle, out to just short of the
/// outside, which stands `back` from the car's side; and a rim of trim round it, a little proud.
void addReveal(MeshWriter& mesh, double way, double in, double back, const Opening& opening,
               double sill, double head)
{
    constexpr double kShortM = 0.006;  // or it would show through from outside
    const double     z0      = opening.z - opening.half;
    const double     z1      = opening.z + opening.half;
    const auto       outside = [&](const Vec3d& at) {
        return Vec3d(way * std::max(sideAt(at.y) - back - kShortM, in), at.y, at.z);
    };
    const auto reveal = [&](const Vec3d& a, const Vec3d& b, const Vec3d& normal) {
        mesh.quad({a, b, outside(b), outside(a)}, normal,
                  {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, kInsideTrim);
    };
    const Vec3d a(way * in, sill, z0);
    const Vec3d b(way * in, sill, z1);
    const Vec3d c(way * in, head, z1);
    const Vec3d d(way * in, head, z0);
    reveal(a, b, kY);
    reveal(b, c, -kZ);
    reveal(c, d, -kY);
    reveal(d, a, kZ);
    for (const double y : {sill - 0.02, head + 0.02})
    {
        put(mesh, Vec3d(way * (in - 0.012), y, opening.z), Vec3d(0.014, 0.022, opening.half + 0.04),
            kInsideTrim);
    }
}

/// A strip of a body between two ribs, on one side, set in by `in`.
void addPlate(MeshWriter& mesh, std::size_t r, double way, double from, double to, double in)
{
    const Rib&  low     = kRibs.at(r);
    const Rib&  high    = kRibs.at(r + 1);
    const Vec2d normal0 = ribNormal(r);
    const Vec2d normal1 = ribNormal(r + 1);
    const auto  at      = [&](const Rib& rib, double z) {
        return Vec3d(way * (rib.half - in), rib.y, z);
    };
    const Vec3d n0(way * normal0.x, normal0.y, 0.0);
    const Vec3d n1(way * normal1.x, normal1.y, 0.0);
    mesh.smoothQuad({at(low, from), at(low, to), at(high, to), at(high, from)}, {n0, n0, n1, n1},
                    {Vec2d(from, low.y), Vec2d(to, low.y), Vec2d(to, high.y), Vec2d(from, high.y)},
                    ribMaterial(r, kCarShell));
}

/// One length of a body's sides and roof, with or without the part where doors are.
void addSides(MeshWriter& mesh, double from, double to, bool doorway)
{
    for (std::size_t r = 0; r + 1 < kRibs.size(); ++r)
    {
        if (doorway && r >= kDoorFromRib && r < kDoorToRib)
        {
            continue;
        }
        for (const double way : {-1.0, 1.0})
        {
            addPlate(mesh, r, way, from, to, 0.0);
        }
    }
}

/// A leaf of a door, half the doorway: a curved plate like the side it closes, standing back a
/// little; a flat lining with its pane; and rubber round the edge.
void addLeaf(MeshWriter& mesh, const Opening& door, double side, double way)
{
    const double meet = door.z;
    const double far  = door.z + (way * door.half);
    const double z0   = std::min(meet, far);
    const double z1   = std::max(meet, far);
    const auto   skin = [&](std::size_t r, double z) {
        return Vec3d(side * (kRibs.at(r).half - kDoorDeepM), kRibs.at(r).y, z);
    };
    const auto lining = [&](double y, double z) { return Vec3d(side * kLeafInM, y, z); };
    for (std::size_t r = kDoorFromRib; r < kDoorToRib; ++r)
    {
        addPlate(mesh, r, side, z0, z1, kDoorDeepM);
        for (const double z : {z0, z1})
        {
            mesh.quad({skin(r, z), skin(r + 1, z), lining(kRibs.at(r + 1).y, z),
                       lining(kRibs.at(r).y, z)},
                      kZ * (z > z0 ? 1.0 : -1.0), kNoUv, kRubber);
        }
    }
    const double foot = kRibs.at(kDoorFromRib).y;
    const double head = kRibs.at(kDoorToRib).y;
    mesh.quad({skin(kDoorFromRib, z0), skin(kDoorFromRib, z1), lining(foot, z1), lining(foot, z0)},
              -kY, kNoUv, kRubber);
    mesh.quad({skin(kDoorToRib, z0), skin(kDoorToRib, z1), lining(head, z1), lining(head, z0)}, kY,
              kNoUv, kRubber);

    // Its lining, round the pane.
    const double paneFrom = door.z + (way * kPaneMiddleM) - kPaneHalfM;
    const double paneTo   = paneFrom + (2.0 * kPaneHalfM);
    const auto   panel    = [&](double a, double b, double y0, double y1) {
        mesh.quad({lining(y0, a), lining(y0, b), lining(y1, b), lining(y1, a)}, kX * -side,
                  {Vec2d(a, y0), Vec2d(b, y0), Vec2d(b, y1), Vec2d(a, y1)}, kInsideWall);
    };
    panel(z0, paneFrom, foot, head);
    panel(paneTo, z1, foot, head);
    panel(paneFrom, paneTo, foot, kDoorPaneM);
    panel(paneFrom, paneTo, car_layout::kHeadM, head);
    addReveal(mesh, side, kLeafInM, kDoorDeepM,
              {.z = 0.5 * (paneFrom + paneTo), .half = kPaneHalfM}, kDoorPaneM, car_layout::kHeadM);
}

/// The straight part of a body, from one z to another, with holes for its doors and the rubber
/// round them.
void addShell(MeshWriter& mesh, double from, double to, std::span<const Opening> doors)
{
    double reached = from;
    for (const Opening& door : doors)
    {
        const double z0 = door.z - door.half;
        const double z1 = door.z + door.half;
        addSides(mesh, reached, z0, false);
        addSides(mesh, z0, z1, true);
        reached = z1;
        for (const double way : {-1.0, 1.0})
        {
            const auto at = [&](std::size_t r, double z, double in) {
                return Vec3d(way * (kRibs.at(r).half - in), kRibs.at(r).y, z);
            };
            const auto strip = [&](const std::array<Vec3d, 4>& corners, const Vec3d& normal) {
                mesh.quad(corners, normal, {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0)},
                          kRubber);
            };
            for (std::size_t r = kDoorFromRib; r < kDoorToRib; ++r)
            {
                strip({at(r, z0, 0.0), at(r + 1, z0, 0.0), at(r + 1, z0, kDoorDeepM),
                       at(r, z0, kDoorDeepM)},
                      kZ);
                strip({at(r, z1, 0.0), at(r + 1, z1, 0.0), at(r + 1, z1, kDoorDeepM),
                       at(r, z1, kDoorDeepM)},
                      -kZ);
            }
            strip({at(kDoorToRib, z0, 0.0), at(kDoorToRib, z1, 0.0), at(kDoorToRib, z1, kDoorDeepM),
                   at(kDoorToRib, z0, kDoorDeepM)},
                  -kY);
            strip({at(kDoorFromRib, z0, 0.0), at(kDoorFromRib, z1, 0.0),
                   at(kDoorFromRib, z1, kDoorDeepM), at(kDoorFromRib, z0, kDoorDeepM)},
                  kY);
        }
    }
    addSides(mesh, reached, to, false);
    // Its underside.
    mesh.quad({Vec3d(-kRibs[0].half, kRibs[0].y, from), Vec3d(kRibs[0].half, kRibs[0].y, from),
               Vec3d(kRibs[0].half, kRibs[0].y, to), Vec3d(-kRibs[0].half, kRibs[0].y, to)},
              -kY, {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, kCarUnder);
}

/// The flat end of a body where it joins the next car, and half the bellows between them.
void addJoin(MeshWriter& mesh, double way)
{
    const double z = way * kHalfLengthM;
    for (std::size_t r = 0; r + 1 < kRibs.size(); ++r)
    {
        const Rib& low  = kRibs.at(r);
        const Rib& high = kRibs.at(r + 1);
        mesh.quad({Vec3d(-low.half, low.y, z), Vec3d(low.half, low.y, z),
                   Vec3d(high.half, high.y, z), Vec3d(-high.half, high.y, z)},
                  kZ * way, {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, kCarUnder);
    }
    // Half the bellows: pleats of rubber round the way through, standing in and out by turns.
    const double  deep   = (0.5 * kCarPitchM) - kHalfLengthM + 0.01;
    constexpr int kFolds = 5;
    constexpr int kRound = 24;
    const auto    ring   = [&](int k, double in) {
        // A rounded doorway: a square power curve is close enough.
        const double t  = 2.0 * kPi * k / kRound;
        const double cx = std::cos(t);
        const double cy = std::sin(t);
        return Vec2d(std::copysign(std::pow(std::abs(cx), 0.45), cx) * (0.86 - in),
                     2.00 + (std::copysign(std::pow(std::abs(cy), 0.45), cy) * (1.14 - in)));
    };
    for (int fold = 0; fold < 2 * kFolds; ++fold)
    {
        const double z0  = z + (way * deep * fold / (2.0 * kFolds));
        const double z1  = z + (way * deep * (fold + 1) / (2.0 * kFolds));
        const double in0 = fold % 2 == 0 ? 0.075 : 0.0;
        const double in1 = 0.075 - in0;
        for (int k = 0; k < kRound; ++k)
        {
            const Vec2d a0  = ring(k, in0);
            const Vec2d b0  = ring(k + 1, in0);
            const Vec2d a1  = ring(k, in1);
            const Vec2d b1  = ring(k + 1, in1);
            const Vec2d out = glm::normalize(((a0 + b0) * 0.5) - Vec2d(0.0, 2.0));
            const Vec3d normal =
                glm::normalize(Vec3d(out.x, out.y, way * (in1 < in0 ? -0.9 : 0.9)));
            mesh.quad({Vec3d(a0.x, a0.y, z0), Vec3d(b0.x, b0.y, z0), Vec3d(b1.x, b1.y, z1),
                       Vec3d(a1.x, a1.y, z1)},
                      normal, {Vec2d(0.0, in0), Vec2d(1.0, in0), Vec2d(1.0, in1), Vec2d(0.0, in1)},
                      kRubber);
        }
    }
    // The coupling bar below it, a damper to either side, and the cables that hang across.
    const Vec3d joint(0.0, 0.62, z + (way * (deep + 0.01)));
    addRod(mesh, Vec3d(0.0, 0.62, z - (way * 0.7)), joint, 0.055, 10, kBogie);
    addCase(mesh, Vec3d(0.0, 0.62, z - (way * 0.10)), Vec3d(0.17, 0.10, 0.10), 0.02, kBogie);
    for (const double side : {-1.0, 1.0})
    {
        addHose(mesh, Vec3d(side * 0.42, 0.74, z), Vec3d(side * 0.42, 0.72, joint.z), 0.05, 0.022);
        addHose(mesh, Vec3d(side * 0.52, 0.76, z), Vec3d(side * 0.52, 0.72, joint.z), 0.07, 0.014);
        addRod(mesh, Vec3d(side * 1.02, 1.02, z), Vec3d(side * 1.02, 1.02, joint.z), 0.035, 8,
               kBogie);
    }
}

/// A point on a driving car's nose: `turn` runs from one side (0) round the front to the other (1).
Vec3d nosePoint(double rib, double turn)
{
    const auto   r    = std::min(static_cast<std::size_t>(rib), kRibs.size() - 2);
    const double t    = rib - static_cast<double>(r);
    const Rib&   a    = kRibs.at(r);
    const Rib&   b    = kRibs.at(r + 1);
    const double half = std::lerp(a.half, b.half, t);
    const double nose = std::lerp(a.nose, b.nose, t);
    const double side = std::cos(kPi * turn);  // +1 at the left side, -1 at the right
    const double on   = std::sin(kPi * turn);
    return {half * std::copysign(std::pow(std::abs(side), kNoseRound), side),
            std::lerp(a.y, b.y, t),
            car_layout::kNoseFromM + (nose * std::pow(std::max(on, 0.0), kNoseRound))};
}

Vec3d noseNormal(double rib, double turn)
{
    constexpr double kLittle = 0.01;
    const auto       last    = static_cast<double>(kRibs.size() - 1);
    const Vec3d      up =
        nosePoint(std::min(rib + 0.5, last), turn) - nosePoint(std::max(rib - 0.5, 0.0), turn);
    const Vec3d round = nosePoint(rib, std::min(turn + kLittle, 1.0)) -
                        nosePoint(rib, std::max(turn - kLittle, 0.0));
    const Vec3d out   = glm::cross(up, round);
    if (glm::length(out) < 1e-9 || rib > last - 0.75)
    {
        return kY;
    }
    const Vec3d normal = glm::normalize(out);
    const Vec3d point  = nosePoint(rib, turn);
    // Outward: away from a point inside the nose.
    return glm::dot(normal, point - Vec3d(0.0, 1.6, car_layout::kNoseFromM - 0.4)) < 0.0 ? -normal
                                                                                         : normal;
}

void addNose(MeshWriter& mesh)
{
    constexpr int kRound = 28;
    for (std::size_t r = 0; r + 1 < kRibs.size(); ++r)
    {
        for (int k = 0; k < kRound; ++k)
        {
            // Evenly along the curve rather than round it: closer together at the corners.
            const auto turn = [](int i) {
                const double t = static_cast<double>(i) / kRound;
                return t - (0.09 * std::sin(4.0 * kPi * t));
            };
            const auto                 r0 = static_cast<double>(r);
            const double               r1 = r0 + 1.0;
            const std::array<Vec3d, 4> corners{nosePoint(r0, turn(k)), nosePoint(r0, turn(k + 1)),
                                               nosePoint(r1, turn(k + 1)), nosePoint(r1, turn(k))};
            const std::array<Vec3d, 4> normals{noseNormal(r0, turn(k)), noseNormal(r0, turn(k + 1)),
                                               noseNormal(r1, turn(k + 1)),
                                               noseNormal(r1, turn(k))};
            mesh.smoothQuad(corners, normals,
                            {Vec2d(corners[0].z, corners[0].y), Vec2d(corners[1].z, corners[1].y),
                             Vec2d(corners[2].z, corners[2].y), Vec2d(corners[3].z, corners[3].y)},
                            ribMaterial(r, kCarCab));
        }
    }
    // The plough under it, the coupler and the floor.
    const double z = car_layout::kNoseFromM;
    for (int k = 0; k < kRound; ++k)
    {
        mesh.triangle({Vec3d(0.0, kRibs[0].y, z), nosePoint(0.0, static_cast<double>(k) / kRound),
                       nosePoint(0.0, static_cast<double>(k + 1) / kRound)},
                      -kY, {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, kCarUnder);
    }
    const Vec3d tip(0.0, 0.22, z + 1.72);
    for (const double way : {-1.0, 1.0})
    {
        const Vec3d a(way * 1.12, 0.26, z + 0.95);
        const Vec3d b(way * 1.18, 0.80, z + 1.02);
        const Vec3d c(0.0, 0.80, z + 1.60);
        const Vec3d n = glm::normalize(Vec3d(way * 0.55, 0.05, 1.0));
        mesh.quad({a, tip, c, b}, n, {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)},
                  kCarUnder);
    }
    // The coupler: its shank, the head with its plate and cone, and the cables' box under it.
    addRod(mesh, Vec3d(0.0, 0.60, z + 1.0), Vec3d(0.0, 0.60, z + 1.74), 0.055, 10, kBogie);
    addCase(mesh, Vec3d(0.0, 0.60, z + 1.80), Vec3d(0.15, 0.12, 0.075), 0.03, kBogie);
    addRod(mesh, Vec3d(0.055, 0.60, z + 1.87), Vec3d(0.055, 0.60, z + 1.93), 0.045, 10, kBogie);
    addRod(mesh, Vec3d(-0.065, 0.60, z + 1.87), Vec3d(-0.065, 0.60, z + 1.885), 0.050, 10,
           kCarUnder);
    addCase(mesh, Vec3d(0.0, 0.43, z + 1.80), Vec3d(0.12, 0.045, 0.05), 0.01, kCarUnder);
    for (const double way : {-1.0, 1.0})
    {
        addHose(mesh, Vec3d(way * 0.30, 0.70, z + 1.35), Vec3d(way * 0.13, 0.60, z + 1.76), 0.10,
                0.016);
        // The guards that push whatever lies on the rails aside.
        mesh.bar(Vec3d(way * 0.5, 0.74, z + 0.62), Vec3d(way * 0.5, 0.10, z + 0.74), kX,
                 Vec2d(0.055, 0.014), kBogie);
    }
}

/// A case of equipment under a car.
struct Case
{
    static constexpr double kTopM = 0.60;
    double                  z;
    double                  half;    // along the car
    double                  bottom;  // above the rail head
    double                  out;     // how far from the middle its face is

    [[nodiscard]] constexpr double halfHeight() const { return 0.5 * (kTopM - bottom); }
    [[nodiscard]] constexpr double middle() const { return bottom + halfHeight(); }
};

/// The slats of a lid that breathes, about `at` along the car.
void addLouvres(MeshWriter& mesh, const Case& box, double way, double at)
{
    const double half = box.halfHeight();
    for (int slat = 0; slat < 6; ++slat)
    {
        const double y = box.middle() - (0.42 * half) + (slat * 0.24 * half);
        mesh.quad({Vec3d(way * (box.out + 0.009), y + 0.014, at - (0.36 * box.half)),
                   Vec3d(way * (box.out + 0.009), y + 0.014, at + (0.36 * box.half)),
                   Vec3d(way * (box.out + 0.023), y - 0.004, at + (0.36 * box.half)),
                   Vec3d(way * (box.out + 0.023), y - 0.004, at - (0.36 * box.half))},
                  glm::normalize(Vec3d(way, 0.8, 0.0)),
                  {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, kCarCase);
        mesh.quad({Vec3d(way * (box.out + 0.009), y - 0.004, at - (0.36 * box.half)),
                   Vec3d(way * (box.out + 0.009), y - 0.004, at + (0.36 * box.half)),
                   Vec3d(way * (box.out + 0.023), y - 0.004, at + (0.36 * box.half)),
                   Vec3d(way * (box.out + 0.023), y - 0.004, at - (0.36 * box.half))},
                  -kY, {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, kCarUnder);
    }
}

/// A case on its brackets, with its lids. `way` is the side of the car it hangs at.
void addEquipment(MeshWriter& mesh, const Case& box, double way)
{
    const double half = box.halfHeight();
    const double deep = 0.36;
    addCase(mesh, Vec3d(way * (box.out - deep), box.middle(), box.z), Vec3d(deep, half, box.half),
            0.022, kCarCase);
    // Its two lids stand a little proud, box with a pair of latches; some breathe.
    const double middle = box.middle();
    for (const double lid : {-0.49, 0.49})
    {
        const double at = box.z + (lid * box.half);
        put(mesh, Vec3d(way * box.out, middle, at),
            Vec3d(0.009, half - 0.030, (0.47 * box.half) - 0.006), kCarCase);
        for (const double latch : {-0.24, 0.24})
        {
            put(mesh,
                Vec3d(way * (box.out + 0.011), middle - half + 0.055, at + (latch * box.half)),
                Vec3d(0.006, 0.016, 0.010), kBogie);
        }
        if ((lid > 0.0) == (box.half > 0.7))
        {
            addLouvres(mesh, box, way, at);
        }
    }
    for (const double end : {-0.72, 0.72})
    {
        put(mesh, Vec3d(way * (box.out - 0.10), 0.62, box.z + (end * box.half)),
            Vec3d(0.06, 0.035, 0.03), kBogie);
    }
}

/// A reservoir of compressed air, lying along the car in two straps.
void addReservoir(MeshWriter& mesh, const Vec3d& middle)
{
    const auto ahead = [&middle](double by) { return Vec3d(middle.x, middle.y, middle.z + by); };
    addRod(mesh, ahead(-0.34), ahead(0.34), 0.13, 14, kBogie);
    for (const double end : {-0.2, 0.2})
    {
        addRod(mesh, Vec3d(middle.x, middle.y, middle.z + end - 0.012),
               Vec3d(middle.x, middle.y, middle.z + end + 0.012), 0.137, 14, kCarUnder);
    }
}

/// What hangs under a car between its bogies: the solebar, cases of equipment with their brackets,
/// air reservoirs, pipes and cables along it all, and a step at each door.
void addUnderframe(MeshWriter& mesh, std::span<const Opening> doors, bool driving)
{
    // Not the same on both sides, nor on both kinds of car.
    constexpr std::array<Case, 4> kLeft{{{.z = -3.05, .half = 0.62, .bottom = 0.34, .out = 1.23},
                                         {.z = -1.35, .half = 0.90, .bottom = 0.30, .out = 1.26},
                                         {.z = 1.72, .half = 0.74, .bottom = 0.36, .out = 1.22},
                                         {.z = 3.10, .half = 0.46, .bottom = 0.42, .out = 1.18}}};
    constexpr std::array<Case, 4> kRight{{{.z = -2.75, .half = 0.95, .bottom = 0.32, .out = 1.26},
                                          {.z = -0.95, .half = 0.60, .bottom = 0.38, .out = 1.20},
                                          {.z = 0.55, .half = 0.62, .bottom = 0.30, .out = 1.25},
                                          {.z = 2.75, .half = 0.85, .bottom = 0.35, .out = 1.23}}};
    for (const double way : {-1.0, 1.0})
    {
        // The solebar, a channel whose web stands back between its lips.
        for (const auto& [y, tall, out] :
             {std::array<double, 3>{0.755, 0.022, 1.27}, std::array<double, 3>{0.625, 0.016, 1.24},
              std::array<double, 3>{0.69, 0.060, 1.18}})
        {
            put(mesh, Vec3d(way * (out - 0.05), y, -0.4), Vec3d(0.05, tall, 7.55), kCarUnder);
        }
        for (int k = -7; k <= 7; ++k)
        {
            put(mesh, Vec3d(way * 1.20, 0.69, k - 0.4), Vec3d(0.025, 0.055, 0.012), kCarUnder);
        }
        for (const Case& each : (way > 0.0) == driving ? kLeft : kRight)
        {
            addEquipment(mesh, each, way);
        }
        // Two reservoirs in their straps, where the cases leave room.
        const double tank = (way > 0.0) == driving ? 0.28 : 1.52;
        addReservoir(mesh, Vec3d(way * 1.05, 0.45, tank));
        addReservoir(mesh, Vec3d(way * 0.72, 0.45, tank));
        // Pipes and conduits run the length of it, clipped up.
        for (const auto& [x, y, r] :
             {std::array<double, 3>{1.12, 0.585, 0.014}, std::array<double, 3>{1.06, 0.590, 0.020},
              std::array<double, 3>{1.00, 0.585, 0.012}})
        {
            addRod(mesh, Vec3d(way * x, y, -7.4), Vec3d(way * x, y, driving ? 5.9 : 7.4), r, 6,
                   kBogie);
        }
        addHose(mesh, Vec3d(way * 1.08, 0.58, -4.15), Vec3d(way * 0.95, 0.60, -4.75), 0.14, 0.016);
        addHose(mesh, Vec3d(way * 1.02, 0.58, 4.15), Vec3d(way * 0.95, 0.60, 4.75), 0.12, 0.016);
        for (const Opening& door : doors)
        {
            // The step, on its two brackets.
            put(mesh, Vec3d(way * 1.27, 0.53, door.z), Vec3d(0.10, 0.012, door.half - 0.06),
                kBogie);
            for (const double end : {-0.45, 0.45})
            {
                mesh.bar(Vec3d(way * 1.22, 0.72, door.z + end),
                         Vec3d(way * 1.26, 0.53, door.z + end), kX, Vec2d(0.020, 0.008), kBogie);
            }
        }
    }
}

/// A single-arm pantograph raised to the wire, on its insulators.
void addPantograph(MeshWriter& mesh, double z)
{
    constexpr double kBaseM = 3.80;
    for (const double x : {-0.42, 0.42})
    {
        for (const double dz : {-0.45, 0.45})
        {
            put(mesh, Vec3d(x, 3.63, z + dz), Vec3d(0.05, 0.15, 0.05), kInsulator);
        }
        put(mesh, Vec3d(x, kBaseM, z), Vec3d(0.03, 0.03, 0.6), kPantograph);
    }
    for (const double dz : {-0.55, 0.55})
    {
        put(mesh, Vec3d(0.0, kBaseM, z + dz), Vec3d(0.45, 0.03, 0.03), kPantograph);
    }
    const Vec3d foot(0.0, kBaseM + 0.03, z + 0.45);
    const Vec3d knee(0.0, 4.46, z - 0.95);
    const Vec3d head(0.0, kContactWireM - 0.10, z + 0.12);
    mesh.bar(foot, knee, kX, Vec2d(0.035, 0.045), kPantograph);
    mesh.bar(foot + Vec3d(0.0, 0.0, -0.25), knee + Vec3d(0.0, -0.10, 0.02), kX, Vec2d(0.015, 0.015),
             kPantograph);
    for (const double x : {-0.16, 0.16})
    {
        mesh.bar(knee + Vec3d(0.2 * x, 0.0, 0.0), head + Vec3d(x, 0.0, 0.0), kX, Vec2d(0.02, 0.02),
                 kPantograph);
    }
    for (const double dz : {-0.17, 0.17})
    {
        put(mesh, head + Vec3d(0.0, 0.07, dz), Vec3d(0.62, 0.022, 0.03), kPantograph);
        for (const double way : {-1.0, 1.0})
        {
            // The horns turn down, so the wire can never get under them.
            mesh.bar(head + Vec3d(way * 0.62, 0.07, dz), head + Vec3d(way * 0.86, -0.08, dz), kX,
                     Vec2d(0.02, 0.02), kPantograph);
        }
    }
    put(mesh, head, Vec3d(0.30, 0.02, 0.17), kPantograph);
}

void addRoofKit(MeshWriter& mesh, bool driving)
{
    // An air conditioner on its feet: a case with its edges rolled over and a lid on top.
    const auto unit = [&mesh](double x, double z, const Vec3d& half) {
        addCase(mesh, Vec3d(x, 3.50 + half.y, z), half, 0.045, kCarKit);
        put(mesh, Vec3d(x, 3.505 + (2.0 * half.y), z), Vec3d(half.x - 0.12, 0.012, half.z - 0.10),
            kCarRoof);
        for (const double way : {-1.0, 1.0})
        {
            put(mesh, Vec3d(x + (way * half.x * 0.72), 3.44, z), Vec3d(0.04, 0.07, half.z - 0.06),
                kCarUnder);
        }
    };
    if (driving)
    {
        addPantograph(mesh, -5.3);
        // The cab's air conditioning, and the cable from the pantograph.
        unit(0.0, 4.9, Vec3d(0.66, 0.10, 0.80));
        unit(0.0, 0.9, Vec3d(0.80, 0.14, 1.75));
        unit(0.0, -2.4, Vec3d(0.60, 0.11, 0.80));
        mesh.bar(Vec3d(0.42, 3.80, -4.7), Vec3d(0.42, 3.80, -3.1), kY, Vec2d(0.015, 0.015),
                 kPantograph);
        put(mesh, Vec3d(0.42, 3.66, -3.1), Vec3d(0.05, 0.16, 0.05), kInsulator);
        return;
    }
    unit(0.0, 2.9, Vec3d(0.80, 0.14, 1.75));
    unit(0.0, -2.9, Vec3d(0.80, 0.14, 1.75));
    unit(0.35, 0.0, Vec3d(0.22, 0.08, 0.6));
}

/// A bogie as it is made: a frame outside the wheels, dipping between the axles; coil springs over
/// the axleboxes and an air spring under the body; dampers, tread brakes, sand pipes and motors.
CpuMesh buildTrueBogie()
{
    MeshWriter       mesh(Vec3d(0.0));
    constexpr double kWheelM = 0.39;
    constexpr double kAxleM  = 1.05;
    constexpr double kFrameM = 0.86;  // the frame's middle, from the track's
    for (const double z : {-kAxleM, kAxleM})
    {
        const double inward = z > 0.0 ? -1.0 : 1.0;  // toward the bogie's middle
        addRod(mesh, Vec3d(-0.8, kWheelM, z), Vec3d(0.8, kWheelM, z), 0.07, 12, kBogie);
        // The motor that drives it, and its gears.
        addRod(mesh, Vec3d(-0.27, 0.43, z + (inward * 0.42)),
               Vec3d(0.27, 0.43, z + (inward * 0.42)), 0.20, 14, kBogie);
        addCase(mesh, Vec3d(0.31, 0.41, z + (inward * 0.18)), Vec3d(0.05, 0.21, 0.36), 0.03,
                kBogie);
        for (const double way : {-1.0, 1.0})
        {
            const double rail = way * 0.5 * kRailGaugeM;
            // The tread runs on the rail's head and the flange inside it.
            addWheel(mesh, Vec3d(rail - (way * 0.012), kWheelM, z), way, kWheelM);
            addDrum(mesh, Vec3d(rail - (way * 0.045), kWheelM, z), kWheelM + 0.028, 0.013, 32,
                    kCarWheel);
            // The axlebox, its cover and three bolts.
            addCase(mesh, Vec3d(way * 0.85, kWheelM + 0.01, z), Vec3d(0.095, 0.115, 0.14), 0.03,
                    kBogie);
            addRod(mesh, Vec3d(way * 0.93, kWheelM, z), Vec3d(way * 0.972, kWheelM, z), 0.092, 18,
                   kBogie);
            addRod(mesh, Vec3d(way * 0.97, kWheelM, z), Vec3d(way * 0.985, kWheelM, z), 0.050, 14,
                   kBogie);
            for (int bolt = 0; bolt < 6; ++bolt)
            {
                const double a = kPi * (bolt + 0.5) / 3.0;
                const Vec3d  at(way * 0.972, kWheelM + (0.071 * std::cos(a)),
                                z + (0.071 * std::sin(a)));
                addRod(mesh, at, at + (kX * (way * 0.012)), 0.0095, 6, kCarUnder);
            }
            // Two coil springs stand on its wings and carry the frame.
            for (const double beside : {-0.215, 0.215})
            {
                put(mesh, Vec3d(way * kFrameM, kWheelM - 0.03, z + beside),
                    Vec3d(0.075, 0.016, 0.08), kBogie);
                addRod(mesh, Vec3d(way * kFrameM, kWheelM - 0.012, z + beside),
                       Vec3d(way * kFrameM, 0.625, z + beside), 0.062, 14, kSpring);
            }
            // The brake: a block on each wheel's tread, its hanger and the cylinder that pushes it.
            const double face = z + (inward * (kWheelM + 0.035));
            addCase(mesh, Vec3d(rail, kWheelM + 0.03, face), Vec3d(0.045, 0.13, 0.028), 0.01,
                    kCarUnder);
            mesh.bar(Vec3d(rail, kWheelM + 0.03, face + (inward * 0.02)),
                     Vec3d(rail, 0.70, face + (inward * 0.07)), kX, Vec2d(0.030, 0.014), kBogie);
            addRod(mesh, Vec3d(way * 0.62, kWheelM + 0.10, face + (inward * 0.05)),
                   Vec3d(way * 0.62, kWheelM + 0.10, face + (inward * 0.25)), 0.062, 12, kBogie);
            // Sand for wet rails, from a box on the frame's end down to where the wheel meets it.
            const double ahead = z - (inward * 0.36);
            addCase(mesh, Vec3d(way * 0.70, 0.64, z - (inward * 0.50)), Vec3d(0.08, 0.09, 0.07),
                    0.015, kBogie);
            addRod(mesh, Vec3d(way * 0.66, 0.56, z - (inward * 0.50)),
                   Vec3d(way * 0.52, 0.16, ahead - (inward * 0.06)), 0.014, 8, kRubber);
            addRod(mesh, Vec3d(way * 0.52, 0.16, ahead - (inward * 0.06)),
                   Vec3d(way * 0.505, 0.05, ahead), 0.012, 8, kBogie);
        }
    }
    for (const double way : {-1.0, 1.0})
    {
        // The frame: straight over the axles, dropping to where the body rests on it.
        struct Knot
        {
            double z;
            double y;
            double deep;
        };
        constexpr std::array<Knot, 6> kFrame{{{.z = -1.48, .y = 0.685, .deep = 0.050},
                                              {.z = -0.78, .y = 0.700, .deep = 0.070},
                                              {.z = -0.42, .y = 0.555, .deep = 0.090},
                                              {.z = 0.42, .y = 0.555, .deep = 0.090},
                                              {.z = 0.78, .y = 0.700, .deep = 0.070},
                                              {.z = 1.48, .y = 0.685, .deep = 0.050}}};
        constexpr double              kThickM = 0.068;
        for (std::size_t k = 0; k + 1 < kFrame.size(); ++k)
        {
            const Knot& a  = kFrame.at(k);
            const Knot& b  = kFrame.at(k + 1);
            const auto  at = [&](const Knot& knot, double x, double up) {
                return Vec3d(way * (kFrameM + (x * kThickM)), knot.y + (up * knot.deep), knot.z);
            };
            const auto side = [&](double x0, double u0, double x1, double u1, const Vec3d& normal) {
                mesh.quad({at(a, x0, u0), at(b, x0, u0), at(b, x1, u1), at(a, x1, u1)}, normal,
                          {Vec2d(a.z, u0 * a.deep), Vec2d(b.z, u0 * b.deep),
                           Vec2d(b.z, u1 * b.deep), Vec2d(a.z, u1 * a.deep)},
                          kBogie);
            };
            const double rise = (b.y - a.y) / (b.z - a.z);
            const Vec3d  up   = glm::normalize(Vec3d(0.0, 1.0, -rise));
            side(1.0, -0.82, 1.0, 0.82, kX * way);
            side(-1.0, -0.82, -1.0, 0.82, kX * -way);
            side(-0.82, 1.0, 0.82, 1.0, up);
            side(-0.82, -1.0, 0.82, -1.0, -up);
            side(1.0, 0.82, 0.82, 1.0, glm::normalize(up + (kX * way)));
            side(1.0, -0.82, 0.82, -1.0, glm::normalize(-up + (kX * way)));
        }
        for (const double end : {-1.0, 1.0})
        {
            put(mesh, Vec3d(way * kFrameM, 0.685, end * 1.482), Vec3d(0.066, 0.046, 0.004), kBogie);
        }
        // The air spring the body rides on: two rolls of rubber between plates.
        for (const auto& [y, r, tall] : {std::array<double, 3>{0.665, 0.165, 0.030},
                                         std::array<double, 3>{0.715, 0.180, 0.034}})
        {
            addRod(mesh, Vec3d(way * kFrameM, y - tall, 0.0), Vec3d(way * kFrameM, y + tall, 0.0),
                   r, 18, kRubber);
        }
        addRod(mesh, Vec3d(way * kFrameM, 0.745, 0.0), Vec3d(way * kFrameM, 0.775, 0.0), 0.15, 18,
               kBogie);
        // Dampers: one upright beside it, and a long one against swinging, from frame to body.
        const auto damper = [&](const Vec3d& foot, const Vec3d& top) {
            const Vec3d part = glm::mix(foot, top, 0.55);
            addRod(mesh, foot, part, 0.034, 12, kBogie);
            addRod(mesh, part, top, 0.026, 12, kCarUnder);
            for (const Vec3d& eye : {foot, top})
            {
                addRod(mesh, eye - (kX * 0.028), eye + (kX * 0.028), 0.036, 12, kCarUnder);
            }
        };
        damper(Vec3d(way * 1.00, 0.50, 0.30), Vec3d(way * 1.02, 0.77, 0.34));
        damper(Vec3d(way * 1.08, 0.62, -0.16), Vec3d(way * 1.08, 0.64, -0.96));
        put(mesh, Vec3d(way * 0.98, 0.60, -0.14), Vec3d(0.08, 0.035, 0.035), kBogie);
        // Hoses and wires from the body to the brakes and the axle's end.
        addHose(mesh, Vec3d(way * 1.00, 0.74, 0.58), Vec3d(way * 0.94, 0.58, 0.95), 0.05, 0.012);
        addHose(mesh, Vec3d(way * 0.99, kWheelM + 0.02, kAxleM), Vec3d(way * 0.95, 0.66, 0.74),
                0.03, 0.008);
        addHose(mesh, Vec3d(way * 0.99, kWheelM + 0.02, -kAxleM), Vec3d(way * 0.95, 0.66, -0.74),
                0.03, 0.008);
    }
    // Across the middle, from frame to frame.
    addCase(mesh, Vec3d(0.0, 0.56, 0.0), Vec3d(0.86, 0.085, 0.20), 0.03, kBogie);
    return mesh.take();
}

}  // namespace

CpuMesh buildDrivingCar()
{
    MeshWriter mesh(Vec3d(0.0));
    addShell(mesh, -kHalfLengthM, car_layout::kNoseFromM, car_layout::kDrivingDoors);
    addNose(mesh);
    addJoin(mesh, -1.0);
    addUnderframe(mesh, car_layout::kDrivingDoors, true);
    addRoofKit(mesh, true);
    return mesh.take();
}

CpuMesh buildCoach()
{
    MeshWriter mesh(Vec3d(0.0));
    addShell(mesh, -kHalfLengthM, kHalfLengthM, car_layout::kCoachDoors);
    addJoin(mesh, -1.0);
    addJoin(mesh, 1.0);
    addUnderframe(mesh, car_layout::kCoachDoors, false);
    addRoofKit(mesh, false);
    return mesh.take();
}

DoorSlide doorSlide(double open)
{
    // Clear of the side before it slides past it.
    return {.outM   = 0.125 * glm::smoothstep(0.0, 0.32, open),
            .alongM = 0.64 * glm::smoothstep(0.16, 1.0, open)};
}

CpuMesh buildDoors(bool driving)
{
    MeshWriter mesh(Vec3d(0.0));
    for (const Opening& door : car_layout::doors(driving))
    {
        for (const double side : {-1.0, 1.0})
        {
            addLeaf(mesh, door, side, -1.0);
            addLeaf(mesh, door, side, 1.0);
        }
    }
    return mesh.take();
}

CpuMesh buildDoorLeaves(bool driving, double side, double way)
{
    MeshWriter mesh(Vec3d(0.0));
    for (const Opening& door : car_layout::doors(driving))
    {
        addLeaf(mesh, door, side, way);
    }
    return mesh.take();
}

CpuMesh buildBogie(bool details)
{
    if (details)
    {
        return buildTrueBogie();
    }
    MeshWriter       mesh(Vec3d(0.0));
    constexpr double kWheelM = 0.39;
    constexpr double kAxleM  = 1.05;
    for (const double z : {-kAxleM, kAxleM})
    {
        for (const double way : {-1.0, 1.0})
        {
            // The tread runs on the rail's head and the flange inside it.
            addDrum(mesh, Vec3d(way * 0.5 * kRailGaugeM, kWheelM, z), kWheelM, 0.055, 24,
                    kCarWheel);
            addDrum(mesh, Vec3d(way * ((0.5 * kRailGaugeM) - 0.065), kWheelM, z), kWheelM + 0.028,
                    0.014, 24, kCarWheel);
            put(mesh, Vec3d(way * 0.86, kWheelM + 0.02, z), Vec3d(0.10, 0.13, 0.15), kCarUnder);
            addDrum(mesh, Vec3d(way * 0.97, kWheelM + 0.02, z), 0.09, 0.02, 12, kCarKit);
            // The spring over the axlebox.
            put(mesh, Vec3d(way * 0.86, kWheelM + 0.24, z), Vec3d(0.07, 0.08, 0.07), kCarWheel);
        }
        addDrum(mesh, Vec3d(0.0, kWheelM, z), 0.07, 0.8, 10, kCarUnder);
    }
    for (const double way : {-1.0, 1.0})
    {
        const auto side = [&](double z0, double y0, double z1, double y1) {
            mesh.bar(Vec3d(way * 0.86, y0, z0), Vec3d(way * 0.86, y1, z1), kY, Vec2d(0.05, 0.085),
                     kCarUnder);
        };
        // The frame dips between the axles, where the body rests on it.
        side(-1.5, 0.70, -0.75, 0.70);
        side(-0.78, 0.72, -0.42, 0.52);
        side(-0.45, 0.52, 0.45, 0.52);
        side(0.42, 0.52, 0.78, 0.72);
        side(0.75, 0.70, 1.5, 0.70);
        put(mesh, Vec3d(way * 0.86, 0.68, 0.0), Vec3d(0.13, 0.09, 0.24), kCarWheel);
        put(mesh, Vec3d(way * 0.98, 0.62, 0.0), Vec3d(0.02, 0.16, 0.03), kCarKit);
    }
    put(mesh, Vec3d(0.0, 0.56, 0.0), Vec3d(0.86, 0.10, 0.22), kCarUnder);
    return mesh.take();
}

CpuMesh buildFarCar()
{
    MeshWriter mesh(Vec3d(0.0));
    // Two boxes: the car itself (without its ends' gaps, which would only flicker), and its roof.
    constexpr double kLongM = 0.5 * kCarPitchM;
    for (const double way : {-1.0, 1.0})
    {
        mesh.quad({Vec3d(way * 1.35, 0.4, -kLongM), Vec3d(way * 1.35, 0.4, kLongM),
                   Vec3d(way * 1.30, 3.05, kLongM), Vec3d(way * 1.30, 3.05, -kLongM)},
                  kX * way, {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, kCarFar);
        mesh.quad({Vec3d(way * 1.30, 3.05, -kLongM), Vec3d(way * 1.30, 3.05, kLongM),
                   Vec3d(0.0, 3.56, kLongM), Vec3d(0.0, 3.56, -kLongM)},
                  glm::normalize(Vec3d(way * 0.4, 1.0, 0.0)),
                  {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, kCarFar);
        mesh.quad({Vec3d(-1.35, 0.4, way * kLongM), Vec3d(1.35, 0.4, way * kLongM),
                   Vec3d(1.30, 3.05, way * kLongM), Vec3d(-1.30, 3.05, way * kLongM)},
                  kZ * way, {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, kCarFar);
    }
    return mesh.take();
}

namespace
{

constexpr double kInHalfM  = car_layout::kWallM;  // the lining stands in from the shell
constexpr double kCeilingM = car_layout::kCeilingM;

/// A doorway from inside: its jambs, its head, and the sill one steps over, out to the leaves.
void addDoorway(MeshWriter& mesh, double way, const Opening& door)
{
    const double z0   = door.z - door.half;
    const double z1   = door.z + door.half;
    const double head = car_layout::kDoorHeadM;
    const auto   at   = [&](double x, double y, double z) { return Vec3d(way * x, y, z); };
    for (std::size_t r = kDoorFromRib; r < kDoorToRib; ++r)
    {
        const double y0 = std::max(kRibs.at(r).y, kCarFloorM);
        const double y1 = kRibs.at(r + 1).y;
        const double x0 = kRibs.at(r).half - kDoorDeepM;
        const double x1 = kRibs.at(r + 1).half - kDoorDeepM;
        for (const double end : {-1.0, 1.0})
        {
            const double z = end < 0.0 ? z0 : z1;
            mesh.quad({at(kInHalfM, y0, z), at(x0, y0, z), at(x1, y1, z), at(kInHalfM, y1, z)},
                      kZ * -end, kNoUv, kInsideTrim);
        }
    }
    const double topM = kRibs.at(kDoorToRib).half - kDoorDeepM;
    mesh.quad(
        {at(kInHalfM, head, z0), at(kInHalfM, head, z1), at(topM, head, z1), at(topM, head, z0)},
        -kY, kNoUv, kInsideTrim);
    // The floor goes on to the edge, over a plate that closes the gap under it; a strip of light
    // metal says where the edge is.
    const double edge = kRibs.at(kDoorFromRib).half - kDoorDeepM;
    const double foot = kRibs.at(kDoorFromRib).y;
    const double sill = edge - 0.07;
    mesh.quad({at(kInHalfM, kCarFloorM, z0), at(kInHalfM, kCarFloorM, z1), at(sill, kCarFloorM, z1),
               at(sill, kCarFloorM, z0)},
              kY, {Vec2d(kInHalfM, z0), Vec2d(kInHalfM, z1), Vec2d(sill, z1), Vec2d(sill, z0)},
              kInsideFloor);
    mesh.quad({at(sill, kCarFloorM, z0), at(sill, kCarFloorM, z1), at(edge, kCarFloorM, z1),
               at(edge, kCarFloorM, z0)},
              kY, kNoUv, kInsideTrim);
    mesh.quad({at(edge, foot, z0), at(edge, foot, z1), at(edge, kCarFloorM, z1),
               at(edge, kCarFloorM, z0)},
              kX * way, kNoUv, kInsideTrim);
}

/// The lining of one side: below, between and above the windows, the depth of each opening, and the
/// doorways, which `doorway` tells from windows.
void addLining(MeshWriter& mesh, double way, double from, double to,
               const std::vector<Opening>& openings, const auto& doorway)
{
    const auto panel = [&](double z0, double z1, double y0, double y1) {
        if (z1 - z0 < 1e-3)
        {
            return;
        }
        mesh.quad({Vec3d(way * kInHalfM, y0, z0), Vec3d(way * kInHalfM, y0, z1),
                   Vec3d(way * kInHalfM, y1, z1), Vec3d(way * kInHalfM, y1, z0)},
                  kX * -way, {Vec2d(z0, y0), Vec2d(z1, y0), Vec2d(z1, y1), Vec2d(z0, y1)},
                  kInsideWall);
    };
    double reached = from;
    for (const Opening& opening : openings)
    {
        const double z0 = opening.z - opening.half;
        const double z1 = opening.z + opening.half;
        panel(reached, z0, kCarFloorM, kCeilingM);
        if (doorway(opening))
        {
            panel(z0, z1, car_layout::kDoorHeadM, kCeilingM);
            addDoorway(mesh, way, opening);
        }
        else
        {
            panel(z0, z1, kCarFloorM, car_layout::kSillM);
            panel(z0, z1, car_layout::kHeadM, kCeilingM);
            addReveal(mesh, way, kInHalfM, 0.0, opening, car_layout::kSillM, car_layout::kHeadM);
        }
        reached = z1;
    }
    panel(reached, to, kCarFloorM, kCeilingM);
}

/// A pair of seats side by side, their backs at `z`, facing `ahead` (car_layout::SeatRow).
void addSeats(MeshWriter& mesh, double way, double z, double ahead)
{
    const double middle = way * 0.735;
    for (const double x : {middle - 0.225, middle + 0.225})
    {
        put(mesh, Vec3d(x, 1.42, z + (ahead * 0.33)), Vec3d(0.205, 0.05, 0.23), kInsideSeat);
        put(mesh, Vec3d(x, 1.80, z + (ahead * 0.09)), Vec3d(0.205, 0.36, 0.04), kInsideSeat);
        put(mesh, Vec3d(x, 2.20, z + (ahead * 0.09)), Vec3d(0.15, 0.08, 0.045), kInsideSeat);
    }
    put(mesh, Vec3d(middle, 1.20, z + (ahead * 0.30)), Vec3d(0.05, 0.2, 0.12), kInsideTrim);
    put(mesh, Vec3d(way * 0.265, 1.72, z + (ahead * 0.15)), Vec3d(0.018, 0.02, 0.16), kInsideTrim);
}

}  // namespace

CpuMesh buildCarInside(bool driving)
{
    MeshWriter   mesh(Vec3d(0.0));
    const double from = car_layout::kBackWallM;
    const double to   = car_layout::frontWall(driving);

    const std::span<const Opening> doors = car_layout::doors(driving);
    const std::span<const Opening> windows =
        driving ? std::span<const Opening>(car_layout::kDrivingWindows) : car_layout::kCoachWindows;
    std::vector<Opening> openings(windows.begin(), windows.end());
    openings.insert(openings.end(), doors.begin(), doors.end());
    std::ranges::sort(openings, {}, &Opening::z);
    const auto doorway = [&](const Opening& opening) {
        return std::ranges::any_of(doors, [&](const Opening& d) { return d.z == opening.z; });
    };
    for (const double way : {-1.0, 1.0})
    {
        addLining(mesh, way, from, to, openings, doorway);
        // Racks over the windows, but not over the doors, where people stand.
        double     reached = from;
        const auto rack    = [&](double until) {
            put(mesh, Vec3d(way * 1.02, 2.80, 0.5 * (reached + until)),
                Vec3d(0.17, 0.012, 0.5 * (until - reached)), kInsideTrim);
        };
        for (const Opening& door : doors)
        {
            rack(door.z - door.half - 0.10);
            reached = door.z + door.half + 0.10;
        }
        rack(to);
        // A strip light to each side.
        mesh.quad(
            {Vec3d(way * 0.62, kCeilingM - 0.004, from), Vec3d(way * 0.74, kCeilingM - 0.004, from),
             Vec3d(way * 0.74, kCeilingM - 0.004, to), Vec3d(way * 0.62, kCeilingM - 0.004, to)},
            -kY, {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, kInsideLamp);
        // Seats in bays, one window to each, with a little table under it.
        for (const car_layout::SeatRow& row : car_layout::seats(driving))
        {
            addSeats(mesh, way, row.back, row.facing);
            if (row.facing > 0.0 && row.back > from + 1.0)
            {
                put(mesh, Vec3d(way * 1.08, 1.70, row.back + 0.98), Vec3d(0.14, 0.012, 0.22),
                    kInsideTrim);
            }
        }
        for (const double z : car_layout::poles(driving))
        {
            put(mesh, Vec3d(way * car_layout::kPoleM, 0.5 * (kCarFloorM + kCeilingM), z),
                Vec3d(car_layout::kPoleHalfM, 0.5 * (kCeilingM - kCarFloorM),
                      car_layout::kPoleHalfM),
                kInsideTrim);
        }
    }
    mesh.quad(
        {Vec3d(-kInHalfM, kCarFloorM, from), Vec3d(kInHalfM, kCarFloorM, from),
         Vec3d(kInHalfM, kCarFloorM, to), Vec3d(-kInHalfM, kCarFloorM, to)},
        kY,
        {Vec2d(-kInHalfM, from), Vec2d(kInHalfM, from), Vec2d(kInHalfM, to), Vec2d(-kInHalfM, to)},
        kInsideFloor);
    mesh.quad(
        {Vec3d(-kInHalfM, kCeilingM, from), Vec3d(kInHalfM, kCeilingM, from),
         Vec3d(kInHalfM, kCeilingM, to), Vec3d(-kInHalfM, kCeilingM, to)},
        -kY,
        {Vec2d(-kInHalfM, from), Vec2d(kInHalfM, from), Vec2d(kInHalfM, to), Vec2d(-kInHalfM, to)},
        kInsideWall);
    for (const double way : {-1.0, 1.0})
    {
        const double z = way < 0.0 ? from : to;
        mesh.quad({Vec3d(-kInHalfM, kCarFloorM, z), Vec3d(kInHalfM, kCarFloorM, z),
                   Vec3d(kInHalfM, kCeilingM, z), Vec3d(-kInHalfM, kCeilingM, z)},
                  kZ * -way,
                  {Vec2d(-kInHalfM, kCarFloorM), Vec2d(kInHalfM, kCarFloorM),
                   Vec2d(kInHalfM, kCeilingM), Vec2d(-kInHalfM, kCeilingM)},
                  kInsideWall);
        put(mesh, Vec3d(0.0, 1.95, z - (way * 0.02)), Vec3d(0.42, 0.95, 0.02), kInsideTrim);
        put(mesh, Vec3d(0.0, 2.2, z - (way * 0.045)), Vec3d(0.28, 0.5, 0.01), kInsideFloor);
    }
    return mesh.take();
}

}  // namespace StarshipSimulator
