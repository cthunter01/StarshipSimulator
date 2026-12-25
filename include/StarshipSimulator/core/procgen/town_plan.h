#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"

// What laying out a settlement needs, shared by the planner of the older worlds' towns
// (settlements.cpp) and the one that builds towns on hillsides (hill_town.cpp): shapes on the plan,
// the tests a spot has to pass, and the parts a town is collected in.
namespace StarshipSimulator::planning
{

inline constexpr double kWaterMarginM    = 8.5;     // buildings keep off the river front path
inline constexpr double kWalkwayMarginM  = 60.0;    // and from the windows
inline constexpr double kBandEdgeMarginM = 25.0;    // or from the end walls of a band running round
inline constexpr double kTubeEdgeMarginM = 10.0;    // or the steep walls of a torus's tube
inline constexpr double kTerraceFootMarginM = 3.0;  // less where towns are built on slopes
inline constexpr double kMaxFootprintRiseM  = 3.0;  // most height difference under a building

inline Vec2d rotate90(const Vec2d& v)
{
    return {-v.y, v.x};
}

/// Distance from p to the segment a-b.
inline double segmentDistance(const Vec2d& p, const Vec2d& a, const Vec2d& b)
{
    const Vec2d  ab = b - a;
    const double t  = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-12), 0.0, 1.0);
    return glm::length(p - (a + (ab * t)));
}

/// Signed distance from p to a rectangle (centre, half extents, angle of its x axis).
inline double boxDistance(const Vec2d& p, const Vec2d& centre, const Vec2d& half, double angle)
{
    const Vec2d axis(std::cos(angle), std::sin(angle));
    const Vec2d local(glm::dot(p - centre, axis), glm::dot(p - centre, rotate90(axis)));
    const Vec2d d = glm::abs(local) - half;
    return glm::length(glm::max(d, Vec2d(0.0))) + std::min(std::max(d.x, d.y), 0.0);
}

/// The four corners of a footprint on the plan.
inline std::array<Vec2d, 4> corners(const Vec2d& centre, const Vec2d& half, double angle)
{
    const Vec2d x = Vec2d(std::cos(angle), std::sin(angle)) * half.x;
    const Vec2d y = rotate90(Vec2d(std::cos(angle), std::sin(angle))) * half.y;
    return {centre - x - y, centre + x - y, centre + x + y, centre - x + y};
}

/// Whether two footprints overlap (separating axes); touching is not overlapping.
inline bool footprintsOverlap(const Building& a, const Building& b)
{
    const auto ca = corners(a.centre, a.halfSize, a.angle);
    const auto cb = corners(b.centre, b.halfSize, b.angle);
    for (const double angle : {a.angle, a.angle + (0.5 * kPi), b.angle, b.angle + (0.5 * kPi)})
    {
        const Vec2d axis(std::cos(angle), std::sin(angle));
        double      aLow  = std::numeric_limits<double>::max();
        double      aHigh = std::numeric_limits<double>::lowest();
        double      bLow  = aLow;
        double      bHigh = aHigh;
        for (std::size_t i = 0; i < 4; ++i)
        {
            aLow  = std::min(aLow, glm::dot(ca.at(i), axis));
            aHigh = std::max(aHigh, glm::dot(ca.at(i), axis));
            bLow  = std::min(bLow, glm::dot(cb.at(i), axis));
            bHigh = std::max(bHigh, glm::dot(cb.at(i), axis));
        }
        if (aHigh <= bLow + 0.01 || bHigh <= aLow + 0.01)
        {
            return false;
        }
    }
    return true;
}

/// How many of from, from + step, from + 2 step, ... lie below `to` (step > 0).
inline int stepsBelow(double from, double to, double step)
{
    return to > from ? static_cast<int>(std::ceil((to - from) / step)) : 0;
}

inline std::uint8_t toByte(double value)
{
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0));
}

/// Something paved on a town's ground: a street (a capsule) or a rectangle.
struct Paving
{
    bool         box = false;
    Vec2d        a{0.0};  // capsule: one end; box: centre
    Vec2d        b{0.0};  // capsule: other end; box: half extents
    double       halfWidth = 0.0;
    double       angle     = 0.0;
    std::uint8_t style     = 0;  // 0 street, 255 stone

    [[nodiscard]] double distance(const Vec2d& p) const
    {
        return box ? boxDistance(p, a, b, angle) : segmentDistance(p, a, b) - halfWidth;
    }
    [[nodiscard]] Vec2d reachMin() const
    {
        return box ? a - Vec2d(glm::length(b)) : glm::min(a, b) - Vec2d(halfWidth);
    }
    [[nodiscard]] Vec2d reachMax() const
    {
        return box ? a + Vec2d(glm::length(b)) : glm::max(a, b) + Vec2d(halfWidth);
    }
};

/// What planning needs to know about the habitat.
struct Site
{
    const HabitatGeometry* geometry  = nullptr;
    const TerrainGrid*     grid      = nullptr;
    const Landscape*       landscape = nullptr;
};

/// Tests a spot on a settlement's plan: on dry, walkable valley floor.
struct GroundCheck
{
    Site       site;
    FloorPlane plane;
    int        valley = 0;

    [[nodiscard]] bool dry(const Vec2d& p, double margin) const
    {
        const SurfaceSpot spot = plane.surface(p);
        if (site.landscape->shoreDistance(spot.z, spot.theta, 100.0) < margin)
        {
            return false;
        }
        const Region region = site.geometry->regionAt(spot.z, spot.theta);
        return region.kind == RegionKind::LAND && region.index == valley &&
               distanceToWindow(p) > walkwayMargin();
    }

