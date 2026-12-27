#include "StarshipSimulator/core/procgen/settlements.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/habitat/Enclosure.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/hill_town.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/town_plan.h"
#include "StarshipSimulator/core/procgen/trees.h"

namespace StarshipSimulator
{

using namespace planning;  // NOLINT(google-build-using-namespace): its own parts

namespace
{

constexpr double kMainStreetHalfWidth  = 7.0;  // a boulevard, with a row of trees down each side
constexpr double kStreetHalfWidth      = 3.25;
constexpr double kCrossStreetHalfWidth = 3.0;
constexpr double kStationClearM        = 30.0;  // a torus's lift station, beyond its town's end
constexpr double kPromenadeNearM       = 2.0;   // the river front path: this far from the water
constexpr double kPromenadeFarM        = 7.0;   // ... to this far
constexpr double kLampSpacingM         = 26.0;
constexpr double kLampRangeM           = 14.0;  // the pool of light under a street lamp
constexpr double kMapMarginM           = 24.0;
constexpr double kBuiltReachM          = 30.0;  // ground this near paving is gardens, not fields
constexpr double kMaxSwing             = 0.25;  // steepest the streets swing to follow the river
constexpr double kFarmRadiusM          = 45.0;  // farmyards: wild trees keep off
constexpr int    kFarmAttempts         = 24;

constexpr std::array<const char*, 28> kTownNames{
    "Stanford",   "Oberth",  "Tsiolkovsky", "Goddard", "Noordung",   "Bernal",    "Korolev",
    "Tereshkova", "Gagarin", "Leonov",      "Ride",    "Jemison",    "Johnson",   "Hamilton",
    "Chawla",     "Sagan",   "Clarke",      "Hohmann", "Kondratyuk", "Tsander",   "Vaughan",
    "Jackson",    "Glenn",   "Lovell",      "Guidice", "Davis",      "Princeton", "Heinlein"};

double wrapAngle(double angle)
{
    const double wrapped = std::fmod(angle, 2.0 * kPi);
    return wrapped < 0.0 ? wrapped + (2.0 * kPi) : wrapped;
}

/// A town while it is being laid out: its plan's frame and outline.
struct TownFrame
{
    FloorPlane plane;
    int        valley = 0;
    Vec2d      along{0.0, 1.0};    // the main street's direction on the plan
    Vec2d      across{-1.0, 0.0};  // away from the river: always along turned a quarter left
    double     halfLength = 200.0;
    double     halfWidth  = 120.0;
    double     wobble1    = 0.0;  // phases of the outline's irregularity
    double     wobble2    = 0.0;
    double     riverSide  = 1.0;    // +1: the town lies at larger x than the river (on the plan)
    bool       narrow     = false;  // on a tighter grid of streets, to fit a torus's tube

    [[nodiscard]] Vec2d  toPlan(double u, double w) const { return (along * u) + (across * w); }
    [[nodiscard]] double u(const Vec2d& p) const { return glm::dot(p, along); }
    [[nodiscard]] double w(const Vec2d& p) const { return glm::dot(p, across); }
    /// 0 at the centre, 1 on the (irregular) outline.
    [[nodiscard]] double reach(const Vec2d& p) const
    {
        const double x   = u(p) / halfLength;
        const double y   = w(p) / halfWidth;
        const double phi = std::atan2(y, x);
        const double r   = std::hypot(x, y);
        return r / (1.0 + (0.12 * std::sin((3.0 * phi) + wobble1)) +
                    (0.06 * std::sin((5.0 * phi) + wobble2)));
    }
};

// ---- Towns ------------------------------------------------------------------------------------

/// The river's plan x at plan y on a plan laid out on a band running round the axis.
double riverOnPlanAround(const Site& site, const FloorPlane& plane, int band, double y)
{
    const LandBand&   land   = site.geometry->band(band);
    const SurfaceSpot here   = plane.surface(Vec2d(0.0, y));
    const double      along  = land.toPlan(here.z, here.theta).y;
    const double      across = site.landscape->riverAcross(along).x;
    const SurfaceSpot river  = land.toSurface(Vec2d(across, along));
    return plane.toPlan(river.z, river.theta).x;
}

/// The river's plan x at plan y on a town's plan.
double riverX(const Site& site, const TownFrame& town, double y)
{
    if (town.plane.axis == BandAxis::AROUND)
    {
        return riverOnPlanAround(site, town.plane, town.valley, y);
    }
    const double z = town.plane.z0 + y;
    return std::remainder(site.landscape->riverAngle(town.valley, z) - town.plane.theta0,
                          2.0 * kPi) *
           town.plane.radius;
}

/// Where a town goes in a torus: in its own section of the ring (the even ones), just along from
/// the foot of the spoke there, so that the lift from the hub comes down at the end of the town.
/// The tube's floor is narrow: the town spans it, on a tighter grid of streets.
std::optional<TownFrame> placeTownInTube(const Site& site, const LandBand& band, int index,
                                         int count, SplitMix64& random)
{
    const HabitatGeometry& geometry = *site.geometry;
    const TorusSpec&       torus    = geometry.spec().torus;
    const SettlementSpec&  spec     = geometry.spec().settlements;
    const int              sections = torus.sections > 0 ? torus.sections : 2 * count;
    const int              section  = 2 * index;
    if (section >= sections)
    {
        return std::nullopt;  // no town section left for it
    }
    const double arc      = 2.0 * kPi / static_cast<double>(sections);
    const double sectionM = arc * band.radiusM;

    TownFrame town;
    town.valley     = band.index;
    town.narrow     = true;
    town.halfLength = spec.townRadiusM * random.uniform(0.75, 1.25);
    town.halfWidth  = std::min(0.6 * town.halfLength, 0.55 * band.halfWidthM);
    town.halfLength = std::min({town.halfLength, 3.0 * town.halfWidth, 0.3 * sectionM});
    town.wobble1    = random.uniform(0.0, 2.0 * kPi);
    town.wobble2    = random.uniform(0.0, 2.0 * kPi);
    if (town.halfWidth < 14.0)
    {
        return std::nullopt;
    }
    // The foot of the spoke nearest the section's middle, where its lift comes down.
    const double middle = arc * section;
    double       foot   = middle;
    if (torus.spokes > 0)
    {
        const double spokeArc = 2.0 * kPi / static_cast<double>(torus.spokes);
        foot                  = std::round(middle / spokeArc) * spokeArc;
    }
    const double      side      = index % 2 == 0 ? 1.0 : -1.0;
    const double      footAlong = std::remainder(foot - band.centreTheta, 2.0 * kPi) * band.radiusM;
    const double      along     = footAlong + (side * (town.halfLength + kStationClearM));
    const double      across    = random.uniform(-0.1, 0.1) * band.halfWidthM;
    const SurfaceSpot spot      = band.toSurface(Vec2d(across, along));
    town.plane                  = FloorPlane::onBand(band, spot.z, spot.theta);
    town.along                  = Vec2d(0.0, 1.0);  // round the ring
    town.across                 = rotate90(town.along);
    const GroundCheck check{.site = site, .plane = town.plane, .valley = band.index};
    if (!check.dry(Vec2d(0.0), 10.0))
    {
        return std::nullopt;
    }
    return town;
}

/// Where a town goes on a band running round the axis: spread evenly round it, beside the river
/// on whichever bank has the room.
std::optional<TownFrame> placeTownAround(const Site& site, const LandBand& band, int index,
                                         int count, SplitMix64& random)
{
    const HabitatGeometry& geometry = *site.geometry;
    if (geometry.kind() == HabitatKind::STANFORD_TORUS)
    {
        return placeTownInTube(site, band, index, count, random);
    }
    const SettlementSpec& spec     = geometry.spec().settlements;
    const double          landHalf = band.halfWidthM - kBandEdgeMarginM;
    const double          segment  = band.alongLengthM() / count;

    TownFrame town;
    town.valley     = band.index;
    town.halfLength = spec.townRadiusM * random.uniform(0.75, 1.25);
    town.halfWidth  = std::min(0.6 * town.halfLength, 0.32 * band.halfWidthM);
    town.halfLength = std::min({town.halfLength, 1.8 * town.halfWidth, 0.35 * segment});
    town.wobble1    = random.uniform(0.0, 2.0 * kPi);
    town.wobble2    = random.uniform(0.0, 2.0 * kPi);
    if (town.halfWidth < 25.0)
    {
        return std::nullopt;
    }

    // The band goes all the way round, so no margin at its ends: the towns share it evenly.
    const double     along = band.alongMinM + (segment * (index + 0.5 + random.uniform(-0.2, 0.2)));
    const Landscape& landscape = *site.landscape;
    const bool       rivers    = landscape.hasRivers();
    double           riverX    = 0.0;
    Vec2d            direction(0.0, 1.0);
    if (rivers)
    {
        const Vec2d river = landscape.riverAcross(along);
        riverX            = river.x;
        direction         = glm::normalize(Vec2d(river.y, 1.0));
    }
    const double halfRiver = 0.5 * geometry.spec().terrain.riverWidthM;
    const double swing     = random.uniform(-0.3, 0.3);
    double       offset    = rivers ? halfRiver + 20.0 + (0.55 * town.halfWidth) : swing * landHalf;
    double       side      = (index % 2 == 0) ? 1.0 : -1.0;
    if (rivers && landHalf - (side * riverX) < offset + town.halfWidth)
    {
        side = -side;  // no room on this bank
    }
    const auto spotAt = [&](double off) {
        return band.toSurface(Vec2d(riverX + (side * off), along));
    };
    SurfaceSpot spot = spotAt(offset);
    while (rivers &&
           landscape.shoreDistance(spot.z, spot.theta, 400.0) < (0.45 * town.halfWidth) + 10.0 &&
           offset < landHalf - town.halfWidth)
    {
        offset += 5.0;
        spot = spotAt(offset);
    }
    town.plane     = FloorPlane::onBand(band, spot.z, spot.theta);
    town.riverSide = rivers ? side : 1.0;
    town.along     = glm::dot(rotate90(direction), Vec2d(side, 0.0)) < 0.0 ? -direction : direction;
    town.across    = rotate90(town.along);

    const GroundCheck check{.site = site, .plane = town.plane, .valley = band.index};
    if (!check.dry(Vec2d(0.0), 10.0) ||
        check.distanceToWindow(Vec2d(0.0)) < town.halfWidth + kBandEdgeMarginM)
    {
        return std::nullopt;
    }
    return town;
}

/// Where a town goes: beside the river, on alternate banks along the valley.
std::optional<TownFrame> placeTown(const Site& site, int valley, int index, int count,
                                   SplitMix64& random)
{
    if (site.geometry->band(valley).axis == BandAxis::AROUND)
    {
        return placeTownAround(site, site.geometry->band(valley), index, count, random);
    }
    const HabitatGeometry& geometry  = *site.geometry;
    const SettlementSpec&  spec      = geometry.spec().settlements;
    const double           radius    = geometry.radius();
    const double           landHalf  = geometry.landHalfAngle() * radius;
    const double           floorSpan = geometry.floorZMax() - geometry.floorZMin();

    TownFrame town;
    town.valley     = valley;
    town.halfLength = spec.townRadiusM * random.uniform(0.75, 1.25);
    town.halfWidth  = std::min(0.6 * town.halfLength, 0.32 * landHalf);
    town.halfLength = std::min({town.halfLength, 1.8 * town.halfWidth, 0.2 * floorSpan});
    town.wobble1    = random.uniform(0.0, 2.0 * kPi);
    town.wobble2    = random.uniform(0.0, 2.0 * kPi);
    if (town.halfWidth < 25.0)
    {
        return std::nullopt;
    }

    const double margin  = std::max(2.0 * town.halfLength, 0.06 * floorSpan);
    const double segment = (floorSpan - (2.0 * margin)) / count;
    if (segment <= 0.0)
    {
        return std::nullopt;
    }
    const double z =
        geometry.floorZMin() + margin + (segment * (index + 0.5 + random.uniform(-0.2, 0.2)));
    const Landscape& landscape  = *site.landscape;
    const double     side       = ((index + valley) % 2 == 0) ? 1.0 : -1.0;
    double           riverTheta = geometry.landCenter(valley);
    Vec2d            along(0.0, 1.0);
    if (landscape.hasRivers())
    {
        riverTheta = landscape.riverAngle(valley, z);
        const double slope =
            (landscape.riverAngle(valley, z + 10.0) - landscape.riverAngle(valley, z - 10.0)) /
            20.0 * radius;
        along = glm::normalize(Vec2d(slope, 1.0));
    }
    // Beside the river: step away from it until the town's middle is well clear of the water.
    const double halfRiver = 0.5 * geometry.spec().terrain.riverWidthM;
    double       offset    = landscape.hasRivers() ? halfRiver + 20.0 + (0.55 * town.halfWidth)
                                                   : random.uniform(-0.3, 0.3) * landHalf;
    double       theta     = riverTheta + (side * offset / radius);
    while (landscape.hasRivers() &&
           landscape.shoreDistance(z, theta, 400.0) < (0.45 * town.halfWidth) + 10.0 &&
           offset < landHalf - town.halfWidth)
    {
        offset += 15.0;
        theta = riverTheta + (side * offset / radius);
    }
    town.plane     = FloorPlane{.z0 = z, .theta0 = wrapAngle(theta), .radius = radius};
    town.riverSide = landscape.hasRivers() ? side : 1.0;
    // Across (away from the river) is always along turned a quarter left: the layout's houses and
    // wings rely on that handedness. So turn `along` round if need be.
    town.along  = glm::dot(rotate90(along), Vec2d(side, 0.0)) < 0.0 ? -along : along;
    town.across = rotate90(town.along);

    const GroundCheck check{.site = site, .plane = town.plane, .valley = valley};
    if (!check.dry(Vec2d(0.0), 10.0) ||
        check.distanceToWindow(Vec2d(0.0)) < town.halfWidth + kWalkwayMarginM)
    {
        return std::nullopt;
    }
    return town;
}

class TownBuilder
{
public:
    TownBuilder(const Site& site, const TownFrame& town, std::size_t index, SplitMix64& random)
      : site_(site),
        town_(town),
        index_(index),
        random_(&random),
        check_{.site = site, .plane = town.plane, .valley = town.valley}
    {
    }

