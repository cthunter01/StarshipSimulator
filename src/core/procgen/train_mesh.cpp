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
constexpr std::array<Rib, 14> kRibs{{{0.78, 1.31, 1.62},
                                     {0.92, 1.35, 1.70},
                                     {1.30, 1.35, 1.75},
                                     {1.72, 1.35, 1.72},
                                     {2.05, 1.345, 1.60},
                                     {2.45, 1.325, 1.36},
                                     {2.78, 1.29, 1.12},
                                     {3.00, 1.22, 0.93},
                                     {3.17, 1.10, 0.74},
                                     {3.31, 0.92, 0.55},
                                     {3.42, 0.68, 0.36},
                                     {3.49, 0.44, 0.19},
                                     {3.525, 0.20, 0.07},
                                     {3.53, 0.0, 0.0}}};
constexpr double              kNoseRound = 2.0 / 2.9;  // how square the nose is, seen from above

const Vec3d kX(1.0, 0.0, 0.0);
const Vec3d kY(0.0, 1.0, 0.0);
const Vec3d kZ(0.0, 0.0, 1.0);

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

/// The straight part of a body, from one z to another.
void addShell(MeshWriter& mesh, double from, double to)
{
    for (std::size_t r = 0; r + 1 < kRibs.size(); ++r)
    {
        const Rib&  low     = kRibs.at(r);
        const Rib&  high    = kRibs.at(r + 1);
        const Vec2d normal0 = ribNormal(r);
        const Vec2d normal1 = ribNormal(r + 1);
        for (const double way : {-1.0, 1.0})
        {
            const auto at = [&](const Rib& rib, double z) {
                return Vec3d(way * rib.half, rib.y, z);
            };
            const Vec3d n0(way * normal0.x, normal0.y, 0.0);
            const Vec3d n1(way * normal1.x, normal1.y, 0.0);
            mesh.smoothQuad(
                {at(low, from), at(low, to), at(high, to), at(high, from)}, {n0, n0, n1, n1},
                {Vec2d(from, low.y), Vec2d(to, low.y), Vec2d(to, high.y), Vec2d(from, high.y)},
                ribMaterial(r, kCarShell));
        }
    }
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
    const double half = 0.5 * (0.5 * kCarPitchM - kHalfLengthM) + 0.03;
    // A few folds, so it does not look like a plank.
    for (int fold = 0; fold < 3; ++fold)
    {
        const double at = z + (way * (half * 2.0 * (fold + 0.5) / 3.0));
        put(mesh, Vec3d(0.0, 1.98, at), Vec3d(0.72, 1.06, half / 5.0), kCarUnder);
        put(mesh, Vec3d(0.0, 1.98, at), Vec3d(0.66, 1.00, half / 3.0), kCarUnder);
    }
    put(mesh, Vec3d(0.0, 0.70, z + (way * half)), Vec3d(0.07, 0.07, half), kCarUnder);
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
    mesh.quad({Vec3d(-1.31, 0.78, z), Vec3d(1.31, 0.78, z), Vec3d(0.9, 0.78, z + 1.5),
               Vec3d(-0.9, 0.78, z + 1.5)},
              -kY, {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, kCarUnder);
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
    addDrum(mesh, Vec3d(0.0, 0.62, z + 1.78), 0.10, 0.17, 12, kCarUnder);
    put(mesh, Vec3d(0.0, 0.62, z + 1.6), Vec3d(0.06, 0.06, 0.2), kCarUnder);
}

/// The boxes under a car between its bogies, the solebar, and steps at its doors.
void addUnderframe(MeshWriter& mesh, std::span<const Opening> doors)
{
    for (const double way : {-1.0, 1.0})
    {
        put(mesh, Vec3d(way * 1.16, 0.70, -0.4), Vec3d(0.05, 0.09, 7.4), kCarUnder);
        put(mesh, Vec3d(way * 0.82, 0.48, 1.2), Vec3d(0.36, 0.20, 1.25), kCarUnder);
        put(mesh, Vec3d(way * 0.86, 0.50, -1.6), Vec3d(0.32, 0.17, 0.95), kCarUnder);
        put(mesh, Vec3d(way * 0.80, 0.47, -3.0), Vec3d(0.28, 0.15, 0.30), kCarUnder);
        for (const Opening& door : doors)
        {
            put(mesh, Vec3d(way * 1.27, 0.55, door.z), Vec3d(0.10, 0.02, door.half - 0.06),
                kCarUnder);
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
    if (driving)
    {
        addPantograph(mesh, -5.3);
        // The cab's air conditioning, and the cable from the pantograph.
        put(mesh, Vec3d(0.0, 3.58, 4.9), Vec3d(0.72, 0.13, 0.85), kCarKit);
        put(mesh, Vec3d(0.0, 3.60, 0.9), Vec3d(0.80, 0.14, 1.75), kCarKit);
        put(mesh, Vec3d(0.0, 3.58, -2.4), Vec3d(0.62, 0.12, 0.85), kCarKit);
        mesh.bar(Vec3d(0.42, 3.80, -4.7), Vec3d(0.42, 3.80, -3.1), kY, Vec2d(0.015, 0.015),
                 kPantograph);
        put(mesh, Vec3d(0.42, 3.66, -3.1), Vec3d(0.05, 0.16, 0.05), kInsulator);
        return;
    }
    put(mesh, Vec3d(0.0, 3.60, 2.9), Vec3d(0.80, 0.14, 1.75), kCarKit);
    put(mesh, Vec3d(0.0, 3.60, -2.9), Vec3d(0.80, 0.14, 1.75), kCarKit);
    put(mesh, Vec3d(0.35, 3.56, 0.0), Vec3d(0.2, 0.09, 0.6), kCarKit);
}

}  // namespace

CpuMesh buildDrivingCar()
{
    MeshWriter mesh(Vec3d(0.0));
    addShell(mesh, -kHalfLengthM, car_layout::kNoseFromM);
    addNose(mesh);
    addJoin(mesh, -1.0);
    addUnderframe(mesh, car_layout::kDrivingDoors);
    addRoofKit(mesh, true);
    return mesh.take();
}

CpuMesh buildCoach()
{
    MeshWriter mesh(Vec3d(0.0));
    addShell(mesh, -kHalfLengthM, kHalfLengthM);
    addJoin(mesh, -1.0);
    addJoin(mesh, 1.0);
    addUnderframe(mesh, car_layout::kCoachDoors);
    addRoofKit(mesh, false);
    return mesh.take();
}

CpuMesh buildBogie()
{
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

constexpr double kInHalfM   = 1.22;  // the lining stands in from the shell
constexpr double kCeilingM  = 3.02;
constexpr double kSkinHalfM = 1.335;
constexpr double kDoorPaneM = 1.25;  // a door's glass starts lower than a window's

/// The lining of one side: below, between and above the windows, and the depth of each opening.
void addLining(MeshWriter& mesh, double way, double from, double to,
               const std::vector<Opening>& openings)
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
        const bool   door = opening.half < 0.61;  // the pane in a door is narrower than a window
        const double sill = door ? kDoorPaneM : car_layout::kSillM;
        const double head = car_layout::kHeadM;
        const double z0   = opening.z - opening.half;
        const double z1   = opening.z + opening.half;
        panel(reached, z0, kCarFloorM, kCeilingM);
        panel(z0, z1, kCarFloorM, sill);
        panel(z0, z1, head, kCeilingM);
        const auto reveal = [&](const Vec3d& a, const Vec3d& b, const Vec3d& normal) {
            const Vec3d out(way * (kSkinHalfM - kInHalfM), 0.0, 0.0);
            mesh.quad({a, b, b + out, a + out}, normal,
                      {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, kInsideTrim);
        };
        const Vec3d a(way * kInHalfM, sill, z0);
        const Vec3d b(way * kInHalfM, sill, z1);
        const Vec3d c(way * kInHalfM, head, z1);
        const Vec3d d(way * kInHalfM, head, z0);
        reveal(a, b, kY);
        reveal(b, c, -kZ);
        reveal(c, d, -kY);
        reveal(d, a, kZ);
        // A rim of trim round it, standing a little proud.
        const double x = way * (kInHalfM - 0.012);
        for (const double y : {sill - 0.02, head + 0.02})
        {
            put(mesh, Vec3d(x, y, 0.5 * (z0 + z1)), Vec3d(0.014, 0.022, opening.half + 0.04),
                kInsideTrim);
        }
        reached = z1;
    }
    panel(reached, to, kCarFloorM, kCeilingM);
}

/// A pair of seats side by side, their backs at `z`, facing `ahead`.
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
    const double from = -kHalfLengthM + 0.08;
    const double to   = driving ? car_layout::kCabFromM : kHalfLengthM - 0.08;

    std::vector<Opening> openings;
    const auto collect = [&](std::span<const Opening> windows, std::span<const Opening> doors) {
        openings.assign(windows.begin(), windows.end());
        for (const Opening& door : doors)
        {
            openings.push_back({.z = door.z - 0.30, .half = 0.22});
            openings.push_back({.z = door.z + 0.30, .half = 0.22});
        }
        std::ranges::sort(openings, {}, &Opening::z);
    };
    if (driving)
    {
        collect(car_layout::kDrivingWindows, car_layout::kDrivingDoors);
    }
    else
    {
        collect(car_layout::kCoachWindows, car_layout::kCoachDoors);
    }
    for (const double way : {-1.0, 1.0})
    {
        addLining(mesh, way, from, to, openings);
        // Racks over the windows, a strip light beside each, a cove up to the ceiling.
        put(mesh, Vec3d(way * 1.02, 2.80, 0.5 * (from + to)), Vec3d(0.17, 0.012, 0.5 * (to - from)),
            kInsideTrim);
        mesh.quad(
            {Vec3d(way * 0.62, kCeilingM - 0.004, from), Vec3d(way * 0.74, kCeilingM - 0.004, from),
             Vec3d(way * 0.74, kCeilingM - 0.004, to), Vec3d(way * 0.62, kCeilingM - 0.004, to)},
            -kY, {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, kInsideLamp);
        // Seats in bays, one window to each.
        const int bays = driving ? 3 : 4;
        for (int bay = 0; bay < bays; ++bay)
        {
            const double back = -4.0 + (2.0 * bay);
            addSeats(mesh, way, back + 0.02, 1.0);
            addSeats(mesh, way, back + 1.98, -1.0);
            put(mesh, Vec3d(way * 1.08, 1.70, back + 1.0), Vec3d(0.14, 0.012, 0.22), kInsideTrim);
        }
        addSeats(mesh, way, from + 0.02, 1.0);
        for (const double z :
             driving ? std::vector<double>{-4.2, 2.1} : std::vector<double>{-4.2, 4.2})
        {
            put(mesh, Vec3d(way * 0.45, 2.0, z), Vec3d(0.016, 1.02, 0.016), kInsideTrim);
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