    /// How far inside its band a point is: from the window strips beside a valley, or from the
    /// ends of a band running round the axis.
    [[nodiscard]] double distanceToWindow(const Vec2d& p) const
    {
        const HabitatGeometry& geometry = *site.geometry;
        const SurfaceSpot      spot     = plane.surface(p);
        if (plane.axis == BandAxis::AROUND)
        {
            const LandBand& band = geometry.band(valley);
            return band.halfWidthM - std::abs(band.toPlan(spot.z, spot.theta).x);
        }
        const double theta  = spot.theta;
        const double centre = geometry.landCenter(valley);
        const double off    = std::abs(std::remainder(theta - centre, 2.0 * kPi)) * plane.radius;
        return (geometry.landHalfAngle() * plane.radius) - off;
    }

    /// The walkway kept clear along the band's edges.
    [[nodiscard]] double walkwayMargin() const
    {
        if (site.geometry->kind() == HabitatKind::STANFORD_TORUS)
        {
            // The towns of a drawn world climb the slope to the foot of the terraces.
            return site.geometry->landIsDrawn() ? kTerraceFootMarginM : kTubeEdgeMarginM;
        }
        // Twice the paved walk along the glass, which is narrower in a narrow drawn valley.
        return plane.axis == BandAxis::AROUND
                   ? kBandEdgeMarginM
                   : std::min(kWalkwayMarginM, 2.0 * site.geometry->windowWalkwayM());
    }

    [[nodiscard]] double height(const Vec2d& p) const
    {
        const SurfaceSpot spot = plane.surface(p);
        return site.grid->groundHeight(spot.z, spot.theta) +
               plane.riseOf(plane.level ? site.geometry->floorRadiusAt(spot.z) : 0.0);
    }

    /// The water's surface, measured like the heights.
    [[nodiscard]] double waterLevel() const
    {
        return kWaterLevelM + plane.riseOf(site.geometry->band(valley).radiusM);
    }

    /// The ground at p, `h` above the floor there, as high as it stands above the floor's datum
    /// under `centre`, along the up there: where a building standing at `centre` meets it. The
    /// same as h where the floor is level; on a sphere's sloping, curving floor, higher uphill.
    [[nodiscard]] double heightFrom(const Vec2d& centre, const Vec2d& p, double h) const
    {
        if (plane.level || site.geometry->kind() != HabitatKind::BERNAL_SPHERE)
        {
            return h;
        }
        const Vec3d origin = plane.point(centre, 0.0);
        return glm::dot(plane.point(p, h) - origin, HabitatGeometry::localUp(origin));
    }

    /// Floor level and foundation depth for a footprint, if the ground there can take it. Both are
    /// measured from the floor's datum under the footprint's centre, where the building stands.
    [[nodiscard]] std::optional<Vec2d> footprint(const Vec2d& centre, const Vec2d& half,
                                                 double angle) const
    {
        double low  = std::numeric_limits<double>::max();
        double high = std::numeric_limits<double>::lowest();
        // The same, as the ground stands against the centre's datum: on a sloping floor the
        // uphill corners stand higher than their own heights say.
        double lowTrue  = std::numeric_limits<double>::max();
        double highTrue = std::numeric_limits<double>::lowest();
        for (const Vec2d& corner : corners(centre, half, angle))
        {
            if (!dry(corner, kWaterMarginM))
            {
                return std::nullopt;
            }
            const double h = height(corner);
            low            = std::min(low, h);
            high           = std::max(high, h);
            const double t = heightFrom(centre, corner, h);
            lowTrue        = std::min(lowTrue, t);
            highTrue       = std::max(highTrue, t);
        }
        const double middle = height(centre);
        low                 = std::min(low, middle);
        high                = std::max(high, middle);
        lowTrue             = std::min(lowTrue, middle);
        highTrue            = std::max(highTrue, middle);
        // Only the land's own relief limits a building: the slope of a sphere's floor it takes up
        // on a plinth.
        if (high - low > kMaxFootprintRiseM)
        {
            return std::nullopt;
        }
        // The ground floor a step above the highest corner; the walls go well below the lowest,
        // so distant, coarser terrain never shows a gap under them.
        return Vec2d(highTrue + 0.15, highTrue + 0.15 - lowTrue + 2.0);
    }
};

/// Everything a town is made of, collected while laying it out.
struct TownPlan
{
    std::vector<Paving>        paving;
    std::vector<Vec2d>         lamps;
    std::vector<Building>      buildings;
    std::vector<Furniture>     furniture;
    std::vector<Bridge>        bridges;
    std::vector<PropPlacement> props;
    std::vector<StandingTree>  trees;
    std::vector<Street>        streets;
    // Only in the towns of a drawn world (HillTownBuilder).
    std::vector<Masonry>  masonry;
    std::vector<Stairs>   stairs;
    std::vector<Boundary> boundaries;
    std::vector<Jetty>    jetties;
};

/// How far (m) a point on a band's plan is from the railway's line, as straight between the points
/// its route passes through; large where the habitat has no route.
[[nodiscard]] double railwayDistance(const HabitatSpec& spec, const LandBand& band,
                                     const Vec2d& plan);

}  // namespace StarshipSimulator::planning