    TownPlan build()
    {
        layLattice();
        layStreets();
        const bool square = layOutSquare();
        for (int j = 0; j + 1 < static_cast<int>(us_.size()); ++j)
        {
            for (int k = 0; k + 1 < static_cast<int>(ws_.size()); ++k)
            {
                const bool isSquare = square && j == squareJ_ && k == squareK_;
                if (isBlock(j, k) && !isSquare)
                {
                    fillBlock(j, k);
                }
            }
        }
        layRiverFront();
        layBridge();
        return std::move(plan_);
    }

private:
    [[nodiscard]] Vec2d  at(double u, double w) const { return town_.toPlan(u, w); }
    [[nodiscard]] double uAt(int j) const { return us_[static_cast<std::size_t>(j)]; }
    [[nodiscard]] double wAt(int k) const { return ws_[static_cast<std::size_t>(k)]; }

    /// How far the long streets swing sideways at u, following the river's curve (straight
    /// through the middle of town, around the square).
    [[nodiscard]] double bend(double u) const
    {
        if (bend_.size() < 2)
        {
            return 0.0;
        }
        const auto next =
            std::ranges::lower_bound(bend_, u, {}, [](const Vec2d& e) { return e.x; });
        if (next == bend_.begin())
        {
            return bend_.front().y;
        }
        if (next == bend_.end())
        {
            return bend_.back().y;
        }
        const Vec2d& a = *(next - 1);
        const Vec2d& b = *next;
        return std::lerp(a.y, b.y, (u - a.x) / std::max(b.x - a.x, 1e-9));
    }

    /// A point on the plan at (u, w), with the long streets' swing.
    [[nodiscard]] Vec2d bent(double u, double w) const { return at(u, w + bend(u)); }

    /// The direction of the long streets at u (radians from the plan's x axis).
    [[nodiscard]] double streetAngle(double u) const
    {
        const Vec2d dir = glm::normalize(bent(u + 2.0, 0.0) - bent(u - 2.0, 0.0));
        return std::atan2(dir.y, dir.x);
    }

    void layBend()
    {
        const Landscape& landscape = *site_.landscape;
        const double     span      = (1.5 * town_.halfLength) + 100.0;
        const double     limit     = 0.35 * town_.halfWidth;
        if (landscape.hasRivers())
        {
            const int samples = stepsBelow(-span, span + 1e-9, 5.0);
            for (int i = 0; i < samples; ++i)
            {
                const double y = -span + (5.0 * i);
                const Vec2d  river(riverX(site_, town_, y), y);
                bend_.emplace_back(town_.u(river), town_.w(river));
            }
            // By u, and by the swing where two share a u: std::sort may leave equal elements in
            // any order, and each standard library picks a different one.
            std::ranges::sort(bend_, [](const Vec2d& a, const Vec2d& b) {
                return a.x != b.x ? a.x < b.x : a.y < b.y;
            });
            const double middle = bend(0.0);
            const double slope  = (bend(5.0) - bend(-5.0)) / 10.0;
            for (Vec2d& e : bend_)
            {
                e.y -= middle + (slope * e.x);
            }
            // Gentle: from the middle outward, never steeper than kMaxSwing, nor farther out
            // than `limit`, so houses along the streets keep square to them.
            const std::ptrdiff_t centre =
                std::ranges::lower_bound(bend_, 0.0, {}, [](const Vec2d& e) { return e.x; }) -
                bend_.begin();
            const auto          count = static_cast<std::ptrdiff_t>(bend_.size());
            std::vector<double> raw;
            raw.reserve(bend_.size());
            for (const Vec2d& e : bend_)
            {
                raw.push_back(e.y);
            }
            for (const std::ptrdiff_t step : {std::ptrdiff_t{1}, std::ptrdiff_t{-1}})
            {
                for (std::ptrdiff_t i = centre + step; i >= 0 && i < count; i += step)
                {
                    const auto   at     = static_cast<std::size_t>(i);
                    const auto   before = static_cast<std::size_t>(i - step);
                    const double du     = std::abs(bend_[at].x - bend_[before].x);
                    const double change =
                        std::clamp(raw[at] - raw[before], -kMaxSwing * du, kMaxSwing * du);
                    bend_[at].y = std::clamp(bend_[before].y + change, -limit, limit);
                }
            }
            return;
        }
        // A narrow town's long streets hardly swing: they would leave the floor of the tube.
        const double amplitude  = random_->uniform(-12.0, 12.0) * (town_.narrow ? 0.25 : 1.0);
        const double wavelength = random_->uniform(120.0, 220.0);
        const int    samples    = stepsBelow(-span, span + 1e-9, 5.0);
        for (int i = 0; i < samples; ++i)
        {
            const double u = -span + (5.0 * i);
            bend_.emplace_back(u, amplitude * (1.0 - std::cos(u / wavelength)));
        }
    }

    void layLattice()
    {
        layBend();
        // Long streets (along the main street) at ws_, cross streets at us_; the square sits
        // between uAt(jSquare) and uAt(jSquare + 1), on the far side of the main street.
        // A narrow town has one row of blocks either side of its main street, and they are
        // shorter.
        const bool   narrow = town_.narrow;
        const double deep0  = narrow ? 36.0 : 42.0;
        const double deep1  = narrow ? 42.0 : 54.0;
        const double long0  = narrow ? 40.0 : 55.0;
        const double long1  = narrow ? 56.0 : 78.0;
        const int    across =
            static_cast<int>(std::ceil(town_.halfWidth / (narrow ? 39.0 : 46.0))) + 1;
        const int along =
            static_cast<int>(std::ceil(town_.halfLength / (narrow ? 48.0 : 62.0))) + 1;
        std::vector<double> below;
        std::vector<double> above;
        double              w = 0.0;
        for (int k = 0; k < across; ++k)
        {
            w += random_->uniform(deep0, deep1);
            above.push_back(w);
        }
        w = 0.0;
        for (int k = 0; k < across; ++k)
        {
            w -= random_->uniform(deep0, deep1);
            below.push_back(w);
        }
        ws_.assign(below.rbegin(), below.rend());
        mainK_ = static_cast<int>(ws_.size());
        ws_.push_back(0.0);
        ws_.insert(ws_.end(), above.begin(), above.end());

        const double squareHalf = random_->uniform(narrow ? 12.0 : 22.0, narrow ? 16.0 : 30.0);
        std::vector<double> left;
        std::vector<double> right;
        double              u = squareHalf;
        right.push_back(u);
        for (int j = 0; j < along; ++j)
        {
            u += random_->uniform(long0, long1);
            right.push_back(u);
        }
        u = -squareHalf;
        left.push_back(u);
        for (int j = 0; j < along; ++j)
        {
            u -= random_->uniform(long0, long1);
            left.push_back(u);
        }
        us_.assign(left.rbegin(), left.rend());
        squareJ_ = static_cast<int>(us_.size()) - 1;
        us_.insert(us_.end(), right.begin(), right.end());
        squareK_ = mainK_;

        const std::size_t cells = (us_.size() - 1) * (ws_.size() - 1);
        blocks_.assign(cells, false);
        for (int j = 0; j + 1 < static_cast<int>(us_.size()); ++j)
        {
            for (int k = 0; k + 1 < static_cast<int>(ws_.size()); ++k)
            {
                const Vec2d centre = bent(0.5 * (uAt(j) + uAt(j + 1)), 0.5 * (wAt(k) + wAt(k + 1)));
                blocks_[cell(j, k)] = town_.reach(centre) < 1.0 && check_.dry(centre, 12.0);
            }
        }
    }

    [[nodiscard]] std::size_t cell(int j, int k) const
    {
        return (static_cast<std::size_t>(j) * (ws_.size() - 1)) + static_cast<std::size_t>(k);
    }

    [[nodiscard]] bool isBlock(int j, int k) const
    {
        return j >= 0 && k >= 0 && j + 1 < static_cast<int>(us_.size()) &&
               k + 1 < static_cast<int>(ws_.size()) && blocks_[cell(j, k)];
    }

    [[nodiscard]] double longHalfWidth(int k) const
    {
        return k == mainK_ ? kMainStreetHalfWidth : kStreetHalfWidth;
    }

    [[nodiscard]] bool hasLongStreet(int j, int k) const
    {
        return isBlock(j, k) || isBlock(j, k - 1);
    }

    [[nodiscard]] bool hasCrossStreet(int j, int k) const
    {
        return isBlock(j, k) || isBlock(j - 1, k);
    }

    /// Adds a street if it stays on dry land (at least `dryMargin` from the water).
    bool addStreet(const Vec2d& from, const Vec2d& to, double halfWidth, double dryMargin = -1.0)
    {
        const std::array<Vec2d, 2> line{from, to};
        return addStreet(line, halfWidth, dryMargin);
    }

    /// Adds a street along a polyline if it all stays on dry land.
    bool addStreet(std::span<const Vec2d> line, double halfWidth, double dryMargin = -1.0)
    {
        const double margin = dryMargin >= 0.0 ? dryMargin : halfWidth + 1.0;
        for (std::size_t i = 0; i + 1 < line.size(); ++i)
        {
            const double length = glm::distance(line[i], line[i + 1]);
            const int    steps  = std::max(1, static_cast<int>(length / 3.0));
            for (int s = 0; s <= steps; ++s)
            {
                if (!check_.dry(glm::mix(line[i], line[i + 1], static_cast<double>(s) / steps),
                                margin))
                {
                    return false;
                }
            }
        }
        for (std::size_t i = 0; i + 1 < line.size(); ++i)
        {
            plan_.paving.push_back(
                {.a = line[i], .b = line[i + 1], .halfWidth = halfWidth, .style = 0});
            plan_.streets.push_back({.from = line[i], .to = line[i + 1], .halfWidth = halfWidth});
        }
        return true;
    }

    /// Points along the long street k from u0 to u1, every few metres, following the swing.
    [[nodiscard]] std::vector<Vec2d> longStreetLine(double u0, double u1, int k) const
    {
        const int          pieces = std::max(1, static_cast<int>(std::ceil((u1 - u0) / 10.0)));
        std::vector<Vec2d> line;
        for (int i = 0; i <= pieces; ++i)
        {
            line.push_back(bent(std::lerp(u0, u1, static_cast<double>(i) / pieces), wAt(k)));
        }
        return line;
    }

    void layStreets()
    {
        const auto longs = static_cast<int>(ws_.size());
        const auto cross = static_cast<int>(us_.size());
        for (int k = 0; k < longs; ++k)
        {
            for (int j = 0; j + 1 < cross; ++j)
            {
                const std::vector<Vec2d> line = longStreetLine(uAt(j), uAt(j + 1), k);
                if (hasLongStreet(j, k) && addStreet(line, longHalfWidth(k)))
                {
                    lineStreet(line, longHalfWidth(k), k == mainK_);
                }
            }
        }
        for (int j = 0; j < cross; ++j)
        {
            for (int k = 0; k + 1 < longs; ++k)
            {
                const std::array<Vec2d, 2> line{bent(uAt(j), wAt(k)), bent(uAt(j), wAt(k + 1))};
                if (hasCrossStreet(j, k) && addStreet(line, kCrossStreetHalfWidth))
                {
                    lineStreet(line, kCrossStreetHalfWidth, false);
                }
            }
        }
    }

    /// Street lamps along a street, alternating sides; on the main street, rows of trees too.
    void lineStreet(std::span<const Vec2d> line, double halfWidth, bool boulevard)
    {
        // Walk the polyline by distance.
        const auto pointAt = [&](double t, double offset) {
            for (std::size_t i = 0; i + 1 < line.size(); ++i)
            {
                const double length = glm::distance(line[i], line[i + 1]);
                if (t <= length || i + 2 == line.size())
                {
                    const Vec2d dir = (line[i + 1] - line[i]) / std::max(length, 1e-9);
                    return line[i] + (dir * t) + (rotate90(dir) * offset);
                }
                t -= length;
            }
            return line.front();
        };
        double total = 0.0;
        for (std::size_t i = 0; i + 1 < line.size(); ++i)
        {
            total += glm::distance(line[i], line[i + 1]);
        }
        const int lamps = stepsBelow(0.5 * kLampSpacingM, total - 6.0, kLampSpacingM);
        for (int n = 0; n < lamps; ++n)
        {
            const double t = (0.5 * kLampSpacingM) + (n * kLampSpacingM);
            addLamp(pointAt(t, (n % 2 == 0 ? 1.0 : -1.0) * (halfWidth - 0.5)));
        }
        if (!boulevard)
        {
            return;
        }
        const int rows = stepsBelow(9.0, total - 9.0, 13.0);
        for (int i = 0; i < rows; ++i)
        {
            const double t = 9.0 + (13.0 * i);
            for (const double offset : {-4.6, 4.6})
            {
                addTree(pointAt(t, offset), TreeSpecies::BROADLEAF, random_->uniform(8.0, 11.0));
            }
        }
    }

    void addLamp(const Vec2d& p)
    {
        for (const Street& street : plan_.streets)
        {
            // Not in the middle of a crossing street.
            if (segmentDistance(p, street.from, street.to) < street.halfWidth - 1.0)
            {
                return;
            }
        }
        if (!check_.dry(p, 1.0))
        {
            return;
        }
        plan_.lamps.push_back(p);
        plan_.furniture.push_back({.kind       = FurnitureKind::LAMP,
                                   .settlement = index_,
                                   .position   = p,
                                   .angle      = 0.0,
                                   .height     = check_.height(p)});
    }

    void addTree(const Vec2d& p, TreeSpecies species, double height)
    {
        if (!check_.dry(p, 2.0))
        {
            return;
        }
        plan_.trees.push_back({.settlement = index_,
                               .position   = town_.plane.point(p, check_.height(p)),
                               .species    = species,
                               .heightM    = height});
    }

    void addFurniture(FurnitureKind kind, const Vec2d& p, double angle)
    {
        if (check_.dry(p, 1.0))
        {
            plan_.furniture.push_back({.kind       = kind,
                                       .settlement = index_,
                                       .position   = p,
                                       .angle      = angle,
                                       .height     = check_.height(p)});
        }
    }

    void addProp(PropKind kind, const Vec2d& p, double angle, double lift = 0.0)
    {
        if (!check_.dry(p, 1.0))
        {
            return;
        }
        const Vec3d ground = town_.plane.point(p, check_.height(p) + lift);
        plan_.props.push_back(
            {.kind        = kind,
             .position    = ground,
             .orientation = floorOrientation(ground, -angle, town_.plane.alongDirection(p)),
             .tint        = static_cast<float>(random_->uniform())});
    }

    /// Places a building if the ground takes it. Returns its index in the plan.
    std::optional<std::size_t> addBuilding(Building building)
    {
        const auto level = check_.footprint(building.centre, building.halfSize, building.angle);
        if (!level)
        {
            return std::nullopt;
        }
        const auto around = corners(building.centre, building.halfSize, building.angle);
        for (const Vec2d& corner : around)
        {
            if (town_.reach(corner) > 1.15)
            {
                return std::nullopt;
            }
        }
        // Clear of the streets: corners, edge middles and the centre.
        for (std::size_t i = 0; i < around.size(); ++i)
        {
            const std::array<Vec2d, 2> points{around.at(i),
                                              0.5 * (around.at(i) + around.at((i + 1) % 4))};
            for (const Vec2d& p : points)
            {
                if (onStreet(p, 0.2))
                {
                    return std::nullopt;
                }
            }
        }
        if (onStreet(building.centre, std::min(building.halfSize.x, building.halfSize.y)))
        {
            return std::nullopt;
        }
        building.settlement  = index_;
        building.floorHeight = level->x;
        building.foundation  = level->y;
        building.seed        = static_cast<std::uint32_t>(random_->next());
        plan_.buildings.push_back(building);
        plan_.paving.push_back({.box   = true,
                                .a     = building.centre,
                                .b     = building.halfSize + Vec2d(0.6),
                                .angle = building.angle,
                                .style = 255});
        return plan_.buildings.size() - 1;
    }

    [[nodiscard]] bool onStreet(const Vec2d& p, double margin) const
    {
        return std::ranges::any_of(plan_.streets, [&](const Street& street) {
            return segmentDistance(p, street.from, street.to) < street.halfWidth + margin;
        });
    }

    [[nodiscard]] Building house(const Vec2d& centre, const Vec2d& half, double angle, double reach,
                                 bool shop)
    {
        Building b;
        b.use      = shop ? BuildingUse::SHOP : BuildingUse::HOUSE;
        b.centre   = centre;
        b.halfSize = half;
        b.angle    = angle;
        // Taller toward the middle of town.
        const double tall = 1.0 - std::clamp(reach, 0.0, 1.0);
        b.storeys         = std::clamp(
            1 + static_cast<int>(std::floor((tall * 2.6) + random_->uniform(0.0, 1.2))), 1, 4);
        const double pick = random_->uniform();
        if (pick < 0.1)
        {
            b.roof = RoofKind::FLAT;
        }
        else
        {
            b.roof =
                half.x > 1.35 * half.y || half.y > 1.35 * half.x ? RoofKind::GABLE : RoofKind::HIP;
        }
        b.roofPitchDeg  = random_->uniform(22.0, 32.0);
        b.wallColour    = static_cast<std::uint8_t>(random_->next() % 8);
        b.roofColour    = static_cast<std::uint8_t>(random_->next() % 4);
        b.shutterColour = static_cast<std::uint8_t>(random_->next() % 5);
        b.frontSide     = 0;
        return b;
    }

    /// The part of a block left for building: inside its streets (u along, w across).
    struct BlockArea
    {
        double u0 = 0.0;
        double u1 = 0.0;
        double w0 = 0.0;
        double w1 = 0.0;
    };

    [[nodiscard]] bool overlapsOthers(const Building& b, std::size_t first) const
    {
        return std::any_of(plan_.buildings.begin() + static_cast<std::ptrdiff_t>(first),
                           plan_.buildings.end(),
                           [&](const Building& other) { return footprintsOverlap(b, other); });
    }

    /// Houses around a block, facing the streets; gardens (and their trees) in the middle.
    void fillBlock(int j, int k)
    {
        const BlockArea area{
            .u0 = uAt(j) + (hasCrossStreet(j, k) ? kCrossStreetHalfWidth : 0.0) + 2.5,
            .u1 = uAt(j + 1) - (hasCrossStreet(j + 1, k) ? kCrossStreetHalfWidth : 0.0) - 2.5,
            .w0 = wAt(k) + (hasLongStreet(j, k) ? longHalfWidth(k) : 0.0) + 1.0,
            .w1 = wAt(k + 1) - (hasLongStreet(j, k + 1) ? longHalfWidth(k + 1) : 0.0) - 1.0};
        if (area.u1 - area.u0 < 16.0 || area.w1 - area.w0 < 16.0)
        {
            return;
        }
        const double reach =
            town_.reach(bent(0.5 * (area.u0 + area.u1), 0.5 * (area.w0 + area.w1)));
        const bool   terrace = reach < 0.45;  // row houses in the middle of town
        const double depth =
            std::min(random_->uniform(13.0, 17.0), (0.5 * (area.w1 - area.w0)) - 2.0);
        const std::size_t first = plan_.buildings.size();
        for (const bool upper : {false, true})
        {
            if (hasLongStreet(j, upper ? k + 1 : k))
            {
                rowOfHouses(area, upper, terrace, depth, reach, (upper ? k + 1 : k) == mainK_,
                            first);
            }
        }
        for (const bool right : {false, true})
        {
            if (hasCrossStreet(right ? j + 1 : j, k))
            {
                endHouse(area, right, terrace, depth, reach, first);
            }
        }
        plantGardens(area, first);
        leaveCrates(first);
    }

    /// Houses along one long side of a block, facing the street.
    void rowOfHouses(const BlockArea& area, bool upper, bool terrace, double depth, double reach,
                     bool main, std::size_t first)
    {
        double u = area.u0;
        while (u < area.u1 - 7.0)
        {
            const double frontage =
                terrace ? random_->uniform(7.5, 10.0) : random_->uniform(10.0, 15.0);
            const double end     = std::min(u + frontage, area.u1);
            const double gap     = terrace ? 0.0 : random_->uniform(1.5, 4.0);
            const double setback = terrace ? 0.0 : random_->uniform(0.5, 3.0);
            const double deep    = std::min(random_->uniform(8.0, 12.0), depth - setback);
            const double width   = end - u - gap;
            const double middle  = 0.5 * (u + end - gap);
            u                    = end;
            // Now and then a garden instead of a house.
            if (width < 6.0 || deep < 6.0 || (!terrace && random_->uniform() < 0.1))
            {
                continue;
            }
            const double w =
                upper ? area.w1 - setback - (0.5 * deep) : area.w0 + setback + (0.5 * deep);
            const double   angle = streetAngle(middle) + (upper ? kPi : 0.0);
            const Building b = house(bent(middle, w), Vec2d(0.5 * width, 0.5 * deep), angle, reach,
                                     main && reach < 0.7 && random_->uniform() < 0.7);
            if (overlapsOthers(b, first) || !addBuilding(b))
            {
                continue;
            }
            if (!terrace && random_->uniform() < 0.2)
            {
                addWing(plan_.buildings.back(), first);
            }
        }
    }

    /// A lower wing behind a house, making an L.
    void addWing(const Building& main, std::size_t first)
    {
        const Vec2d  x(std::cos(main.angle), std::sin(main.angle));
        const Vec2d  y    = rotate90(x);
        const double deep = random_->uniform(4.0, 6.0);
        const double side = random_->uniform() < 0.5 ? -1.0 : 1.0;
        Building     wing = main;
        wing.halfSize     = Vec2d(std::min((0.3 * main.halfSize.x) + 1.2, 3.5), 0.5 * deep);
        wing.centre       = main.centre + (y * (main.halfSize.y + wing.halfSize.y)) +
                            (x * side * (main.halfSize.x - wing.halfSize.x));
        wing.storeys      = std::max(1, main.storeys - 1);
        wing.use          = BuildingUse::HOUSE;
        wing.roof         = wing.roof == RoofKind::FLAT ? RoofKind::FLAT : RoofKind::HIP;
        wing.frontSide    = -1;  // no door
        if (!overlapsOthers(wing, first))
        {
            addBuilding(wing);
        }
    }

    /// A house at one end of a block, facing the cross street, between the rows.
    void endHouse(const BlockArea& area, bool right, bool terrace, double depth, double reach,
                  std::size_t first)
    {
        const double spanW = (area.w1 - depth) - (area.w0 + depth);
        if (spanW < 9.0)
        {
            return;
        }
        const double deep    = std::min(random_->uniform(8.0, 11.0), 0.3 * (area.u1 - area.u0));
        const double setback = terrace ? 0.0 : random_->uniform(0.5, 2.5);
        const double u =
            right ? area.u1 - setback - (0.5 * deep) : area.u0 + setback + (0.5 * deep);
        const double   side = std::atan2(town_.across.y, town_.across.x);
        const Building b    = house(bent(u, 0.5 * (area.w0 + area.w1)),
                                    Vec2d(0.5 * std::min(spanW - 1.0, 14.0), 0.5 * deep),
                                    right ? side : side + kPi, reach, false);
        if (!overlapsOthers(b, first))
        {
            addBuilding(b);
        }
    }

    /// Fruit trees in the gardens, clear of the houses.
    void plantGardens(const BlockArea& area, std::size_t first)
    {
        const int trees = static_cast<int>(random_->uniform(0.0, 3.5));
        for (int t = 0; t < trees; ++t)
        {
            // One draw to a line: C++ does not say which argument of a call is worked out
            // first, so two draws in one call come out in whichever order the compiler picked,
            // and the same habitat file would grow a different town under a different compiler.
            const double alongU  = random_->uniform(area.u0 + 4.0, area.u1 - 4.0);
            const double acrossW = random_->uniform(area.w0 + 4.0, area.w1 - 4.0);
            const Vec2d  p       = bent(alongU, acrossW);
            const bool   clear =
                std::none_of(plan_.buildings.begin() + static_cast<std::ptrdiff_t>(first),
                             plan_.buildings.end(), [&](const Building& b) {
                                 return boxDistance(p, b.centre, b.halfSize, b.angle) < 3.5;
                             });
            if (clear)
            {
                addTree(p, TreeSpecies::BROADLEAF, random_->uniform(5.0, 8.5));
            }
        }
    }

    /// A few crates and barrels by the doors.
    void leaveCrates(std::size_t first)
    {
        for (std::size_t i = first; i < plan_.buildings.size(); ++i)
        {
            const Building& b = plan_.buildings[i];
            if (b.frontSide != 0 || random_->uniform() >= 0.14)
            {
                continue;
            }
            const Vec2d x = Vec2d(std::cos(b.angle), std::sin(b.angle));
            const Vec2d front =
                b.centre - (rotate90(x) * (b.halfSize.y + 0.8)) + (x * (b.halfSize.x - 1.0));
            if (random_->uniform() < 0.5)
            {
                addProp(PropKind::CRATE, front, b.angle);
                if (random_->uniform() < 0.5)
                {
                    addProp(PropKind::CRATE, front, b.angle + 0.3, 0.6);
                }
            }
            else
            {
                addProp(PropKind::BARREL, front, 0.0);
                addProp(PropKind::BARREL, front - (x * 0.7), 0.0);
            }
        }
    }

    /// The town square: a fountain, a hall with a bell tower, market stalls and a cafe.
    bool layOutSquare()
    {
        const int j = squareJ_;
        const int k = squareK_;
        if (!isBlock(j, k))
        {
            return false;
        }
        const double u0    = uAt(j) + kCrossStreetHalfWidth;
        const double u1    = uAt(j + 1) - kCrossStreetHalfWidth;
        const double w0    = wAt(k) + kMainStreetHalfWidth;
        const double w1    = wAt(k + 1) - (hasLongStreet(j, k + 1) ? kStreetHalfWidth : 0.0);
        const double angle = std::atan2(town_.along.y, town_.along.x);
        const double uMid  = 0.5 * (u0 + u1);
        const double hallD = 12.0;
        const double open  = w1 - w0 - hallD - 2.0;  // the square itself, in front of the hall
        if (u1 - u0 < 30.0 || open < 18.0)
        {
            return false;
        }
        const double wSquare = w0 + (0.5 * open);
        plan_.paving.push_back({.box   = true,
                                .a     = at(uMid, wSquare),
                                .b     = Vec2d((0.5 * (u1 - u0)) + 1.0, (0.5 * open) + 1.0),
                                .angle = angle,
                                .style = 255});

        // The hall along the back, its bell tower at one end.
        const double hallW = std::min(26.0, u1 - u0 - 10.0);
        Building     hall  = house(at(uMid - 2.5, w1 - 1.0 - (0.5 * hallD)),
                                   Vec2d(0.5 * hallW, 0.5 * hallD), angle, 0.0, false);
        hall.use           = BuildingUse::HALL;
        hall.storeys       = 2;
        hall.storeyHeightM = 4.2;
        hall.roof          = RoofKind::HIP;
        hall.wallColour    = 0;
        hall.shutterColour = 0;
        addBuilding(hall);
        Building tower      = hall;
        tower.use           = BuildingUse::TOWER;
        tower.centre        = at(uMid - 2.5 + (0.5 * hallW) + 3.2, w1 - 1.0 - 3.0);
        tower.halfSize      = Vec2d(2.6);
        tower.storeys       = static_cast<int>(random_->uniform(5.0, 7.0));
        tower.storeyHeightM = 3.4;
        tower.roof          = RoofKind::PYRAMID;
        tower.roofPitchDeg  = 55.0;
        addBuilding(tower);

        // The fountain in the middle, benches and lamps around it.
        const Vec2d centre = at(uMid, wSquare);
        addFurniture(FurnitureKind::FOUNTAIN, centre, angle);
        for (int i = 0; i < 4; ++i)
        {
            const double a = angle + (0.25 * kPi) + (0.5 * kPi * i);
            addFurniture(FurnitureKind::BENCH, centre + (Vec2d(std::cos(a), std::sin(a)) * 7.5),
                         a + (0.5 * kPi));
            const double b = a + (0.25 * kPi);
            addLamp(centre + (Vec2d(std::cos(b), std::sin(b)) * 9.0));
        }
        // Planters and trees in the corners, lamps along the edges.
        for (const double su : {-1.0, 1.0})
        {
            for (const double sw : {-1.0, 1.0})
            {
                const Vec2d corner = at(uMid + (su * ((0.5 * (u1 - u0)) - 4.0)),
                                        wSquare + (sw * ((0.5 * open) - 4.0)));
                addTree(corner, TreeSpecies::BROADLEAF, random_->uniform(9.0, 12.0));
                addFurniture(FurnitureKind::PLANTER,
                             at(uMid + (su * ((0.5 * (u1 - u0)) - 9.0)),
                                wSquare + (sw * ((0.5 * open) - 2.0))),
                             angle);
                addLamp(at(uMid + (su * ((0.5 * (u1 - u0)) - 1.0)), wSquare + (sw * 3.0)));
            }
        }
        // Market stalls on one side, the cafe on the other.
        for (int i = 0; i < 3; ++i)
        {
            const Vec2d stall = at(u0 + 3.0, wSquare - 7.0 + (7.0 * i));
            addFurniture(FurnitureKind::STALL, stall, angle + (0.5 * kPi));
            addProp(PropKind::CRATE, stall + (town_.along * 1.8), angle);
        }
        for (int i = 0; i < 4; ++i)
        {
            const Vec2d table =
                at(u1 - 4.0 - random_->uniform(0.0, 1.0), wSquare - 7.5 + (5.0 * i));
            addProp(PropKind::TABLE, table, 0.0);
            const int chairs = 2 + static_cast<int>(random_->uniform(0.0, 2.0));
            for (int c = 0; c < chairs; ++c)
            {
                const double a = (2.0 * kPi * c / chairs) + random_->uniform(-0.3, 0.3);
                addProp(PropKind::CHAIR, table + (Vec2d(std::cos(a), std::sin(a)) * 0.75),
                        a + (0.5 * kPi));
            }
        }
        addProp(PropKind::BALL, centre + (town_.across * 5.0) + (town_.along * 4.0), 0.0);
        return true;
    }

    /// The river front: a stone footpath along the bank, with lamps, benches and poplars.
    void layRiverFront()
    {
        const Landscape& landscape = *site_.landscape;
        if (!landscape.hasRivers())
        {
            return;
        }
        const int stations = stepsBelow(-town_.halfLength, town_.halfLength + 1e-9, 12.0);
        for (int n = 0; n < stations; ++n)
        {
            // Walk from the town toward the river until the bank.
            const double u     = -town_.halfLength + (12.0 * n);
            const Vec2d  start = at(u, 0.0);
            if (town_.reach(start) > 1.0)
            {
                continue;
            }
            std::optional<Vec2d> bank;
            const int            steps = stepsBelow(0.0, 3.0 * town_.halfWidth, 1.0);
            for (int i = 0; i < steps; ++i)
            {
                const Vec2d       p     = at(u, -static_cast<double>(i));
                const SurfaceSpot spot  = town_.plane.surface(p);
                const double      shore = landscape.shoreDistance(spot.z, spot.theta, 50.0);
                if (shore < 4.5)
                {
                    bank = p;
                    break;
                }
            }
            if (!bank || town_.reach(*bank) > 1.1)
            {
                continue;
            }
            const Vec2d inland = town_.across;
            if (n % 2 == 0)
            {
                addLamp(*bank + (inland * 2.3));
            }
            if (n % 4 == 1)
            {
                addFurniture(FurnitureKind::BENCH, *bank + (inland * 0.2),
                             std::atan2(-inland.y, -inland.x) + (0.5 * kPi));
            }
            if (n % 2 == 1)
            {
                addTree(*bank + (inland * 6.5), TreeSpecies::POPLAR, random_->uniform(14.0, 19.0));
            }
        }
    }

    /// A stone bridge over the river, carrying the cross street beside the square.
    void layBridge()
    {
        const Landscape& landscape = *site_.landscape;
        if (!landscape.hasRivers())
        {
            return;
        }
        const int    j     = std::min(squareJ_ + 1, static_cast<int>(us_.size()) - 1);
        const double u     = uAt(j);
        const auto   shore = [&](double w) {
            const SurfaceSpot spot = town_.plane.surface(at(u, w));
            return landscape.shoreDistance(spot.z, spot.theta, 60.0);
        };
        // Walk from the main street toward the river, across it, and up the far bank.
        std::optional<double> nearBank;
        std::optional<double> farBank;
        const double          limit = -(3.0 * town_.halfWidth) - 300.0;
        const int             steps = stepsBelow(limit, bend(u), 0.5);
        for (int i = 0; i < steps; ++i)
        {
            const double w = bend(u) - (0.5 * i);
            const double s = shore(w);
            if (!nearBank && s < 1.0)
            {
                nearBank = w + 2.0;
            }
            if (nearBank && s > 2.0 && w < *nearBank - 8.0)
            {
                farBank = w - 1.0;
                break;
            }
        }
        if (!nearBank || !farBank || *nearBank - *farBank > 110.0)
        {
            return;
        }
        // The cross street runs down as far as the town's blocks; a lane continues to the bridge.
        int k = mainK_;
        while (k > 0 && hasCrossStreet(j, k - 1))
        {
            --k;
        }
        const double streetEnd = wAt(k) + bend(u);
        const Vec2d  from      = at(u, *nearBank);
        const Vec2d  to        = at(u, *farBank);
        if (streetEnd > *nearBank + 1.0)
        {
            const Vec2d approach = at(u, streetEnd);
            if (!clearOfBuildings(approach, from, kCrossStreetHalfWidth + 1.0) ||
                !addStreet(approach, from, kCrossStreetHalfWidth, 0.5))
            {
                return;
            }
        }
        if (clearOfBuildings(to, to - (town_.across * 40.0), kCrossStreetHalfWidth + 1.0))
        {
            addStreet(to, to - (town_.across * 40.0), kCrossStreetHalfWidth, 0.5);
        }
        plan_.bridges.push_back({.settlement = index_,
                                 .from       = from,
                                 .to         = to,
                                 .fromHeight = check_.height(from),
                                 .toHeight   = check_.height(to),
                                 .halfWidth  = kCrossStreetHalfWidth,
                                 .rise = std::min(2.2, (0.05 * glm::distance(from, to)) + 0.8)});
    }

    [[nodiscard]] bool clearOfBuildings(const Vec2d& from, const Vec2d& to, double halfWidth) const
    {
        return std::ranges::none_of(plan_.buildings, [&](const Building& b) {
            return std::ranges::any_of(
                       corners(b.centre, b.halfSize, b.angle),
                       [&](const Vec2d& c) { return segmentDistance(c, from, to) < halfWidth; }) ||
                   segmentDistance(b.centre, from, to) <
                       halfWidth + std::min(b.halfSize.x, b.halfSize.y);
        });
    }

    Site                site_;
    TownFrame           town_;
    std::size_t         index_;
    SplitMix64*         random_;
    GroundCheck         check_;
    std::vector<double> us_;
    std::vector<double> ws_;
    std::vector<bool>   blocks_;
    std::vector<Vec2d>  bend_;  // (u, swing of the long streets), sorted by u
    int                 mainK_   = 0;
    int                 squareJ_ = 0;
    int                 squareK_ = 0;
    TownPlan            plan_;
};

/// Paints a town's ground map: paving, built-up ground, the light of its lamps.
class GroundPainter
{
public:
    GroundPainter(const Site& site, TownFrame town, const TownPlan& plan)
      : site_(site), town_(std::move(town)), plan_(&plan)
    {
        frame();
        const std::size_t count = static_cast<std::size_t>(map_.width) * map_.height;
        distance_.assign(count, static_cast<float>(kBuiltReachM));
        style_.assign(count, 0);
        light_.assign(count, 0.0F);
    }

    GroundMap paint()
    {
        for (const Paving& paving : plan_->paving)
        {
            pave(paving);
        }
        for (const Vec2d& lamp : plan_->lamps)
        {
            light(lamp);
        }
        map_.texels.resize(distance_.size() * 4);
        for (std::uint32_t y = 0; y < map_.height; ++y)
        {
            for (std::uint32_t x = 0; x < map_.width; ++x)
            {
                finish(x, y);
            }
        }
        return std::move(map_);
    }

private:
    /// The map's extent: the town's outline and everything paved, with a margin.
    void frame()
    {
        Vec2d low(std::numeric_limits<double>::max());
        Vec2d high(std::numeric_limits<double>::lowest());
        for (const double su : {-1.0, 1.0})
        {
            for (const double sw : {-1.0, 1.0})
            {
                const Vec2d p =
                    town_.toPlan(su * 1.2 * town_.halfLength, sw * 1.2 * town_.halfWidth);
                low  = glm::min(low, p);
                high = glm::max(high, p);
            }
        }
        for (const Paving& paving : plan_->paving)
        {
            low  = glm::min(low, paving.reachMin());
            high = glm::max(high, paving.reachMax());
        }
        for (const Bridge& bridge : plan_->bridges)
        {
            low  = glm::min(low, glm::min(bridge.from, bridge.to));
            high = glm::max(high, glm::max(bridge.from, bridge.to));
        }
        low -= Vec2d(kMapMarginM);
        high += Vec2d(kMapMarginM);
        map_.origin = glm::floor(low);
        map_.texelM = 1.0;
        map_.width  = static_cast<std::uint32_t>(std::ceil(high.x - map_.origin.x));
        map_.height = static_cast<std::uint32_t>(std::ceil(high.y - map_.origin.y));
    }

    [[nodiscard]] Vec2d texel(std::uint32_t x, std::uint32_t y) const
    {
        return map_.origin + ((Vec2d(x, y) + 0.5) * map_.texelM);
    }
    [[nodiscard]] std::size_t index(std::uint32_t x, std::uint32_t y) const
    {
        return (static_cast<std::size_t>(y) * map_.width) + x;
    }
    /// The texels covering plan positions from `low` to `high`, as [x0, x1] x [y0, y1].
    [[nodiscard]] std::array<std::uint32_t, 4> span(const Vec2d& low, const Vec2d& high) const
    {
        const auto x = [&](double v) {
            return static_cast<std::uint32_t>(std::clamp(v - map_.origin.x, 0.0, map_.width - 1.0));
        };
        const auto y = [&](double v) {
            return static_cast<std::uint32_t>(
                std::clamp(v - map_.origin.y, 0.0, map_.height - 1.0));
        };
        return {x(low.x), x(high.x), y(low.y), y(high.y)};
    }

    /// The nearest paving (and its style), out to the built-up reach.
    void pave(const Paving& paving)
    {
        const auto [x0, x1, y0, y1] =
            span(paving.reachMin() - Vec2d(kBuiltReachM), paving.reachMax() + Vec2d(kBuiltReachM));
        for (std::uint32_t y = y0; y <= y1; ++y)
        {
            for (std::uint32_t x = x0; x <= x1; ++x)
            {
                const auto d = static_cast<float>(paving.distance(texel(x, y)));
                if (d < distance_[index(x, y)])
                {
                    distance_[index(x, y)] = d;
                    style_[index(x, y)]    = paving.style;
                }
            }
        }
    }

    /// A pool of light around a lamp.
    void light(const Vec2d& lamp)
    {
        const auto [x0, x1, y0, y1] = span(lamp - Vec2d(kLampRangeM), lamp + Vec2d(kLampRangeM));
        for (std::uint32_t y = y0; y <= y1; ++y)
        {
            for (std::uint32_t x = x0; x <= x1; ++x)
            {
                const Vec2d d = texel(x, y) - lamp;
                light_[index(x, y)] +=
                    static_cast<float>(std::exp(-glm::dot(d, d) / (2.0 * 4.5 * 4.5)));
            }
        }
    }

    /// One texel: the river front path, no paving under water, then encoded.
    void finish(std::uint32_t x, std::uint32_t y)
    {
        const Landscape& landscape = *site_.landscape;
        const Vec2d      p         = texel(x, y);
        const double     reach     = town_.reach(p);
        const double     range     = 0.5 * kGroundMapDistanceRange;
        const auto       nearest   = static_cast<double>(distance_[index(x, y)]);
        double           d         = nearest;
        std::uint8_t     kind      = style_[index(x, y)];
        if (landscape.hasRivers() && reach < 1.25)
        {
            const SurfaceSpot spot  = town_.plane.surface(p);
            const double      shore = landscape.shoreDistance(spot.z, spot.theta, 20.0);
            const double      river = riverX(site_, town_, p.y);
            const double      path  = std::max(kPromenadeNearM - shore, shore - kPromenadeFarM);
            if ((p.x - river) * town_.riverSide > 0.0 && reach < 1.1 && path < d)
            {
                d    = path;
                kind = 255;
            }
            d = std::max(d, 1.0 - shore);
        }
        const double built =
            std::max(1.0 - glm::smoothstep(0.95, 1.2, reach),
                     1.0 - glm::smoothstep(0.4 * kBuiltReachM, kBuiltReachM, nearest));
        const std::size_t at = index(x, y) * 4;
        map_.texels[at]      = toByte((d + range) / (2.0 * range));
        map_.texels[at + 1]  = kind;
        map_.texels[at + 2]  = toByte(built);
        map_.texels[at + 3]  = toByte(0.9 * static_cast<double>(light_[index(x, y)]));
    }

    Site                      site_;
    TownFrame                 town_;
    const TownPlan*           plan_;
    GroundMap                 map_;
    std::vector<float>        distance_;
    std::vector<std::uint8_t> style_;
    std::vector<float>        light_;
};

// ---- Farms ------------------------------------------------------------------------------------

/// Whether a spot on a torus's floor is within `clearM` of the foot of a spoke, where its lift
/// comes down (at the bottom of the tube, under the spoke).
bool nearLiftFoot(const HabitatGeometry& geometry, const SurfaceSpot& spot, double clearM)
{
    const auto& torus = geometry.enclosure().torus();
    if (!torus)
    {
        return false;
    }
    const double radius = geometry.radius();
    for (int k = 0; k < torus->spokes; ++k)
    {
        const double round =
            HabitatGeometry::angularDistance(spot.theta, torus->spokeAngle(k)) * radius;
        if (std::hypot(round, spot.z) < clearM)
        {
            return true;
        }
    }
    return false;
}

/// Where to try a farmstead next: anywhere on a band running round the axis, or along a valley
/// away from its ends.
SurfaceSpot farmSpot(const HabitatGeometry& geometry, const LandBand& band, SplitMix64& random)
{
    if (band.axis == BandAxis::AROUND)
    {
        const double along  = random.uniform(band.alongMinM, band.alongMaxM);
        const double across = random.uniform(-0.8, 0.8) * band.halfWidthM;
        return band.toSurface(Vec2d(across, along));
    }
    const double radius   = geometry.radius();
    const double landHalf = geometry.landHalfAngle() * radius;
    const double margin   = std::min(800.0, 0.1 * (geometry.floorZMax() - geometry.floorZMin()));
    const double z = random.uniform(geometry.floorZMin() + margin, geometry.floorZMax() - margin);
    const double theta =
        geometry.landCenter(band.index) + (random.uniform(-0.8, 0.8) * landHalf / radius);
    return {.z = z, .theta = theta};
}

/// Whether a torus keeps farms off a spot: they keep to the farmland, clear of the lifts' feet.
bool keepsFarmsOut(const HabitatGeometry& geometry, const SurfaceSpot& spot)
{
    return geometry.kind() == HabitatKind::STANFORD_TORUS &&
           (torusKeepsOut(geometry.spec().torus, spot.theta, false) ||
            nearLiftFoot(geometry, spot, kFarmRadiusM));
}

/// What lies about on a farm: hay bales by the barn, and two trees by the house, which faces `dir`.
void addFarmyard(const GroundCheck& check, const Building& barn, const Vec2d& dir,
                 std::size_t index, SplitMix64& random, std::vector<PropPlacement>& props,
                 std::vector<StandingTree>& trees)
{
    const Vec2d barnX(std::cos(barn.angle), std::sin(barn.angle));
    const Vec2d yard  = barn.centre - (rotate90(barnX) * (barn.halfSize.y + 3.5));
    const int   bales = 3 + static_cast<int>(random.uniform(0.0, 4.0));
    for (int b = 0; b < bales; ++b)
    {
        const Vec2d p = yard + (barnX * (1.3 * (b - (0.5 * bales)))) +
                        (rotate90(barnX) * random.uniform(-0.3, 0.3));
        if (check.dry(p, 2.0))
        {
            const Vec3d ground = check.plane.point(p, check.height(p));
            props.push_back(
                {.kind        = PropKind::HAY_BALE,
                 .position    = ground,
                 .orientation = floorOrientation(ground, 0.0, check.plane.alongDirection(p)),
                 .tint        = static_cast<float>(random.uniform())});
        }
    }
    for (const double side : {-1.0, 1.0})
    {
        const Vec2d p = (dir * -9.0) + (rotate90(dir) * (side * 7.0));
        if (check.dry(p, 2.0))
        {
            trees.push_back({.settlement = index,
                             .position   = check.plane.point(p, check.height(p)),
                             .species    = TreeSpecies::BROADLEAF,
                             .heightM    = random.uniform(9.0, 13.0)});
        }
    }
}

std::optional<Settlement> planFarm(const Site& site, int valley, std::size_t index,
                                   const std::vector<Settlement>& others, SplitMix64& random,
                                   std::vector<Building>&      buildings,
                                   std::vector<PropPlacement>& props,
                                   std::vector<StandingTree>&  trees)
{
    const HabitatGeometry& geometry = *site.geometry;
    const LandBand&        band     = geometry.band(valley);
    // Clear of the windows beside a valley; on a narrow band running round, clear of its ends,
    // and closer to the water and the neighbours, or a band a few hundred metres wide has no room.
    const bool   around    = band.axis == BandAxis::AROUND;
    const double clearance = around ? std::min(150.0, 0.4 * band.halfWidthM) : 150.0;
    const double dryM      = around ? 35.0 : 70.0;
    const double townRoomM = around ? 60.0 : 250.0;
    const double farmRoomM = around ? 120.0 : 400.0;
    for (int attempt = 0; attempt < kFarmAttempts; ++attempt)
    {
        const SurfaceSpot spot  = farmSpot(geometry, band, random);
        const double      z     = spot.z;
        const double      theta = spot.theta;
        const FloorPlane  plane = geometry.spec().settlements.towns.empty()
                                      ? FloorPlane::onBand(band, z, theta)
                                      : FloorPlane::levelOnBand(band, z, theta);
        const GroundCheck check{.site = site, .plane = plane, .valley = valley};
        const Vec3d       here    = plane.point(Vec2d(0.0), 0.0);
        const bool        crowded = std::ranges::any_of(others, [&](const Settlement& other) {
            const double room =
                other.kind == SettlementKind::TOWN ? other.radiusM + townRoomM : farmRoomM;
            return glm::distance(other.plane.point(Vec2d(0.0), 0.0), here) < room;
        });
        if (keepsFarmsOut(geometry, spot) || crowded || !check.dry(Vec2d(0.0), dryM) ||
            check.distanceToWindow(Vec2d(0.0)) < clearance ||
            site.landscape->woodland(z, theta) > 0.35)
        {
            continue;
        }
        const double angle = random.uniform(0.0, 2.0 * kPi);
        const Vec2d  dir(std::cos(angle), std::sin(angle));
        Building     house;
        house.use        = BuildingUse::FARMHOUSE;
        house.settlement = index;
        house.centre     = Vec2d(0.0);
        // One draw to a line: which argument of a call is worked out first is up to the
        // compiler, so two draws in one call would come out in a different order elsewhere.
        const double houseLong = random.uniform(5.5, 6.5);
        const double houseDeep = random.uniform(4.0, 4.6);
        house.halfSize         = Vec2d(houseLong, houseDeep);
        house.angle            = angle;
        house.storeys          = 2;
        house.roof             = RoofKind::GABLE;
        house.roofPitchDeg     = random.uniform(30.0, 38.0);
        house.wallColour       = static_cast<std::uint8_t>(random.next() % 3);
        house.roofColour       = static_cast<std::uint8_t>(random.next() % 4);
        house.shutterColour    = static_cast<std::uint8_t>(1 + (random.next() % 4));
        house.seed             = static_cast<std::uint32_t>(random.next());
        Building barn          = house;
        barn.use               = BuildingUse::BARN;
        const double barnAway  = random.uniform(20.0, 26.0);
        const double barnAside = random.uniform(-6.0, 6.0);
        barn.centre            = (dir * barnAway) + (rotate90(dir) * barnAside);
        const double barnLong  = random.uniform(9.0, 12.0);
        const double barnDeep  = random.uniform(5.5, 6.5);
        barn.halfSize          = Vec2d(barnLong, barnDeep);
        barn.angle             = angle + (0.5 * kPi);
        barn.storeys           = 1;
        barn.storeyHeightM     = random.uniform(5.5, 6.5);
        barn.roofPitchDeg      = random.uniform(35.0, 42.0);
        barn.wallColour        = static_cast<std::uint8_t>(random.next() % 2);
        barn.shutterColour     = 0;
        barn.seed              = static_cast<std::uint32_t>(random.next());
        const auto houseLevel  = check.footprint(house.centre, house.halfSize, house.angle);
        const auto barnLevel   = check.footprint(barn.centre, barn.halfSize, barn.angle);
        if (!houseLevel || !barnLevel)
        {
            continue;
        }
        house.floorHeight = houseLevel->x;
        house.foundation  = houseLevel->y;
        barn.floorHeight  = barnLevel->x;
        barn.foundation   = barnLevel->y;

        Settlement farm;
        farm.kind          = SettlementKind::FARM;
        farm.name          = "a farmstead";
        farm.valley        = valley;
        farm.plane         = plane;
        farm.radiusM       = kFarmRadiusM;
        farm.boundsMin     = Vec2d(-kFarmRadiusM);
        farm.boundsMax     = Vec2d(kFarmRadiusM);
        farm.buildingCount = 2;
        buildings.push_back(house);
        buildings.push_back(barn);

        addFarmyard(check, barn, dir, index, random, props, trees);
        return farm;
    }
    return std::nullopt;
}

/// Grows the plan bounds of a settlement to cover its buildings.
void fitBounds(Settlement& place, std::span<const Building> buildings)
{
    for (const Building& b : buildings)
    {
        for (const Vec2d& corner : corners(b.centre, b.halfSize + Vec2d(2.0), b.angle))
        {
            place.boundsMin = glm::min(place.boundsMin, corner);
            place.boundsMax = glm::max(place.boundsMax, corner);
        }
    }
}

/// Adds a town of the drawn worlds to the habitat's settlements, if it can be built there.
bool addHillTown(const Site& site, const HillTownSite& where, const KeepClear& keepClear,
                 TerrainGrid& ground, const char* name, SplitMix64& random, Settlements& out)
{
    const std::size_t index = out.places.size();
    auto              built = buildHillTown(site, where, keepClear, ground, index, random);
    if (!built)
    {
        return false;
    }
    Settlement town;
    town.kind      = SettlementKind::TOWN;
    town.name      = name;
    town.valley    = where.valley;
    town.plane     = where.plane;
    town.radiusM   = built->radiusM;
    town.streets   = built->plan.streets;
    town.ground    = std::move(built->ground);
    town.boundsMin = town.ground.origin;
    town.boundsMax =
        town.ground.origin + (Vec2d(town.ground.width, town.ground.height) * town.ground.texelM);
    town.drawnWorld = true;

    TownPlan const& plan = built->plan;
    town.buildingCount   = plan.buildings.size();
    out.places.push_back(std::move(town));
    const auto append = [](auto& to, const auto& from) {
        to.insert(to.end(), from.begin(), from.end());
    };
    append(out.buildings, plan.buildings);
    append(out.furniture, plan.furniture);
    append(out.bridges, plan.bridges);
    append(out.props, plan.props);
    append(out.trees, plan.trees);
    append(out.masonry, plan.masonry);
    append(out.stairs, plan.stairs);
    append(out.boundaries, plan.boundaries);
    append(out.jetties, plan.jetties);
    return true;
}

/// Somewhere a village would have grown up of itself: near a shore but above it, on a slope it can
/// climb, clear of the places already there and of the railway. The best of a good many spots.
std::optional<HillTownSite> findVillage(const Site& site, int valley, const Vec2d& alongRange,
                                        const KeepClear& keepClear, const Settlements& so,
                                        SplitMix64& random)
{
    const LandBand& band  = site.geometry->band(valley);
    const double    size  = site.geometry->spec().settlements.townRadiusM;
    const double    longM = size * random.uniform(0.55, 1.0);
    const double    wideM = longM * random.uniform(0.5, 0.68);
    const double    landM = band.halfWidthM - kBandEdgeMarginM - (0.8 * wideM);
    // Open country between one village and the next, less of it in a small world.
    const double                apartM = 420.0 * std::min(1.0, site.geometry->radius() / 2000.0);
    double                      best   = 0.0;
    std::optional<HillTownSite> found;
    for (int attempt = 0; attempt < 60; ++attempt)
    {
        const double      x     = random.uniform(-1.0, 1.0) * landM;
        const double      y     = random.uniform(alongRange.x, alongRange.y);
        const double      taste = random.uniform(0.0, 0.25);
        const SurfaceSpot spot  = band.toSurface(Vec2d(x, y));
        const FloorPlane  plane = FloorPlane::levelOnBand(band, spot.z, spot.theta);
        const GroundCheck check{.site = site, .plane = plane, .valley = valley};
        const Vec3d       here    = plane.point(Vec2d(0.0), 0.0);
        const bool        crowded = std::ranges::any_of(so.places, [&](const Settlement& other) {
            return glm::distance(other.plane.point(Vec2d(0.0), 0.0), here) <
                   other.radiusM + longM + apartM;
        });
        const bool railway = railwayDistance(site.geometry->spec(), band, Vec2d(x, y)) < 45.0 ||
                             (keepClear && keepClear(spot.z, spot.theta, 45.0));
        // Nor on ground the habitat's file keeps open for a view.
        const bool glade =
            std::ranges::any_of(site.geometry->spec().terrain.glades, [&](const GladeSpec& kept) {
                return kept.band == valley &&
                       std::hypot(x - kept.acrossM, band.alongGap(kept.alongM, y)) <
                           kept.radiusM + (0.8 * longM);
            });
        if (crowded || railway || glade || !check.dry(Vec2d(0.0), 40.0))
        {
            continue;
        }
        const Vec2d  gradient(check.height(Vec2d(40.0, 0.0)) - check.height(Vec2d(-40.0, 0.0)),
                              check.height(Vec2d(0.0, 40.0)) - check.height(Vec2d(0.0, -40.0)));
        const double slope = glm::length(gradient) / 80.0;
        const double shore = site.landscape->shoreDistance(spot.z, spot.theta, 600.0);
        if (slope > 0.42)
        {
            continue;
        }
        const double score = taste + (0.6 * (1.0 - glm::smoothstep(60.0, 420.0, shore))) +
                             (0.45 * glm::smoothstep(0.02, 0.10, slope) *
                              (1.0 - glm::smoothstep(0.22, 0.4, slope))) +
                             0.05;
        if (score > best)
        {
            best           = score;
            const Vec2d up = slope > 0.02 ? glm::normalize(gradient) : Vec2d(1.0, 0.0);
            found          = HillTownSite{.plane       = plane,
                                          .valley      = valley,
                                          .along       = -rotate90(up),
                                          .halfLengthM = longM,
                                          .halfWidthM  = wideM,
                                          .drawn       = false,
                                          .landmark    = false,
                                          .landing     = {}};
            if (shore < 260.0)
            {
                // Its boats lie at the nearest water.
                const auto depth = [&](const Vec2d& p) {
                    const SurfaceSpot at = plane.surface(p);
                    return site.landscape->shoreDistance(at.z, at.theta, 600.0);
                };
                const Vec2d away(depth(Vec2d(6.0, 0.0)) - depth(Vec2d(-6.0, 0.0)),
                                 depth(Vec2d(0.0, 6.0)) - depth(Vec2d(0.0, -6.0)));
                if (glm::length(away) > 1e-6)
                {
                    found->landing = glm::normalize(away) * -shore;
                }
            }
        }
    }
    return found;
}

/// The points of the terrain that are not where they were.
std::vector<GroundChange> groundMoved(const TerrainGrid& before, const TerrainGrid& after)
{
    std::vector<GroundChange> moved;
    const auto                columns = static_cast<std::size_t>(after.layout.columns);
    for (std::size_t i = 0; i < after.heights.size(); ++i)
    {
        if (after.heights[i] != before.heights[i])
        {
            moved.push_back({.column = static_cast<std::uint32_t>(i % columns),
                             .row    = static_cast<std::uint32_t>(i / columns),
                             .value  = after.heights[i]});
        }
    }
    return moved;
}

/// The settlements of a habitat that draws its own towns: those first, then villages wherever
/// there is a good place for one, then farms. The ground they are built on is moved to suit them.
Settlements planDrawnWorld(const Site& site, const KeepClear& keepClear)
{
    const HabitatGeometry& geometry = *site.geometry;
    const SettlementSpec&  spec     = geometry.spec().settlements;
    SplitMix64             random(hashSeed(geometry.spec().terrain.seed, 0xD2A7));
    TerrainGrid            ground = *site.grid;
    const Site  moved{.geometry = site.geometry, .grid = &ground, .landscape = site.landscape};
    Settlements out;

    std::vector<const char*> names(kTownNames.begin(), kTownNames.end());
    for (std::size_t i = names.size() - 1; i > 0; --i)
    {
        const std::uint64_t pick = random.next() % (i + 1);
        std::swap(names[i], names[pick]);
    }
    const auto name = [&] { return names[out.places.size() % names.size()]; };

    bool landmark = true;  // the first drawn is the one the view is composed round
    for (const TownSite& drawn : spec.towns)
    {
        SplitMix64        townRandom(random.next());
        const LandBand&   band    = geometry.band(drawn.band);
        const SurfaceSpot spot    = band.toSurface(Vec2d(drawn.acrossM, drawn.alongM));
        const double      heading = glm::radians(drawn.headingDeg);
        HillTownSite      where{.plane       = FloorPlane::levelOnBand(band, spot.z, spot.theta),
                                .valley      = drawn.band,
                                .along       = Vec2d(std::sin(heading), std::cos(heading)),
                                .halfLengthM = drawn.halfLengthM,
                                .halfWidthM  = drawn.halfWidthM,
                                .landmark    = landmark,
                                .landing     = {}};
        if (drawn.landing)
        {
            const SurfaceSpot at =
                band.toSurface(Vec2d(drawn.landing->acrossM, drawn.landing->alongM));
            where.landing = where.plane.toPlan(at.z, at.theta);
        }
        landmark = false;
        addHillTown(moved, where, keepClear, ground, name(), townRandom, out);
    }
    for (int valley = 0; valley < geometry.bandCount(); ++valley)
    {
        const LandBand& band  = geometry.band(valley);
        const double    share = band.alongLengthM() / std::max(spec.townsPerValley, 1);
        for (int i = 0; i < spec.townsPerValley; ++i)
        {
            SplitMix64  townRandom(random.next());
            const Vec2d range(band.alongMinM + (share * i), band.alongMinM + (share * (i + 1)));
            const auto  where = findVillage(moved, valley, range, keepClear, out, townRandom);
            if (where)
            {
                addHillTown(moved, *where, keepClear, ground, name(), townRandom, out);
            }
        }
        for (int i = 0; i < spec.farmsPerValley; ++i)
        {
            SplitMix64        farmRandom(random.next());
            const std::size_t first     = out.buildings.size();
            const std::size_t firstProp = out.props.size();
            const std::size_t firstTree = out.trees.size();
            auto farm = planFarm(moved, valley, out.places.size(), out.places, farmRandom,
                                 out.buildings, out.props, out.trees);
            if (!farm)
            {
                continue;
            }
            const auto onRailway = [&](const Building& b) {
                const SurfaceSpot spot = farm->plane.surface(b.centre);
                const double      room = glm::length(b.halfSize) + 12.0;
                return railwayDistance(geometry.spec(), band, band.toPlan(spot.z, spot.theta)) <
                           room ||
                       (keepClear && keepClear(spot.z, spot.theta, room));
            };
            const auto built = std::span(out.buildings).subspan(first);
            if (std::ranges::any_of(built, onRailway))
            {
                out.buildings.resize(first);
                out.props.resize(firstProp);
                out.trees.resize(firstTree);
                continue;
            }
            const GroundCheck check{.site = moved, .plane = farm->plane, .valley = valley};
            for (Building& b : built)
            {
                finishFarm(b, check);
            }
            fitBounds(*farm, built);
            farm->drawnWorld = true;
            out.places.push_back(std::move(*farm));
        }
    }

    out.earthworks = groundMoved(*site.grid, ground);
    return out;
}

}  // namespace

FloorPlane FloorPlane::onBand(const LandBand& band, double z, double theta)
{
    if (band.axis == BandAxis::ALONG_Z)
    {
        return {.z0 = z, .theta0 = wrapAngle(theta), .radius = band.radiusM};
    }
    return {.z0      = z,
            .theta0  = wrapAngle(theta),
            .radius  = band.profile->radiusAt(z).value_or(band.radiusM),
            .axis    = BandAxis::AROUND,
            .u0      = band.profile->arcAt(z),
            .profile = band.profile};
}

FloorPlane FloorPlane::levelOnBand(const LandBand& band, double z, double theta)
{
    FloorPlane plane = onBand(band, z, theta);
    if (band.axis == BandAxis::AROUND)
    {
        // Level already wherever the floor is a cylinder.
        const double low  = band.profile->radiusAt(band.toSurface(Vec2d(-band.halfWidthM, 0.0)).z)
                                .value_or(band.radiusM);
        const double high = band.profile->radiusAt(band.toSurface(Vec2d(band.halfWidthM, 0.0)).z)
                                .value_or(band.radiusM);
        plane.level       = std::min(low, high) < band.radiusM - 0.5;
    }
    return plane;
}

SurfaceSpot FloorPlane::surface(const Vec2d& p) const
{
    if (level)
    {
        return {.z = z0 - p.x, .theta = theta0 + (p.y / radius)};
    }
    if (axis == BandAxis::ALONG_Z)
    {
        return {.z = z0 + p.y, .theta = theta0 + (p.x / radius)};
    }
    return {.z = profile->pointAt(u0 - p.x).x, .theta = theta0 + (p.y / radius)};
}

Vec3d FloorPlane::point(const Vec2d& p, double height) const
{
    if (level)
    {
        const double t = theta0 + (p.y / radius);
        const double r = radius - height;
        return {r * std::cos(t), r * std::sin(t), z0 - p.x};
    }
    if (axis == BandAxis::ALONG_Z)
    {
        const double t = theta0 + (p.x / radius);
        const double r = radius - height;
        return {r * std::cos(t), r * std::sin(t), z0 + p.y};
    }
    const Vec2d  floor = profile->pointAt(u0 - p.x);  // (z, r)
    const double t     = theta0 + (p.y / radius);
    const double r     = floor.y - height;
    return {r * std::cos(t), r * std::sin(t), floor.x};
}

Vec2d FloorPlane::toPlan(double z, double theta) const
{
    const double around = std::remainder(theta - theta0, 2.0 * kPi) * radius;
    if (axis == BandAxis::ALONG_Z)
    {
        return {around, z - z0};
    }
    return {level ? z0 - z : u0 - profile->arcAt(z), around};
}

Vec3d FloorPlane::alongDirection(const Vec2d& p) const
{
    if (axis == BandAxis::ALONG_Z)
    {
        return {0.0, 0.0, 1.0};
    }
    const double t = theta0 + (p.y / radius);
    return {-std::sin(t), std::cos(t), 0.0};
}

Vec4d GroundMap::sample(const Vec2d& p) const
{
    if (width < 2 || height < 2)
    {
        return Vec4d(0.0);
    }
    const Vec2d t = ((p - origin) / texelM) - 0.5;
    if (t.x < 0.0 || t.y < 0.0 || t.x > width - 1.0 || t.y > height - 1.0)
    {
        return Vec4d(0.0);
    }
    const auto  x0 = std::min(static_cast<std::uint32_t>(t.x), width - 2);
    const auto  y0 = std::min(static_cast<std::uint32_t>(t.y), height - 2);
    const Vec2d f  = t - Vec2d(x0, y0);
    const auto  at = [&](std::uint32_t x, std::uint32_t y) {
        const std::size_t offset = ((static_cast<std::size_t>(y) * width) + x) * 4;
        return Vec4d(texels[offset], texels[offset + 1], texels[offset + 2], texels[offset + 3]) /
               255.0;
    };
    return glm::mix(glm::mix(at(x0, y0), at(x0 + 1, y0), f.x),
                    glm::mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), f.x), f.y);
}

double GroundMap::pavingDistance(const Vec2d& p) const
{
    const Vec2d t = (p - origin) / texelM;
    if (t.x < 0.0 || t.y < 0.0 || t.x > width || t.y > height)
    {
        return 0.5 * kGroundMapDistanceRange;
    }
    return (sample(p).x - 0.5) * kGroundMapDistanceRange;
}

bool Settlements::keepsTreesOff(double z, double theta) const
{
    return std::ranges::any_of(places, [&](const Settlement& place) {
        const Vec2d p = place.plane.toPlan(z, theta);
        if (p.x < place.boundsMin.x || p.y < place.boundsMin.y || p.x > place.boundsMax.x ||
            p.y > place.boundsMax.y)
        {
            return false;
        }
        if (place.kind == SettlementKind::FARM)
        {
            return glm::length(p) < place.radiusM;
        }
        return place.ground.sample(p).z > 0.1 || place.ground.pavingDistance(p) < 3.0;
    });
}

const Settlement* Settlements::townAt(double z, double theta) const
{
    for (const Settlement& place : places)
    {
        if (place.kind != SettlementKind::TOWN)
        {
            continue;
        }
        const Vec2d p = place.plane.toPlan(z, theta);
        if (p.x >= place.boundsMin.x && p.y >= place.boundsMin.y && p.x <= place.boundsMax.x &&
            p.y <= place.boundsMax.y)
        {
            return &place;
        }
    }
    return nullptr;
}

std::size_t Settlements::townCount() const
{
    return static_cast<std::size_t>(
        std::ranges::count(places, SettlementKind::TOWN, &Settlement::kind));
}

Settlements planSettlements(const HabitatGeometry& geometry, const TerrainGrid& grid,
                            const KeepClear& keepClear)
{
    const Site site{.geometry = &geometry, .grid = &grid, .landscape = &geometry.landscape()};
    const SettlementSpec& spec = geometry.spec().settlements;
    if (!spec.towns.empty())
    {
        return planDrawnWorld(site, keepClear);
    }
    SplitMix64  random(hashSeed(geometry.spec().terrain.seed, 0x70E5));
    Settlements out;

    // Names, shuffled.
    std::vector<const char*> names(kTownNames.begin(), kTownNames.end());
    for (std::size_t i = names.size() - 1; i > 0; --i)
    {
        const std::uint64_t pick = random.next() % (i + 1);
        std::swap(names[i], names[pick]);
    }

    for (int valley = 0; valley < geometry.bandCount(); ++valley)
    {
        for (int i = 0; i < spec.townsPerValley; ++i)
        {
            SplitMix64 townRandom(hashSeed(random.next(), static_cast<std::uint64_t>(i)));
            const auto frame = placeTown(site, valley, i, spec.townsPerValley, townRandom);
            if (!frame)
            {
                continue;
            }
            const std::size_t index = out.places.size();
            TownBuilder       builder(site, *frame, index, townRandom);
            TownPlan          plan = builder.build();
            if (plan.buildings.size() < 3)
            {
                continue;
            }
            Settlement town;
            town.kind      = SettlementKind::TOWN;
            town.name      = names[index % names.size()];
            town.valley    = valley;
            town.plane     = frame->plane;
            town.radiusM   = frame->halfLength;
            town.streets   = plan.streets;
            town.ground    = GroundPainter(site, *frame, plan).paint();
            town.boundsMin = town.ground.origin;
            town.boundsMax = town.ground.origin +
                             (Vec2d(town.ground.width, town.ground.height) * town.ground.texelM);
            town.buildingCount = plan.buildings.size();
            out.places.push_back(std::move(town));
            out.buildings.insert(out.buildings.end(), plan.buildings.begin(), plan.buildings.end());
            out.furniture.insert(out.furniture.end(), plan.furniture.begin(), plan.furniture.end());
            out.bridges.insert(out.bridges.end(), plan.bridges.begin(), plan.bridges.end());
            out.props.insert(out.props.end(), plan.props.begin(), plan.props.end());
            out.trees.insert(out.trees.end(), plan.trees.begin(), plan.trees.end());
        }
    }
    for (int valley = 0; valley < geometry.bandCount(); ++valley)
    {
        for (int i = 0; i < spec.farmsPerValley; ++i)
        {
            SplitMix64        farmRandom(hashSeed(random.next(), 0xFA53));
            const std::size_t first = out.buildings.size();
            auto farm = planFarm(site, valley, out.places.size(), out.places, farmRandom,
                                 out.buildings, out.props, out.trees);
            if (farm)
            {
                fitBounds(*farm, std::span(out.buildings).subspan(first));
                out.places.push_back(std::move(*farm));
            }
        }
    }
    return out;
}

void gradeForSettlements(TerrainGrid& grid, const Settlements& settlements)
{
    for (const GroundChange& change : settlements.earthworks)
    {
        const std::size_t at =
            (static_cast<std::size_t>(change.row) * grid.layout.columns) + change.column;
        grid.heights.at(at) = change.value;
    }
}

void stampSettlements(TerrainGrid& grid, const Settlements& settlements)
{
    const TerrainGridLayout& layout = grid.layout;
    for (const Settlement& place : settlements.places)
    {
        // The cover map's texels (two grid cells each) over the settlement's plan.
        const SurfaceSpot low  = place.plane.surface(place.boundsMin);
        const SurfaceSpot high = place.plane.surface(place.boundsMax);
        const Vec2d       a    = grid.cellAt(low.z, low.theta);
        const Vec2d       b    = grid.cellAt(high.z, high.theta);
        const auto   rowFrom = static_cast<std::int64_t>(std::floor(std::min(a.y, b.y) / 2.0)) - 1;
        const auto   rowTo   = static_cast<std::int64_t>(std::ceil(std::max(a.y, b.y) / 2.0)) + 1;
        const double columnSpan = std::remainder(b.x - a.x, static_cast<double>(layout.columns));
        const auto   columnFrom =
            static_cast<std::int64_t>(std::floor(std::min(a.x, a.x + columnSpan) / 2.0)) - 1;
        const auto columnTo =
            static_cast<std::int64_t>(std::ceil(std::max(a.x, a.x + columnSpan) / 2.0)) + 1;
        for (std::int64_t row = std::max<std::int64_t>(rowFrom, 0);
             row <= std::min<std::int64_t>(rowTo, grid.coverRows - 1); ++row)
        {
            const double z =
                static_cast<double>(grid.profile[static_cast<std::size_t>(
                                                     std::min<std::int64_t>(2 * row, layout.cells))]
                                        .x);
            for (std::int64_t c = columnFrom; c <= columnTo; ++c)
            {
                const auto column = static_cast<std::uint32_t>(
                    ((c % grid.coverColumns) + grid.coverColumns) % grid.coverColumns);
                const double      theta = layout.theta(2.0 * column);
                const std::size_t at =
                    ((static_cast<std::size_t>(row) * grid.coverColumns) + column) * 4;
                if (settlements.keepsTreesOff(z, theta))
                {
                    grid.cover[at] = 0;
                }
                if (place.kind == SettlementKind::TOWN)
                {
                    grid.cover[at + 2] = 255;
                }
            }
        }
    }
}

void addStandingTrees(TreeLayer& layer, const Settlements& settlements)
{
    constexpr double kCrownMargin = 25.0;
    for (std::size_t place = 0; place < settlements.places.size(); ++place)
    {
        std::array<std::vector<TreeInstance>, kTreeSpeciesCount> bySpecies;
        const Vec3d origin = settlements.places[place].plane.point(Vec2d(0.0), 0.0);
        Vec3d       low(std::numeric_limits<double>::max());
        Vec3d       high(std::numeric_limits<double>::lowest());
        SplitMix64  random(hashSeed(0x7EE, place));
        for (const StandingTree& tree : settlements.trees)
        {
            if (tree.settlement != place)
            {
                continue;
            }
            const Vec3d local = tree.position - origin;
            low               = glm::min(low, local);
            high              = glm::max(high, local);
            const double turn = random.uniform();  // one draw to a line: see planFarm
            const double tint = random.uniform();
            bySpecies.at(static_cast<std::size_t>(tree.species))
                .push_back({.position = Vec3f(local),
                            .packed   = packTree(tree.heightM, turn, tree.species, tint)});
        }
        if (low.x > high.x)
        {
            continue;
        }
        TreeTile tile;
        tile.origin    = origin;
        tile.boundsMin = Vec3f(low - Vec3d(kCrownMargin));
        tile.boundsMax = Vec3f(high + Vec3d(kCrownMargin));
        tile.first     = static_cast<std::uint32_t>(layer.instances.size());
        for (std::size_t s = 0; s < kTreeSpeciesCount; ++s)
        {
            tile.counts.at(s) = static_cast<std::uint32_t>(bySpecies.at(s).size());
            layer.instances.insert(layer.instances.end(), bySpecies.at(s).begin(),
                                   bySpecies.at(s).end());
        }
        layer.tiles.push_back(tile);
    }
}

}  // namespace StarshipSimulator
