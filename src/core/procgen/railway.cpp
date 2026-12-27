#include "StarshipSimulator/core/procgen/railway.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/SimplexNoise.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kStepM = 4.0;  // between points on the track: rails are straight between them

// The alignment: how steep it may be, and how far it may leave the ground.
constexpr double kMaxGrade      = 0.035;  // adhesion lines in the Alps take twice this
constexpr double kPlatformGrade = 0.006;
constexpr double kMaxCutM       = 8.0;
constexpr double kMaxBankM      = 7.0;  // above that it goes on arches
constexpr int    kIronPasses    = 420;  // of smoothing the land into what a line could follow
constexpr int    kRoundPasses   = 70;   // and of rounding its corners into vertical curves

// Earthworks.
constexpr double kFormationHalfM = 2.9;   // half the level strip the track lies on
constexpr double kBankSlope      = 1.55;  // metres out for each metre up or down
constexpr double kCutSlope       = 1.15;  // cuttings stand steeper than banks ...
constexpr double kRockFromM      = 4.0;   // ... and are down to the rock this far out,
constexpr double kRockSlope      = 0.45;  // which stands steeper still

constexpr double kVergeM = 4.5;  // the woods stand back this far from the earthworks

// Where there is no room for a bank between the line and a river: a crag (RiverCrag).
constexpr std::uint64_t kCragSeed = 0x5EA0F0C4A6ULL;

// Bridges.
constexpr double kViaductFromM   = 40.0;  // water wider than this is crossed on arches
constexpr double kViaductBankM   = 10.0;  // which start this far back from the water
constexpr double kGirderBankM    = 4.0;
constexpr double kSpringingM     = 1.15;  // the arches spring from this far above the water
constexpr double kArchPitchM     = 11.0;  // from pier to pier, about
constexpr double kGirderDropM    = 0.95;  // from the rail head to the bottom of a girder
constexpr double kGirderClearM   = 1.6;   // which is this far above the water
constexpr double kGirderSpanM    = 36.0;  // the longest
constexpr double kDryArchFromM   = 6.4;   // a hollow deeper than this is crossed on arches ...
constexpr double kDryArchEndM    = 4.2;   // ... from where the bank is this high
constexpr double kDryArchLengthM = 34.0;  // if it is this long

// Stations.
constexpr double kTownReachM     = 330.0;  // a drawn town this near gets a station
constexpr double kHaltEveryM     = 3000.0;
constexpr double kPlatformSpareM = 6.0;   // the platform is this much longer than the train
constexpr double kStationDepthM  = 14.5;  // the level ground behind the edge of its platform
constexpr double kHaltDepthM     = 7.5;
// The ground behind the edge comes up to it under the slab: by a ramp, for a step there would be
// steep enough to be taken for bare rock (rockBare in shaders/include/rock.glsl), whose blocks
// stand out from it. On a coarse grid any step is a ramp.
constexpr double kRaisedFromM   = 1.9;
constexpr double kRaisedToM     = 4.3;
constexpr double kRaisedCoarseM = 3.3;

// Trains.
constexpr double kLineSpeedMS = 19.0;
constexpr double kSpinShare   = 0.14;  // of the floor's own speed: weights change by a third
constexpr double kSpeedUpMS2  = 0.75;
constexpr double kSlowDownMS2 = 0.65;
constexpr double kSideMS2     = 0.95;  // how hard a curve may push the passengers sideways
constexpr double kStationS    = 26.0;
constexpr double kHaltS       = 14.0;
constexpr double kHeadwayS    = 240.0;   // about how far apart the trains run
constexpr double kClockRoundS = 3600.0;  // the animation clock starts again after this

// A train's doors, while it stands: when they begin to open after it stops, how long they take, and
// how long before it goes they are shut again.
constexpr double kDoorsWaitS = 1.0;
constexpr double kDoorsMoveS = 1.8;
constexpr double kDoorsShutS = 1.6;

/// What the line knows about the land at each of its points while it is planned.
struct Sounding
{
    Vec2d  plan{0.0};
    double ground = 0.0;  // above the level of the floor at the band's middle, as all heights here
    double water  = 0.0;  // the surface, where it is wet
    bool   wet    = false;
    double curvature = 0.0;  // 1 / radius, positive to the left
    double low       = 0.0;  // the rail head may lie between these
    double high      = 0.0;
    double grade     = kMaxGrade;
};

std::size_t wrapped(std::ptrdiff_t i, std::size_t count)
{
    const auto n = static_cast<std::ptrdiff_t>(count);
    return static_cast<std::size_t>(((i % n) + n) % n);
}

// ---- The route ----------------------------------------------------------------------------------

/// The second derivatives of the cubic spline through `values` at knots `h` apart that runs back
/// into itself: the smoothest curve there is through the points, so the track's curves tighten and
/// ease off gradually, as they have to.
std::vector<double> splineBends(const std::vector<double>& steps, const std::vector<double>& h)
{
    const std::size_t   n = h.size();
    std::vector<double> bend(n, 0.0);
    // The system is dominated by its diagonal, so relaxing it settles quickly.
    for (int pass = 0; pass < 120; ++pass)
    {
        for (std::size_t i = 0; i < n; ++i)
        {
            const std::size_t before = wrapped(static_cast<std::ptrdiff_t>(i) - 1, n);
            const std::size_t after  = wrapped(static_cast<std::ptrdiff_t>(i) + 1, n);
            const double      right  = (6.0 * steps[i] / h[i]) - (6.0 * steps[before] / h[before]);
            bend[i]                  = (right - (h[before] * bend[before]) - (h[i] * bend[after])) /
                                       (2.0 * (h[before] + h[i]));
        }
    }
    return bend;
}

/// The route as points `kStepM` apart (a whole number of them) on the band's plan, y running on
/// past the band's end rather than wrapping. `lap` is how far it moves on in one turn: once round
/// the axis, or nowhere on a ring in a valley.
std::vector<Vec2d> drawRoute(const std::vector<PlanStop>& stops, const LandBand& band, Vec2d& lap)
{
    const std::size_t   n = stops.size();
    std::vector<Vec2d>  steps(n);
    std::vector<double> h(n);
    lap = Vec2d(0.0);
    for (std::size_t i = 0; i < n; ++i)
    {
        const PlanStop& a = stops[i];
        const PlanStop& b = stops[(i + 1) % n];
        steps[i]          = Vec2d(b.acrossM - a.acrossM, band.alongGap(a.alongM, b.alongM));
        h[i]              = std::max(std::pow(glm::length(steps[i]), 0.75), 1e-3);
        lap += steps[i];
    }
    std::vector<double> dx(n);
    std::vector<double> dy(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        dx[i] = steps[i].x;
        dy[i] = steps[i].y;
    }
    const std::vector<double> bendX = splineBends(dx, h);
    const std::vector<double> bendY = splineBends(dy, h);

    // Finely first, then at even steps along it.
    constexpr int       kFine = 160;
    std::vector<Vec2d>  fine;
    std::vector<double> reached;
    fine.reserve((n * kFine) + 1);
    Vec2d from(stops[0].acrossM, stops[0].alongM);
    for (std::size_t i = 0; i < n; ++i)
    {
        const std::size_t after = (i + 1) % n;
        for (int k = 0; k < kFine; ++k)
        {
            const double t   = h[i] * k / kFine;
            const auto   run = [&](double step, double b0, double b1) {
                const double slope = (step / h[i]) - (h[i] * ((2.0 * b0) + b1) / 6.0);
                return t * (slope + (t * ((0.5 * b0) + (t * (b1 - b0) / (6.0 * h[i])))));
            };
            fine.push_back(from + Vec2d(run(dx[i], bendX[i], bendX[after]),
                                        run(dy[i], bendY[i], bendY[after])));
        }
        from += steps[i];
    }
    fine.push_back(from);
    reached.reserve(fine.size());
    double length = 0.0;
    for (std::size_t i = 0; i < fine.size(); ++i)
    {
        length += i > 0 ? glm::distance(fine[i], fine[i - 1]) : 0.0;
        reached.push_back(length);
    }
    const auto count = static_cast<std::size_t>(std::max(16.0, std::round(length / kStepM)));
    std::vector<Vec2d> route;
    route.reserve(count);
    std::size_t at = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const double where = length * static_cast<double>(i) / static_cast<double>(count);
        while (at + 2 < fine.size() && reached[at + 1] < where)
        {
            ++at;
        }
        const double span = std::max(reached[at + 1] - reached[at], 1e-9);
        route.push_back(glm::mix(fine[at], fine[at + 1], (where - reached[at]) / span));
    }
    return route;
}

/// A point of the route, any number of turns on or back.
Vec2d routeAt(const std::vector<Vec2d>& route, const Vec2d& lap, std::ptrdiff_t i)
{
    const auto        n     = static_cast<std::ptrdiff_t>(route.size());
    const std::size_t index = wrapped(i, route.size());
    const auto        turns = static_cast<double>((i - static_cast<std::ptrdiff_t>(index)) / n);
    return route[index] + (lap * turns);
}

/// How sharply the route turns at a point (1 / radius, positive to the left as seen from above),
/// measured over a car's length.
double curvatureAt(const std::vector<Vec2d>& route, const Vec2d& lap, std::size_t i)
{
    constexpr std::ptrdiff_t kReach = 3;
    const auto               at     = static_cast<std::ptrdiff_t>(i);
    const Vec2d              a      = routeAt(route, lap, at - kReach);
    const Vec2d              b      = routeAt(route, lap, at);
    const Vec2d              c      = routeAt(route, lap, at + kReach);
    const Vec2d              ab     = b - a;
    const Vec2d              bc     = c - b;
    const double             area   = (ab.x * bc.y) - (ab.y * bc.x);
    const double             sides  = glm::length(ab) * glm::length(bc) * glm::length(c - a);
    // The plan's x is to the left of its y, so a turn from y toward x is one to the left.
    return sides > 1e-9 ? -2.0 * area / sides : 0.0;
}

/// Eases the route's tightest corners: each is cut a little, and what is either side of it with it,
/// which takes the line a few metres off the drawn point rather than leave a curve no train could
/// go round.
void easeCorners(std::vector<Vec2d>& route, const Vec2d& lap, double tightestM)
{
    const auto reach =
        static_cast<std::ptrdiff_t>(std::clamp(std::round(22.0 * tightestM / 120.0), 9.0, 22.0));
    const std::size_t n    = route.size();
    const auto        ease = [&](std::ptrdiff_t stride, const std::vector<double>& weight) {
        std::vector<Vec2d> next = route;
        for (std::size_t i = 0; i < n; ++i)
        {
            if (weight[i] > 0.0)
            {
                const auto  at = static_cast<std::ptrdiff_t>(i);
                const Vec2d middle =
                    (routeAt(route, lap, at - stride) + routeAt(route, lap, at + stride)) * 0.5;
                next[i] = glm::mix(route[i], middle, 0.5 * weight[i]);
            }
        }
        route = std::move(next);
    };
    for (int pass = 0; pass < 600; ++pass)
    {
        std::vector<double> weight(n, 0.0);
        bool                tight = false;
        for (std::size_t i = 0; i < n; ++i)
        {
            if (std::abs(curvatureAt(route, lap, i)) < 1.0 / tightestM)
            {
                continue;
            }
            tight = true;
            for (std::ptrdiff_t k = -reach; k <= reach; ++k)
            {
                double& w = weight[wrapped(static_cast<std::ptrdiff_t>(i) + k, n)];
                w         = std::max(w, 0.5 + (0.5 * std::cos(kPi * static_cast<double>(k) /
                                                              static_cast<double>(reach + 1))));
            }
        }
        if (!tight)
        {
            break;
        }
        for (const std::ptrdiff_t stride : {4, 2, 1})
        {
            ease(stride, weight);
        }
    }
}

// ---- The alignment ------------------------------------------------------------------------------

/// A stretch of the line by its samples, running on past the end when it crosses the lap's start.
struct Stretch
{
    std::ptrdiff_t from = 0;
    std::ptrdiff_t to   = 0;  // inclusive

    [[nodiscard]] double lengthM(double step) const
    {
        return static_cast<double>(to - from) * step;
    }
};

/// The stretches where `is` holds, those nearer together than `joinM` run into one.
template <typename Predicate>
std::vector<Stretch> stretchesOf(const std::vector<Sounding>& soundings, double step, double joinM,
                                 Predicate is)
{
    const auto n = static_cast<std::ptrdiff_t>(soundings.size());
    // Start somewhere it does not hold, so no stretch is cut in two by the lap's start.
    std::ptrdiff_t start = 0;
    while (start < n && is(soundings[static_cast<std::size_t>(start)]))
    {
        ++start;
    }
    std::vector<Stretch> found;
    if (start == n)
    {
        return found;
    }
    for (std::ptrdiff_t k = 0; k < n; ++k)
    {
        const std::ptrdiff_t i = start + k;
        if (!is(soundings[wrapped(i, soundings.size())]))
        {
            continue;
        }
        if (!found.empty() && static_cast<double>(i - found.back().to) * step <= joinM)
        {
            found.back().to = i;
        }
        else
        {
            found.push_back({.from = i, .to = i});
        }
    }
    return found;
}

/// Raises (or with `sign` -1 lowers) heights round the line until nothing is steeper than the
/// grades allow: the lowest surface over them that a train could climb.
void coverAtGrades(std::vector<double>& height, const std::vector<Sounding>& soundings, double step,
                   double sign)
{
    const std::size_t n = height.size();
    for (int lap = 0; lap < 2; ++lap)
    {
        for (std::size_t k = 0; k < n; ++k)
        {
            const std::size_t before = (k + n - 1) % n;
            const double      rise   = 0.5 * (soundings[before].grade + soundings[k].grade) * step;
            height[k] = sign * std::max(sign * height[k], (sign * height[before]) - rise);
        }
        for (std::size_t k = n; k-- > 0;)
        {
            const std::size_t after = (k + 1) % n;
            const double      rise  = 0.5 * (soundings[after].grade + soundings[k].grade) * step;
            height[k] = sign * std::max(sign * height[k], (sign * height[after]) - rise);
        }
    }
}

void smoothRound(std::vector<double>& values, int passes)
{
    const std::size_t   n = values.size();
    std::vector<double> next(n);
    for (int pass = 0; pass < passes; ++pass)
    {
        for (std::size_t i = 0; i < n; ++i)
        {
            next[i] = (0.5 * values[i]) + (0.25 * (values[(i + n - 1) % n] + values[(i + 1) % n]));
        }
        values.swap(next);
    }
}

/// The rail head's height all the way round: the lie of the land, with its bumps ironed out and
/// nowhere steeper than the grades allow, kept to what has to be cleared and rounded into vertical
/// curves.
std::vector<double> alignment(const std::vector<Sounding>& soundings, double step)
{
    std::vector<double> land;
    std::vector<double> low;
    std::vector<double> high;
    for (const Sounding& s : soundings)
    {
        land.push_back(std::max(s.ground, s.wet ? s.water : s.ground) + kFormationDropM);
        low.push_back(s.low);
        high.push_back(s.high);
    }
    smoothRound(land, kIronPasses);
    std::vector<double> over  = land;
    std::vector<double> under = land;
    coverAtGrades(over, soundings, step, 1.0);
    coverAtGrades(under, soundings, step, -1.0);
    coverAtGrades(low, soundings, step, 1.0);
    coverAtGrades(high, soundings, step, -1.0);
    std::vector<double> height(soundings.size());
    for (std::size_t i = 0; i < height.size(); ++i)
    {
        // What has to be cleared comes before what may be cut.
        height[i] = std::max(std::min(0.5 * (over[i] + under[i]), high[i]), low[i]);
    }
    smoothRound(height, kRoundPasses);
    return height;
}

std::vector<Sounding> soundRoute(const HabitatGeometry& geometry, const TerrainGrid& grid,
                                 const LandBand& band, const std::vector<Vec2d>& route,
                                 const Vec2d& lap)
{
    std::vector<Sounding> soundings(route.size());
    for (std::size_t i = 0; i < route.size(); ++i)
    {
        Sounding&         s    = soundings[i];
        const SurfaceSpot spot = band.toSurface(route[i]);
        s.plan                 = route[i];
        s.ground    = grid.groundHeight(spot.z, spot.theta) + geometry.floorRiseAt(spot.z);
        s.wet       = geometry.waterDepth(spot.z, spot.theta) > 0.0;
        s.water     = kWaterLevelM;
        s.curvature = curvatureAt(route, lap, i);
        s.low       = s.ground + kFormationDropM - kMaxCutM;
        s.high      = s.ground + kFormationDropM + kMaxBankM;
    }
    return soundings;
}

/// How high the rail head stands above the water on arches this far from pier to pier.
double viaductRiseM(double pitch)
{
    return kSpringingM + (0.5 * (pitch - kArchPierM)) + kArchCrownDropM;
}

/// The bridges over water, as stretches of samples with what each is to be.
struct PlannedBridge
{
    Stretch    stretch;
    RailBridge bridge;
};

std::vector<PlannedBridge> bridgeWater(std::vector<Sounding>& soundings, double step)
{
    std::vector<PlannedBridge> bridges;
    for (Stretch water :
         stretchesOf(soundings, step, 26.0, [](const Sounding& s) { return s.wet; }))
    {
        double level = -1e9;
        for (std::ptrdiff_t i = water.from; i <= water.to; ++i)
        {
            const Sounding& s = soundings[wrapped(i, soundings.size())];
            level             = s.wet ? std::max(level, s.water) : level;
        }
        const bool arches = water.lengthM(step) > kViaductFromM;
        const auto back =
            static_cast<std::ptrdiff_t>(std::ceil((arches ? kViaductBankM : kGirderBankM) / step));
        water.from -= back;
        water.to += back;
        const double  length = water.lengthM(step);
        PlannedBridge planned{.stretch = water, .bridge = {.wet = true, .waterM = level}};
        double        rail = level + kGirderClearM + kGirderDropM;
        if (arches)
        {
            planned.bridge.spans = std::max(3, static_cast<int>(std::round(length / kArchPitchM)));
            rail                 = level + viaductRiseM(length / planned.bridge.spans);
        }
        else
        {
            planned.bridge.kind  = BridgeKind::GIRDER;
            planned.bridge.spans = std::max(1, static_cast<int>(std::ceil(length / kGirderSpanM)));
        }
        // Level over the arches; a girder may be crossed higher, if the land is.
        for (std::ptrdiff_t i = water.from - 1; i <= water.to + 1; ++i)
        {
            Sounding& s = soundings[wrapped(i, soundings.size())];
            s.low       = rail;
            s.high      = arches ? rail : std::max(rail, s.ground + kFormationDropM);
        }
        bridges.push_back(planned);
    }
    return bridges;
}

/// Arches where the finished line stands too high over dry ground to be banked up to.
void bridgeHollows(std::vector<PlannedBridge>& bridges, const std::vector<Sounding>& soundings,
                   const std::vector<double>& height, double step)
{
    const std::size_t   n = soundings.size();
    std::vector<double> bank(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        bank[i] = height[i] - kFormationDropM - soundings[i].ground;
    }
    for (const PlannedBridge& planned : bridges)
    {
        for (std::ptrdiff_t i = planned.stretch.from; i <= planned.stretch.to; ++i)
        {
            bank[wrapped(i, n)] = 0.0;  // taken care of
        }
    }
    for (std::size_t i = 0; i < n; ++i)
    {
        if (bank[i] < kDryArchFromM)
        {
            continue;
        }
        const auto     middle = static_cast<std::ptrdiff_t>(i);
        std::ptrdiff_t from   = middle;
        std::ptrdiff_t to     = middle;
        while (middle - from < static_cast<std::ptrdiff_t>(n) / 2 &&
               bank[wrapped(from - 1, n)] > kDryArchEndM)
        {
            --from;
        }
        while (to - middle < static_cast<std::ptrdiff_t>(n) / 2 &&
               bank[wrapped(to + 1, n)] > kDryArchEndM)
        {
            ++to;
        }
        const Stretch stretch{.from = from, .to = to};
        if (stretch.lengthM(step) >= kDryArchLengthM)
        {
            bridges.push_back({.stretch = stretch,
                               .bridge  = {.spans = static_cast<int>(
                                               std::round(stretch.lengthM(step) / kArchPitchM))}});
        }
        for (std::ptrdiff_t k = from; k <= to; ++k)
        {
            bank[wrapped(k, n)] = 0.0;
        }
    }
}

// ---- Following the land -------------------------------------------------------------------------

/// The stations a surveyor stops at, every `stride` samples of a route, and how far to the side of
/// it they may go at the most.
struct Stations
{
    std::size_t stride = 1;
    std::size_t count  = 0;
    double      mostM  = 0.0;
};

/// How far each station may move (followLand).
std::vector<double> leashes(const std::vector<Vec2d>& route, const std::vector<Sounding>& soundings,
                            const LandBand& band, const std::vector<PlanStop>& drawn,
                            const Stations& stations)
{
    constexpr double    step = kStepM;
    const std::size_t   n    = route.size();
    std::vector<double> leash(stations.count, 0.0);
    for (std::size_t j = 0; j < stations.count; ++j)
    {
        const Vec2d& p    = route[j * stations.stride];
        double       away = 1e9;
        for (const PlanStop& stop : drawn)
        {
            away = std::min(away, std::hypot(p.x - stop.acrossM, band.alongGap(stop.alongM, p.y)));
        }
        leash[j] = std::min(stations.mostM, 0.30 * away);
    }
    for (const Stretch& water :
         stretchesOf(soundings, step, 26.0, [](const Sounding& s) { return s.wet; }))
    {
        if (water.lengthM(step) <= kViaductFromM)
        {
            continue;
        }
        for (std::size_t j = 0; j < stations.count; ++j)
        {
            const auto   at     = static_cast<std::ptrdiff_t>(j * stations.stride);
            const auto   middle = (water.from + water.to) / 2;
            const double off =
                std::abs(std::remainder(static_cast<double>(at - middle), static_cast<double>(n))) *
                step;
            leash[j] =
                std::min(leash[j], 0.3 * std::max(0.0, off - (0.5 * water.lengthM(step)) - 30.0));
        }
    }
    leash[0] = 0.0;
    return leash;
}

/// Moves the route sideways to where the land lies at the height the line wants, as a surveyor
/// would: round the end of a spur and up the side of a hollow rather than through them. It keeps to
/// the drawn points and strays farther the farther it is from one, and it crosses the lakes where
/// it was drawn to.
void followLand(std::vector<Vec2d>& route, const Vec2d& lap, const HabitatGeometry& geometry,
                const TerrainGrid& grid, const LandBand& band, const std::vector<PlanStop>& drawn)
{
    constexpr int     kStride  = 5;    // samples from one station to the next
    constexpr int     kOffsets = 23;   // to each side
    constexpr double  kOffsetM = 4.0;  // from one to the next
    constexpr int     kAcross  = (2 * kOffsets) + 1;
    const std::size_t n        = route.size();
    const std::size_t count    = n / kStride;
    const double      step     = kStepM;

    std::vector<Sounding>     soundings = soundRoute(geometry, grid, band, route, lap);
    const std::vector<double> leash =
        leashes(route, soundings, band, drawn,
                {.stride = kStride, .count = count, .mostM = kOffsets * kOffsetM});

    std::ignore                    = bridgeWater(soundings, step);
    const std::vector<double> rail = alignment(soundings, step);
    const auto                out  = [&](std::size_t j) {
        const auto  at = static_cast<std::ptrdiff_t>(j * kStride);
        const Vec2d ahead =
            glm::normalize(routeAt(route, lap, at + 2) - routeAt(route, lap, at - 2));
        return Vec2d(ahead.y, -ahead.x);
    };
    // The cheapest way through the stations, each at one of the offsets.
    constexpr double              kFar = 1e18;
    std::vector<double>           cost(kAcross, kFar);
    std::vector<std::vector<int>> from(count, std::vector<int>(kAcross, kOffsets));
    cost[kOffsets] = 0.0;
    for (std::size_t j = 1; j < count; ++j)
    {
        std::vector<double> next(kAcross, kFar);
        const Vec2d         side = out(j);
        for (int k = 0; k < kAcross; ++k)
        {
            const double offset = (k - kOffsets) * kOffsetM;
            if (std::abs(offset) > leash[j] + 1e-9)
            {
                continue;
            }
            const Vec2d       p     = route[j * kStride] + (side * offset);
            const SurfaceSpot spot  = band.toSurface(p);
            const double      above = rail[j * kStride] - kFormationDropM -
                                      grid.groundHeight(spot.z, spot.theta) -
                                      geometry.floorRiseAt(spot.z);
            const bool        wet   = geometry.waterDepth(spot.z, spot.theta) > 0.0;
            const double      here =
                std::min(above * above, 400.0) + (wet ? 120.0 : 0.0) + (0.002 * offset * offset);
            for (int back = std::max(0, k - 2); back <= std::min(kAcross - 1, k + 2); ++back)
            {
                const double swing = (k - back) * kOffsetM;
                const double total =
                    cost[static_cast<std::size_t>(back)] + here + (0.55 * swing * swing);
                if (total < next[static_cast<std::size_t>(k)])
                {
                    next[static_cast<std::size_t>(k)]    = total;
                    from[j][static_cast<std::size_t>(k)] = back;
                }
            }
        }
        cost = std::move(next);
    }
    // Back through them, ending near where it began.
    int best = kOffsets;
    for (int k = 0; k < kAcross; ++k)
    {
        const auto   at      = static_cast<std::size_t>(k);
        const double swing   = (k - kOffsets) * kOffsetM;
        const double total   = cost[at] + (0.55 * swing * swing);
        const auto   chosen  = static_cast<std::size_t>(best);
        const double current = (best - kOffsets) * kOffsetM;
        best                 = total < cost[chosen] + (0.55 * current * current) ? k : best;
    }
    std::vector<double> offsets(n, 0.0);
    std::vector<double> stations(count, 0.0);
    for (std::size_t j = count; j-- > 1;)
    {
        stations[j] = (best - kOffsets) * kOffsetM;
        best        = from[j][static_cast<std::size_t>(best)];
    }
    for (std::size_t i = 0; i < n; ++i)
    {
        const std::size_t j = std::min(i / kStride, count - 1);
        const double      t = static_cast<double>(i - (j * kStride)) / kStride;
        offsets[i]          = std::lerp(stations[j], stations[(j + 1) % count], std::min(t, 1.0));
    }
    smoothRound(offsets, 200);
    std::vector<Vec2d> moved = route;
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto  at = static_cast<std::ptrdiff_t>(i);
        const Vec2d ahead =
            glm::normalize(routeAt(route, lap, at + 2) - routeAt(route, lap, at - 2));
        moved[i] += Vec2d(ahead.y, -ahead.x) * offsets[i];
    }
    route = std::move(moved);
}

/// The same line with its points evenly spaced again.
void respace(std::vector<Vec2d>& route, const Vec2d& lap)
{
    const std::size_t   n = route.size();
    std::vector<double> reached{0.0};
    for (std::size_t i = 0; i < n; ++i)
    {
        reached.push_back(
            reached.back() +
            glm::distance(route[i], routeAt(route, lap, static_cast<std::ptrdiff_t>(i) + 1)));
    }
    const double length = reached.back();
    const auto   count  = static_cast<std::size_t>(std::max(16.0, std::round(length / kStepM)));
    std::vector<Vec2d> even;
    even.reserve(count);
    std::size_t at = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const double where = length * static_cast<double>(i) / static_cast<double>(count);
        while (at + 1 < n && reached[at + 1] < where)
        {
            ++at;
        }
        const double t = (where - reached[at]) / std::max(reached[at + 1] - reached[at], 1e-9);
        even.push_back(
            glm::mix(route[at], routeAt(route, lap, static_cast<std::ptrdiff_t>(at) + 1), t));
    }
    route = std::move(even);
}

// ---- Stations -----------------------------------------------------------------------------------

/// Whether a platform with its middle at sample `i` would lie clear of water and bridges, and how
/// bent it would be (its tightest curvature); nothing if it cannot stand there.
std::optional<double> platformBend(const std::vector<Sounding>&      soundings,
                                   const std::vector<PlannedBridge>& bridges, std::ptrdiff_t i,
                                   std::ptrdiff_t half)
{
    double bend = 0.0;
    for (std::ptrdiff_t k = i - half; k <= i + half; ++k)
    {
        const Sounding& s = soundings[wrapped(k, soundings.size())];
        if (s.wet)
        {
            return std::nullopt;
        }
        bend = std::max(bend, std::abs(s.curvature));
    }
    const auto n = static_cast<std::ptrdiff_t>(soundings.size());
    for (const PlannedBridge& planned : bridges)
    {
        for (const std::ptrdiff_t turn : {-n, std::ptrdiff_t{0}, n})
        {
            if (i + half + turn >= planned.stretch.from - 2 &&
                i - half + turn <= planned.stretch.to + 2)
            {
                return std::nullopt;
            }
        }
    }
    return bend;
}

/// The best place for a platform within `reach` samples of `wanted`: near it, and not too bent.
std::optional<std::ptrdiff_t> placePlatform(const std::vector<Sounding>&      soundings,
                                            const std::vector<PlannedBridge>& bridges,
                                            std::ptrdiff_t wanted, std::ptrdiff_t reach,
                                            std::ptrdiff_t half)
{
    std::optional<std::ptrdiff_t> best;
    double                        bestCost = 1e9;
    for (std::ptrdiff_t k = -reach; k <= reach; ++k)
    {
        const std::optional<double> bend = platformBend(soundings, bridges, wanted + k, half);
        const double                cost =
            bend ? (400.0 * *bend) + (0.02 * std::abs(static_cast<double>(k))) : 1e9;
        if (cost < bestCost)
        {
            bestCost = cost;
            best     = wanted + k;
        }
    }
    return best;
}

/// A platform, by the sample its middle is at.
struct PlannedPlatform
{
    std::ptrdiff_t at = 0;
    RailPlatform   platform;
};

/// Which way is left of the route at one of its samples, on the plan (whose x is left of its y).
Vec2d leftAt(const std::vector<Sounding>& soundings, std::ptrdiff_t i)
{
    const Vec2d ahead = soundings[wrapped(i + 1, soundings.size())].plan -
                        soundings[wrapped(i - 1, soundings.size())].plan;
    return {ahead.y, -ahead.x};
}

/// The towns' stations: each where the line passes nearest the town, on the town's side.
std::vector<PlannedPlatform> planStations(const HabitatSpec& spec, const LandBand& band,
                                          const std::vector<Sounding>&      soundings,
                                          const std::vector<PlannedBridge>& bridges, double lengthM,
                                          double step)
{
    const auto n     = static_cast<std::ptrdiff_t>(soundings.size());
    const auto half  = static_cast<std::ptrdiff_t>(std::ceil(0.5 * lengthM / step));
    const auto reach = static_cast<std::ptrdiff_t>(110.0 / step);
    std::vector<PlannedPlatform> platforms;
    for (const TownSite& town : spec.settlements.towns)
    {
        if (town.band != band.index)
        {
            continue;
        }
        std::ptrdiff_t nearest = 0;
        double         away    = 1e9;
        const auto     toTown  = [&](std::ptrdiff_t i) {
            const Vec2d& p = soundings[wrapped(i, soundings.size())].plan;
            return Vec2d(town.acrossM - p.x, band.alongGap(p.y, town.alongM));
        };
        for (std::ptrdiff_t i = 0; i < n; ++i)
        {
            if (const double d = glm::length(toTown(i)); d < away)
            {
                away    = d;
                nearest = i;
            }
        }
        if (away > kTownReachM)
        {
            continue;
        }
        if (const auto at = placePlatform(soundings, bridges, nearest, reach, half))
        {
            const bool left = glm::dot(toTown(*at), leftAt(soundings, *at)) >= 0.0;
            platforms.push_back(
                {.at       = static_cast<std::ptrdiff_t>(wrapped(*at, soundings.size())),
                 .platform = {
                     .lengthM = lengthM, .side = left ? 1.0 : -1.0, .building = true, .name = {}}});
        }
    }
    std::ranges::sort(platforms, {}, &PlannedPlatform::at);
    return platforms;
}

/// A line's platforms: the towns' stations, and halts out in the country where those are far apart.
std::vector<PlannedPlatform> planPlatforms(const HabitatSpec& spec, const RailwaySpec& railway,
                                           const LandBand&                   band,
                                           const std::vector<Sounding>&      soundings,
                                           const std::vector<PlannedBridge>& bridges, double step)
{
    const auto   n       = static_cast<std::ptrdiff_t>(soundings.size());
    const double lengthM = (railway.carsPerTrain * kCarPitchM) + kPlatformSpareM;
    const auto   half    = static_cast<std::ptrdiff_t>(std::ceil(0.5 * lengthM / step));
    const auto   reach   = static_cast<std::ptrdiff_t>(260.0 / step);

    const std::vector<PlannedPlatform> stations =
        planStations(spec, band, soundings, bridges, lengthM, step);
    std::vector<PlannedPlatform> platforms = stations;
    const std::size_t            gaps      = std::max<std::size_t>(stations.size(), 1);
    const int                    first     = stations.empty() ? 0 : 1;  // the station has the end
    for (std::size_t g = 0; g < gaps; ++g)
    {
        const std::ptrdiff_t from = stations.empty() ? 0 : stations[g].at;
        std::ptrdiff_t       gap  = n;
        if (stations.size() > 1)
        {
            gap = (stations[(g + 1) % stations.size()].at - from + n) % n;
        }
        const int halts = static_cast<int>(static_cast<double>(gap) * step / kHaltEveryM);
        for (int k = first; k < halts + first; ++k)
        {
            const std::ptrdiff_t wanted = from + (gap * k / (halts + first));
            if (const auto at = placePlatform(soundings, bridges, wanted, reach, half))
            {
                platforms.push_back(
                    {.at       = static_cast<std::ptrdiff_t>(wrapped(*at, soundings.size())),
                     .platform = {.lengthM  = lengthM,
                                  .side     = k % 2 == 0 ? 1.0 : -1.0,
                                  .building = false,
                                  .name     = {}}});
            }
        }
    }
    std::ranges::sort(platforms, {}, &PlannedPlatform::at);
    return platforms;
}

// ---- Finding the track from a place on the land
// --------------------------------------------------

/// The nearest of the track's segments to a point on the plan.
struct NearSegment
{
    double      distance = 1e9;
    std::size_t index    = 0;    // of the point it starts at
    double      t        = 0.0;  // along it
    double      side     = 1.0;  // +1 when the point is to its left
};

std::size_t cellOf(const TramLine& line, double y)
{
    const double length = line.band.alongLengthM();
    double       into   = std::fmod(y - line.band.alongMinM, length);
    into                = into < 0.0 ? into + length : into;
    return std::min(static_cast<std::size_t>(into / line.cellM), line.cells.size() - 1);
}

/// `wantBanked`: only segments that lie on the ground.
NearSegment nearestSegment(const TramLine& line, const Vec2d& p, double withinM, bool wantBanked)
{
    NearSegment best;
    const auto  reach  = static_cast<std::ptrdiff_t>(std::ceil(withinM / line.cellM)) + 1;
    const auto  middle = static_cast<std::ptrdiff_t>(cellOf(line, p.y));
    for (std::ptrdiff_t c = middle - reach; c <= middle + reach; ++c)
    {
        for (const std::uint32_t index : line.cells[wrapped(c, line.cells.size())])
        {
            const TrackPoint& a = line.track[index];
            const TrackPoint& b = line.track[index + 1];
            if (wantBanked && (a.carried || b.carried))
            {
                continue;
            }
            const Vec2d  ab = b.plan - a.plan;
            const Vec2d  ap(p.x - a.plan.x, line.band.alongGap(a.plan.y, p.y));
            const double t =
                std::clamp(glm::dot(ap, ab) / std::max(glm::dot(ab, ab), 1e-9), 0.0, 1.0);
            const double d = glm::length(ap - (ab * t));
            if (d < best.distance)
            {
                best = {.distance = d,
                        .index    = index,
                        .t        = t,
                        .side     = (ab.y * ap.x) - (ab.x * ap.y) >= 0.0 ? 1.0 : -1.0};
            }
        }
    }
    return best;
}

/// The level ground beside the track at a point along the line, on one side of it: how wide it is,
/// and how far it is raised behind a platform's edge, so that one walks off it on the level.
struct Shelf
{
    double widthM = kFormationHalfM;
    double raiseM = 0.0;
};

Shelf shelfAt(const TramLine& line, double alongM, double side)
{
    Shelf shelf;
    for (const RailPlatform& platform : line.platforms)
    {
        if (platform.side * side < 0.0)
        {
            continue;
        }
        const double away  = std::abs(std::remainder(alongM - platform.alongM, line.lengthM));
        const double there = 1.0 - glm::smoothstep((0.5 * platform.lengthM) + 1.0,
                                                   (0.5 * platform.lengthM) + 16.0, away);
        const double depth = platform.building ? kStationDepthM : kHaltDepthM;
        shelf.widthM       = std::max(shelf.widthM, std::lerp(kFormationHalfM, depth, there));
        shelf.raiseM = std::max(shelf.raiseM, there * (kFormationDropM + kPlatformRiseM - 0.06));
    }
    return shelf;
}

}  // namespace

double railwayDistance(const TramLine& line, double z, double theta, double reachM)
{
    if (line.cells.empty())
    {
        return NearSegment{}.distance;
    }
    return nearestSegment(line, line.band.toPlan(z, theta), reachM, false).distance;
}

double railbedDistance(const TramLine& line, double z, double theta, double bedM, double reachM)
{
    constexpr double kFarM    = kPlatformEdgeM + kPlatformWidthM;
    constexpr double kStretch = 1.5;  // a true metre is never more of the plan's than this
    // Half the margin grass has at a track: what roots are left under the slab are too low to show,
    // and there is no bare strip beside it.
    constexpr double kRootsUnderSlabM = 0.5 * kRootsUnderBedM;
    if (line.cells.empty())
    {
        return NearSegment{}.distance;
    }
    const double      withinM = kStretch * (reachM + std::max(kFarM, bedM));
    const NearSegment on      = nearestSegment(line, line.band.toPlan(z, theta), withinM, false);
    if (on.distance > withinM)
    {
        return on.distance;
    }
    const TrackPoint& a      = line.track[on.index];
    const TrackPoint& b      = line.track[on.index + 1];
    const Vec3d       middle = glm::mix(a.position, b.position, on.t);
    const double      radius = std::hypot(middle.x, middle.y);
    const Vec3d       up     = HabitatGeometry::localUp(middle);
    const Vec3d       way   = Vec3d(radius * std::cos(theta), radius * std::sin(theta), z) - middle;
    const double      outM  = glm::length(way - (up * glm::dot(way, up)));
    const double      along = a.alongM + (on.t * std::remainder(b.alongM - a.alongM, line.lengthM));

    double nearest = outM - bedM;
    for (const RailPlatform& platform : line.platforms)
    {
        if (platform.side * on.side < 0.0)
        {
            continue;
        }
        const double beyond = std::abs(std::remainder(along - platform.alongM, line.lengthM)) -
                              (0.5 * platform.lengthM) - kRootsUnderSlabM;
        const double behind = outM - kFarM - kRootsUnderSlabM;
        nearest = std::min(nearest, beyond > 0.0 && behind > 0.0 ? std::hypot(beyond, behind)
                                                                 : std::max(beyond, behind));
    }
    return nearest;
}

namespace
{

/// How far along the line the place is where the file says a train passes: where the route first
/// gets as far along the band as that, or nearest the point if it gives one.
double showsAt(const TramLine& line, const RailwaySpec& railway)
{
    const LandBand& band = line.band;
    double          best = 1.0e9;
    double          at   = 0.0;
    for (std::size_t i = 0; i + 1 < line.track.size(); ++i)
    {
        const double from = band.alongGap(railway.showAlongM, line.track[i].plan.y);
        const double on   = band.alongGap(railway.showAlongM, line.track[i + 1].plan.y);
        if (railway.showAcrossM)
        {
            const double off = std::hypot(line.track[i].plan.x - *railway.showAcrossM, from);
            if (off < best)
            {
                best = off;
                at   = line.track[i].alongM;
            }
        }
        else if (from <= 0.0 && on > 0.0 && on - from < 100.0)
        {
            return std::lerp(line.track[i].alongM, line.track[i + 1].alongM, -from / (on - from));
        }
    }
    return at;
}

}  // namespace

TramLine planRailway(const HabitatGeometry& geometry, const TerrainGrid& grid, const LandBand& band,
                     const RailwaySpec& railway)
{
    const HabitatSpec& spec = geometry.spec();
    TramLine           line;
    line.kind         = LineKind::LOOP;
    line.valley       = band.index;
    line.radiusM      = band.radiusM;
    line.drawn        = true;
    line.band         = band;
    line.carsPerTrain = railway.carsPerTrain;
    // Running round the axis with the spin or against it makes everyone aboard heavier or lighter;
    // in a small habitat it is that, and not the track, that sets the pace.
    line.lineSpeedMS = band.axis == BandAxis::AROUND
                           ? std::min(kLineSpeedMS, kSpinShare * geometry.omega() * band.radiusM)
                           : kLineSpeedMS;
    line.topSpeed    = line.lineSpeedMS;
    if (railway.route.size() < 3)
    {
        return line;
    }
    Vec2d              lap(0.0);
    std::vector<Vec2d> route = drawRoute(railway.route, band, lap);
    easeCorners(route, lap, railway.tightestCurveM);
    respace(route, lap);
    for (int pass = 0; pass < 3; ++pass)
    {
        followLand(route, lap, geometry, grid, band, railway.route);
        easeCorners(route, lap, railway.tightestCurveM);
        respace(route, lap);
    }
    const std::size_t n      = route.size();
    double            length = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        length += glm::distance(route[i], routeAt(route, lap, static_cast<std::ptrdiff_t>(i) + 1));
    }
    const double                       step      = length / static_cast<double>(n);
    std::vector<Sounding>              soundings = soundRoute(geometry, grid, band, route, lap);
    std::vector<PlannedBridge>         bridges   = bridgeWater(soundings, step);
    const std::vector<PlannedPlatform> platforms =
        planPlatforms(spec, railway, band, soundings, bridges, step);
    for (const PlannedPlatform& planned : platforms)
    {
        const auto half =
            static_cast<std::ptrdiff_t>(std::ceil(0.5 * planned.platform.lengthM / step)) + 2;
        for (std::ptrdiff_t i = planned.at - half; i <= planned.at + half; ++i)
        {
            soundings[wrapped(i, n)].grade = kPlatformGrade;
        }
    }
    const std::vector<double> height = alignment(soundings, step);
    bridgeHollows(bridges, soundings, height, step);

    // The points it is built from, and the lap closed.
    std::vector<bool> carried(n, false);
    for (const PlannedBridge& planned : bridges)
    {
        for (std::ptrdiff_t i = planned.stretch.from; i <= planned.stretch.to; ++i)
        {
            carried[wrapped(i, n)] = true;
        }
    }
    line.track.reserve(n + 1);
    double along = 0.0;
    for (std::size_t i = 0; i <= n; ++i)
    {
        const std::size_t k    = i % n;
        const Vec2d       plan = routeAt(route, lap, static_cast<std::ptrdiff_t>(i));
        const SurfaceSpot spot = band.toSurface(plan);
        const double      r    = band.radiusM - height[k];
        const Vec3d       at(r * std::cos(spot.theta), r * std::sin(spot.theta), spot.z);
        along += i > 0 ? glm::distance(at, line.track.back().position) : 0.0;
        line.track.push_back({.position     = i < n ? at : line.track.front().position,
                              .alongM       = along,
                              .railHeightM  = height[k],
                              .aboveGroundM = height[k] - kFormationDropM - soundings[k].ground,
                              .carried      = carried[k],
                              .planM        = step * static_cast<double>(i),
                              .plan         = plan});
    }
    line.lengthM    = along;
    line.passesAtS  = railway.trainPassesAtS;
    line.showAlongM = showsAt(line, railway);
    line.theta      = HabitatGeometry::angleOf(line.track.front().position);
    line.z          = line.track.front().position.z;

    const auto alongOf = [&](std::ptrdiff_t i) { return line.track[wrapped(i, n)].alongM; };
    for (const PlannedBridge& planned : bridges)
    {
        RailBridge bridge = planned.bridge;
        bridge.fromM      = alongOf(planned.stretch.from);
        bridge.toM        = alongOf(planned.stretch.to);
        bridge.toM += bridge.toM < bridge.fromM ? line.lengthM : 0.0;
        line.bridges.push_back(bridge);
    }
    std::ranges::sort(line.bridges, {}, &RailBridge::fromM);
    for (const PlannedPlatform& planned : platforms)
    {
        line.platforms.push_back(planned.platform);
        line.platforms.back().alongM = alongOf(planned.at);
    }

    line.cells.resize(
        static_cast<std::size_t>(std::max(1.0, std::floor(band.alongLengthM() / line.cellM))));
    line.cellM = band.alongLengthM() / static_cast<double>(line.cells.size());
    for (std::uint32_t i = 0; i < n; ++i)
    {
        const std::size_t from = cellOf(line, line.track[i].plan.y);
        const std::size_t to   = cellOf(line, line.track[i + 1].plan.y);
        line.cells[from].push_back(i);
        if (to != from)
        {
            line.cells[to].push_back(i);
        }
    }
    return line;
}

// ---- Earthworks ---------------------------------------------------------------------------------

namespace
{

/// The ground beside the track once it has been cut or banked, `run` metres out from the edge of
/// the level strip: the bank's or the cutting's slope until it meets the land as it was.
double earthwork(double natural, double formation, double run)
{
    const double out  = std::max(run, 0.0);
    const double soil = std::min(out, kRockFromM) / kCutSlope;
    const double rock = std::max(out - kRockFromM, 0.0) / kRockSlope;
    return std::clamp(natural, formation - (out / kBankSlope), formation + soil + rock);
}

/// Where a river runs too close under the line for a bank to lie at its own slope, the line was
/// laid on a shelf blasted from the rock the river had already cut into: the ground falls to the
/// water as a crag instead. Its foot stands in the shallows, stepping out into the river as
/// buttresses and drawing back as gullies between them.
class RiverCrag
{
public:
    explicit RiverCrag(std::uint64_t seed) : noise_(seed) { }

    /// The crag's height, `run` metres out from the level strip at a place `shore` metres from the
    /// water's edge (negative in the water), or nothing where a bank has room enough. at: the place
    /// on the band's plan, in metres.
    [[nodiscard]] std::optional<double> heightAt(double formation, double run, double shore,
                                                 const Vec2d& at) const
    {
        const double drop = formation - kWaterLevelM;
        const double bank = kBankSlope * drop;
        const double room = run + shore;  // from the level strip to the water's edge
        if (drop < kLeastDropM || room > bank)
        {
            return std::nullopt;
        }
        const double broad = noise_.sample(Vec3d(at / kButtressM, 0.0));
        const double small = noise_.sample(Vec3d(at / kKnobM, 7.3));
        const double foot =
            std::max(room + kFootM, 1.2 * drop / kSteepest) + (0.9 * broad) + (0.45 * small);
        // 0 where a bank would do, 1 where the rock is needed: the one runs over into the other.
        const double tight = 1.0 - glm::smoothstep(0.62, 1.0, room / bank);
        const double reach = std::lerp(bank, std::max(foot, drop / kSteepest), tight);
        const double out   = std::max(run, 0.0) / reach;
        if (out >= 1.0)
        {
            return kWaterLevelM - ((out - 1.0) * reach * kFootSlope);
        }
        // Steepest half way down; rounded off at the brow, and easing out onto fallen stone.
        const double fall = out - (0.42 * tight * std::sin(2.0 * kPi * out) / (2.0 * kPi));
        return formation - (drop * fall);
    }

private:
    static constexpr double kLeastDropM = 1.2;  // lower than this, a bank's foot just gets wet
    static constexpr double kFootM      = 0.4;  // how far the foot stands out in the water
    static constexpr double kSteepest   = 2.6;  // metres down for each metre out, at the most
    static constexpr double kFootSlope  = 0.9;  // metres down for each metre out, under water
    static constexpr double kButtressM  = 6.5;
    static constexpr double kKnobM      = 2.6;

    SimplexNoise noise_;
};

/// The distance to the nearest water's edge at a place on the grid (m), from its own shore map.
double shoreAt(const TerrainGrid& grid, const Vec2d& cell)
{
    // The map has a quarter of the points, each in the middle of four.
    const double x  = (0.5 * (cell.x + 0.5)) - 0.5;
    const double y  = std::clamp((0.5 * (cell.y + 0.5)) - 0.5, 0.0, grid.coverRows - 1.0);
    const double fx = x - std::floor(x);
    const auto   y0 = static_cast<std::uint32_t>(y);
    const auto   y1 = std::min(y0 + 1, grid.coverRows - 1);
    const auto   x0 =
        static_cast<std::uint32_t>(std::floor(x) + grid.coverColumns) % grid.coverColumns;
    const auto x1    = (x0 + 1) % grid.coverColumns;
    const auto texel = [&](std::uint32_t c, std::uint32_t r) {
        return static_cast<double>(
            grid.shore[(static_cast<std::size_t>(r) * grid.coverColumns) + c]);
    };
    const double low  = std::lerp(texel(x0, y0), texel(x1, y0), fx);
    const double high = std::lerp(texel(x0, y1), texel(x1, y1), fx);
    return std::lerp(low, high, y - y0) / 32767.0 * kShoreMapReachM;
}

/// Whether a river's middle lies between two places on the grid.
bool acrossWater(const TerrainGrid& grid, const Vec2d& from, const Vec2d& to)
{
    Vec2d way         = to - from;
    way.x             = std::remainder(way.x, static_cast<double>(grid.layout.columns));
    const int steps   = static_cast<int>(std::ceil(glm::length(way)));
    double    deepest = 0.0;  // how far out in the water the way between them leads
    for (int k = 1; k < steps; ++k)
    {
        deepest = std::min(deepest, shoreAt(grid, from + (way * (static_cast<double>(k) / steps))));
    }
    return deepest < -0.2 && deepest < shoreAt(grid, to) - 0.4;
}

/// What a railway's builders do to a point of the terrain grid.
struct Change
{
    std::uint32_t column = 0;
    std::uint32_t row    = 0;
    double        height = 0.0;
    double        woods  = 1.0;  // how much of them is left
};

/// How they work: how far out from the track, and how much wider the level strip has to be.
struct Earthworks
{
    double reachM = 0.0;
    double spareM = 0.0;
    bool   coarse = false;  // the grid's points are too far apart for a ramp up to a platform
};

/// How far up the ramp to a platform the ground is, `distance` from the track.
double rampAt(double distance, bool coarse)
{
    if (coarse)
    {
        return distance > kRaisedCoarseM ? 1.0 : 0.0;
    }
    return std::clamp((distance - kRaisedFromM) / (kRaisedToM - kRaisedFromM), 0.0, 1.0);
}

/// What becomes of one point of the land as it was found, if the works reach it.
std::optional<Change> changeAt(const TerrainGrid& grid, const TramLine& line, const RiverCrag& crag,
                               const Earthworks& works, std::uint32_t column, std::uint32_t row)
{
    const auto        z  = static_cast<double>(grid.profile[row].x);
    const Vec2d       p  = line.band.toPlan(z, grid.layout.theta(column));
    const NearSegment on = nearestSegment(line, p, works.reachM, true);
    if (on.distance > works.reachM)
    {
        return std::nullopt;
    }
    const double      rise      = grid.floorRiseAtRow(row);
    const double      natural   = grid.height(column, row) + rise;
    const TrackPoint& a         = line.track[on.index];
    const TrackPoint& b         = line.track[on.index + 1];
    const double      formation = std::lerp(a.railHeightM, b.railHeightM, on.t) - kFormationDropM;
    const double      alongM    = std::lerp(a.alongM, b.alongM, on.t);
    const Shelf       shelf     = shelfAt(line, alongM, on.side);
    const double      raised    = rampAt(on.distance, works.coarse) * shelf.raiseM;
    // Round the end of a bank, under the first span of a bridge, there is no level strip: it
    // narrows to nothing, and the bank comes down in a cone.
    const double nearest = nearestSegment(line, p, works.reachM, false).distance;
    const double past    = std::sqrt(
        std::max(0.0, (on.distance * on.distance) - (nearest * nearest)));  // along the bridge
    const double narrow = 1.0 - glm::smoothstep(0.3, 5.5, past);
    const double run    = on.distance - ((shelf.widthM + works.spareM) * narrow);
    double       height = earthwork(natural, formation + raised, run);
    if (natural < kWaterLevelM)
    {
        height = natural;  // nothing is tipped into the lake
    }
    const Vec2d here(static_cast<double>(column), static_cast<double>(row));
    const auto  rock = crag.heightAt(formation + raised, run, shoreAt(grid, here), p);
    if (rock && natural < formation + raised)
    {
        height = std::max(natural, *rock);
    }
    // What is tipped on one bank of a river does not come out on the other.
    const Vec3d& track = (on.t < 0.5 ? a : b).position;
    if (height > natural &&
        acrossWater(grid, grid.cellAt(track.z, HabitatGeometry::angleOf(track)), here))
    {
        height = natural;
    }
    // The woods stand back from the track and from its cuttings, thinning out toward them rather
    // than ending at a line.
    const double beside = glm::smoothstep(kVergeM, kVergeM + 13.0, run);
    const double dug    = 1.0 - glm::smoothstep(0.02, 0.9, std::abs(height - natural));
    return Change{
        .column = column, .row = row, .height = height - rise, .woods = std::min(beside, dug)};
}

/// Thins the woods in the land cover, which has a quarter of the points: each keeps the least of
/// what its corners leave.
void thinWoods(TerrainGrid& grid, const std::vector<Change>& changes)
{
    std::vector<double> left(static_cast<std::size_t>(grid.coverRows) * grid.coverColumns, 1.0);
    for (const Change& change : changes)
    {
        const std::size_t row    = std::min(change.row / 2, grid.coverRows - 1);
        const std::size_t column = (change.column / 2) % grid.coverColumns;
        double&           woods  = left[(row * grid.coverColumns) + column];
        woods                    = std::min(woods, change.woods);
    }
    for (std::size_t i = 0; i < left.size(); ++i)
    {
        if (left[i] < 1.0)
        {
            grid.cover[i * 4] = static_cast<std::uint8_t>(std::lround(grid.cover[i * 4] * left[i]));
        }
    }
}

}  // namespace

void gradeForRailway(TerrainGrid& grid, const TramLine& line)
{
    if (line.track.size() < 2 || line.cells.empty())
    {
        return;
    }
    const TerrainGridLayout& layout  = grid.layout;
    const auto               rows    = static_cast<std::int64_t>(layout.rows());
    const auto               columns = static_cast<std::int64_t>(layout.columns);
    double                   deepest = 0.0;
    for (const TrackPoint& point : line.track)
    {
        deepest = std::max(deepest, point.carried ? 0.0 : std::abs(point.aboveGroundM));
    }
    // On a coarse grid the level strip has to be wider, for its points to lie on every side of the
    // track: the ground between two of them is straight.
    const double     cellM = std::max(layout.cellArcM, layout.cellU);
    const Earthworks works{.reachM = kStationDepthM + (kBankSlope * (deepest + 2.0)),
                           .spareM = std::max(0.0, 0.75 * (cellM - 2.1)),
                           .coarse = cellM > kRaisedToM - kRaisedFromM};
    const auto       rowsOut = static_cast<std::int64_t>(std::ceil(works.reachM / layout.cellU));
    const auto colsOut = static_cast<std::int64_t>(std::ceil(works.reachM / layout.cellArcM)) + 1;

    // Every grid point near the track, once each, from the land as it was found.
    std::vector<bool>   seen(grid.heights.size(), false);
    std::vector<Change> changes;
    const RiverCrag     crag(kCragSeed);
    for (std::size_t i = 0; i + 1 < line.track.size(); i += 2)
    {
        const TrackPoint& point = line.track[i];
        const Vec2d cell = grid.cellAt(point.position.z, HabitatGeometry::angleOf(point.position));
        const auto  row  = static_cast<std::int64_t>(std::llround(cell.y));
        const auto  column = static_cast<std::int64_t>(std::llround(cell.x));
        for (std::int64_t r = std::max<std::int64_t>(row - rowsOut, 0);
             r <= std::min(row + rowsOut, rows - 1); ++r)
        {
            for (std::int64_t c = column - colsOut; c <= column + colsOut; ++c)
            {
                const auto at = static_cast<std::uint32_t>(((c % columns) + columns) % columns);
                const std::size_t index = (static_cast<std::size_t>(r) * layout.columns) + at;
                if (seen[index])
                {
                    continue;
                }
                seen[index] = true;
                if (const auto change =
                        changeAt(grid, line, crag, works, at, static_cast<std::uint32_t>(r)))
                {
                    changes.push_back(*change);
                }
            }
        }
    }
    for (const Change& change : changes)
    {
        grid.setHeight(change.column, change.row, change.height);
    }
    thinWoods(grid, changes);
}

// ---- The timetable ------------------------------------------------------------------------------

namespace
{

/// The timetable for one lap at a top speed: how fast the line lets a train go everywhere, how soon
/// it can slow for that, and the waits at the platforms. Starts from the first platform's departure
/// if there is one, so the lap begins where a train stands still.
std::vector<TimetableKnot> timeLap(const TramLine& line, double topSpeed, double spareS)
{
    // Where it has to be how fast: at every point of the track, and at every stop.
    struct Mark
    {
        double alongM = 0.0;
        double speed  = 0.0;
        double dwellS = 0.0;
    };
    std::vector<Mark> marks;
    const auto        n = line.track.size() - 1;
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto   at = static_cast<std::ptrdiff_t>(i);
        const Vec3d& a  = line.track[wrapped(at - 3, n)].position;
        const Vec3d& b  = line.track[i].position;
        const Vec3d& c  = line.track[wrapped(at + 3, n)].position;
        // Only the turning across the land counts: the land's own curve is what holds you down.
        const Vec3d  up   = HabitatGeometry::localUp(b);
        const Vec3d  turn = glm::cross(b - a, c - b);
        const double bend = 2.0 * std::abs(glm::dot(turn, up)) /
                            (glm::distance(a, b) * glm::distance(b, c) * glm::distance(a, c));
        marks.push_back({.alongM = line.track[i].alongM,
                         .speed  = std::min(topSpeed, std::sqrt(kSideMS2 / std::max(bend, 1e-6)))});
    }
    for (const TramStop& stop : line.stops)
    {
        marks.push_back({.alongM = stop.alongM, .speed = 0.0, .dwellS = stop.dwellS + spareS});
    }
    std::ranges::stable_sort(marks, {}, &Mark::alongM);
    // Two at one place: the slower counts.
    std::vector<Mark> kept;
    for (const Mark& mark : marks)
    {
        if (!kept.empty() && mark.alongM - kept.back().alongM < 1e-6)
        {
            kept.back().speed  = std::min(kept.back().speed, mark.speed);
            kept.back().dwellS = std::max(kept.back().dwellS, mark.dwellS);
            continue;
        }
        kept.push_back(mark);
    }
    marks          = std::move(kept);
    const auto gap = [&](std::size_t i) {
        const double d = marks[(i + 1) % marks.size()].alongM - marks[i].alongM;
        return d > 0.0 ? d : d + line.lengthM;
    };
    for (int lap = 0; lap < 2; ++lap)
    {
        for (std::size_t i = 0; i < marks.size(); ++i)
        {
            Mark&        next = marks[(i + 1) % marks.size()];
            const double v    = marks[i].speed;
            next.speed = std::min(next.speed, std::sqrt((v * v) + (2.0 * kSpeedUpMS2 * gap(i))));
        }
        for (std::size_t i = marks.size(); i-- > 0;)
        {
            const double v = marks[(i + 1) % marks.size()].speed;
            marks[i].speed =
                std::min(marks[i].speed, std::sqrt((v * v) + (2.0 * kSlowDownMS2 * gap(i))));
        }
    }
    // Through them in order, from the first stop.
    std::size_t first = 0;
    while (first < marks.size() && marks[first].dwellS <= 0.0)
    {
        ++first;
    }
    first = first == marks.size() ? 0 : first;
    std::vector<TimetableKnot> knots;
    knots.reserve(marks.size() + line.stops.size() + 1);
    double timeS = 0.0;
    for (std::size_t k = 0; k <= marks.size(); ++k)
    {
        const std::size_t i     = (first + k) % marks.size();
        const Mark&       here  = marks[i];
        const double      along = here.alongM + (first + k >= marks.size() ? line.lengthM : 0.0);
        if (k > 0)
        {
            const Mark& before = marks[(first + k - 1) % marks.size()];
            timeS += 2.0 * gap((first + k - 1) % marks.size()) /
                     std::max(before.speed + here.speed, 1e-3);
        }
        knots.push_back({.timeS = timeS, .alongM = along, .speedMS = here.speed});
        if (here.dwellS > 0.0 && k < marks.size())
        {
            timeS += here.dwellS;
            knots.push_back({.timeS = timeS, .alongM = along, .speedMS = here.speed});
        }
    }
    return knots;
}

/// When a train's middle is first at a place, seconds into its lap.
double timeAt(const std::vector<TimetableKnot>& knots, double alongM, double lengthM)
{
    double where = alongM;
    while (where < knots.front().alongM)
    {
        where += lengthM;
    }
    while (where > knots.back().alongM)
    {
        where -= lengthM;
    }
    for (std::size_t i = 0; i + 1 < knots.size(); ++i)
    {
        const TimetableKnot& a = knots[i];
        const TimetableKnot& b = knots[i + 1];
        if (where > b.alongM)
        {
            continue;
        }
        const double span = b.alongM - a.alongM;
        if (span <= 1e-9)
        {
            return a.timeS;
        }
        // Speeding up or slowing down evenly from a to b.
        const double push  = ((b.speedMS * b.speedMS) - (a.speedMS * a.speedMS)) / (2.0 * span);
        const double run   = where - a.alongM;
        const double speed = std::sqrt(std::max(0.0, (a.speedMS * a.speedMS) + (2.0 * push * run)));
        return a.timeS + (2.0 * run / std::max(a.speedMS + speed, 1e-6));
    }
    return knots.back().timeS;
}

/// Where a train is on its lap, `timeS` seconds into it.
TimetableKnot runningAt(const std::vector<TimetableKnot>& knots, double timeS)
{
    const auto after = std::ranges::upper_bound(knots, timeS, {}, &TimetableKnot::timeS);
    if (after == knots.begin())
    {
        return knots.front();
    }
    if (after == knots.end())
    {
        return knots.back();
    }
    const TimetableKnot& a    = *(after - 1);
    const TimetableKnot& b    = *after;
    const double         span = b.timeS - a.timeS;
    const double         into = timeS - a.timeS;
    const double         push = span > 1e-9 ? (b.speedMS - a.speedMS) / span : 0.0;
    return {.timeS   = timeS,
            .alongM  = a.alongM + (into * (a.speedMS + (0.5 * push * into))),
            .speedMS = a.speedMS + (push * into)};
}

/// When the train that stands still at this moment of a lap stopped, and when it goes.
std::pair<double, double> standingFor(const std::vector<TimetableKnot>& knots, double timeS)
{
    const auto after = std::ranges::upper_bound(knots, timeS, {}, &TimetableKnot::timeS);
    if (after == knots.begin() || after == knots.end())
    {
        return {timeS, timeS};
    }
    return {(after - 1)->timeS, after->timeS};
}

/// How far one of a line's trains is into its lap (s).
double intoLap(const TramLine& line, int which, double seconds)
{
    const double share = static_cast<double>(which) / line.trams;
    const double into  = std::fmod(seconds + line.phaseS + (share * line.journeyS), line.journeyS);
    return into < 0.0 ? into + line.journeyS : into;
}

/// The platform at a stop; null at one that has none.
const RailPlatform* platformOf(const TramLine& line, const TramStop& stop)
{
    const auto found = std::ranges::find_if(line.platforms, [&](const RailPlatform& platform) {
        return std::abs(platform.alongM - stop.alongM) < 1.0;
    });
    return found == line.platforms.end() ? nullptr : &*found;
}

/// Which side of the track it is on: +1 left of the way the trains go, -1 right, 0 without one.
double platformSide(const TramLine& line, const TramStop& stop)
{
    const RailPlatform* platform = platformOf(line, stop);
    return platform == nullptr ? 0.0 : platform->side;
}

}  // namespace

void timeRailway(TramLine& line, const Settlements& settlements)
{
    line.stops.clear();
    line.timetable.clear();
    if (line.track.size() < 2)
    {
        return;
    }
    for (RailPlatform& platform : line.platforms)
    {
        // Named after the town it serves; a halt after whatever is nearest.
        const TrackPoint  here    = pointAlong(line, platform.alongM);
        const Settlement* nearest = nullptr;
        double            away    = 1e9;
        for (const Settlement& place : settlements.places)
        {
            const double d = glm::distance(place.plane.point(Vec2d(0.0), 0.0), here.position) +
                             (place.kind == SettlementKind::TOWN ? 0.0 : 400.0);
            if (d < away)
            {
                away    = d;
                nearest = &place;
            }
        }
        platform.name = nearest != nullptr ? nearest->name : std::string("Halt");
        line.stops.push_back({.name     = platform.name,
                              .alongM   = platform.alongM,
                              .position = here.position,
                              .dwellS   = platform.building ? kStationS : kHaltS});
    }
    std::ranges::stable_sort(line.stops, {}, &TramStop::alongM);

    // The lap divides the hour, so nothing jumps when the animation clock starts again, and there
    // is always a train somewhere near. The top speed is what makes it come out.
    const auto   lapS   = [&](double speed) { return timeLap(line, speed, 0.0).back().timeS; };
    const double laps   = std::max(1.0, std::round(kClockRoundS / lapS(line.lineSpeedMS)));
    const double wanted = kClockRoundS / laps;
    double       slow   = 0.6 * line.lineSpeedMS;
    double       fast   = 1.4 * line.lineSpeedMS;
    for (int i = 0; i < 40; ++i)
    {
        const double middle                   = 0.5 * (slow + fast);
        (lapS(middle) > wanted ? slow : fast) = middle;
    }
    line.topSpeed  = fast;
    line.timetable = timeLap(line, line.topSpeed, 0.0);
    if (!line.stops.empty())
    {
        // Whatever is still over is spent at the platforms; a lap that is too long stays so.
        const double spare = std::max(0.0, wanted - line.timetable.back().timeS) /
                             static_cast<double>(line.stops.size());
        line.timetable     = timeLap(line, line.topSpeed, spare);
    }
    line.journeyS = line.timetable.back().timeS;
    line.trams    = std::max(1, static_cast<int>(std::round(line.journeyS / kHeadwayS)));
    line.phaseS   = line.passesAtS >= 0.0
                        ? timeAt(line.timetable, line.showAlongM, line.lengthM) - line.passesAtS
                        : 0.0;
}

double doorsOpenAt(double sinceS, double untilS)
{
    const double opening = (sinceS - kDoorsWaitS) / kDoorsMoveS;
    const double closing = (untilS - kDoorsShutS) / kDoorsMoveS;
    return glm::smoothstep(0.0, 1.0, std::min(opening, closing));
}

namespace
{

/// The stop a train is standing at, if it stands at one.
std::optional<std::size_t> stopStoodAt(const TramLine& line, const TimetableKnot& now)
{
    std::optional<std::size_t> stop;
    for (std::size_t s = 0; s < line.stops.size() && now.speedMS < 1e-9; ++s)
    {
        if (std::abs(std::remainder(line.stops[s].alongM - now.alongM, line.lengthM)) < 0.01)
        {
            stop = s;
        }
    }
    return stop;
}

/// Car `c` of a train, counted from the front, with its middle at `alongM`: how it stands on its
/// bogies on the track there.
Tram carOnTrack(const TramLine& line, double alongM, int c)
{
    const RailFrame front = railFrameAt(line, alongM + kBogieFromMiddle);
    const RailFrame back  = railFrameAt(line, alongM - kBogieFromMiddle);
    const Vec3d     ahead = glm::normalize(front.position - back.position);
    const bool      last  = c > 0 && c + 1 == line.carsPerTrain;
    Tram            car{.position = (front.position + back.position) * 0.5,
                        .forward  = last ? -ahead : ahead,
                        .alongM   = pointAlong(line, alongM).alongM};
    car.kind   = c == 0 || last ? CarKind::DRIVING : CarKind::COACH;
    car.car    = static_cast<std::uint32_t>(c);
    car.last   = last;
    car.bogies = {last ? back.position : front.position, last ? front.position : back.position};
    car.bogiesForward = {last ? -back.ahead : front.ahead, last ? -front.ahead : back.ahead};
    return car;
}

}  // namespace

void addTrains(std::vector<Tram>& cars, const TramLine& line, std::size_t index, double seconds)
{
    if (line.timetable.size() < 2)
    {
        return;
    }
    for (int which = 0; which < line.trams; ++which)
    {
        const double                     into = intoLap(line, which, seconds);
        const TimetableKnot              now  = runningAt(line.timetable, into);
        const std::optional<std::size_t> stop = stopStoodAt(line, now);
        // Its doors: those on the platform's side, for as long as it stands.
        const double side  = stop ? platformSide(line, line.stops[*stop]) : 0.0;
        double       doors = 0.0;
        if (side != 0.0)
        {
            const auto [arrivedS, leavesS] = standingFor(line.timetable, into);
            doors                          = doorsOpenAt(into - arrivedS, leavesS - into);
        }
        for (int c = 0; c < line.carsPerTrain; ++c)
        {
            const double middle = now.alongM + (((0.5 * (line.carsPerTrain - 1)) - c) * kCarPitchM);
            Tram         car    = carOnTrack(line, middle, c);
            car.line            = index;
            car.speedMS         = now.speedMS;
            car.atStop          = stop.has_value();
            car.stop            = stop.value_or(0);
            car.train           = static_cast<std::uint32_t>(which);
            car.doorsOpen       = doors;
            car.doorSide        = car.last ? -side : side;
            cars.push_back(car);
        }
    }
}

// ---- Places on it -------------------------------------------------------------------------------

RailFrame railFrameAt(const TramLine& line, double alongM)
{
    const TrackPoint here = pointAlong(line, alongM);
    // The way the track runs is taken over a few metres, so it turns smoothly from one straight
    // piece of rail to the next.
    const TrackPoint before = pointAlong(line, alongM - 2.0);
    const TrackPoint after  = pointAlong(line, alongM + 2.0);
    const Vec3d      step   = after.position - before.position;
    RailFrame        frame;
    frame.position = here.position;
    frame.ahead    = glm::length(step) > 1e-6 ? glm::normalize(step) : Vec3d(0.0, 0.0, 1.0);
    frame.side = glm::normalize(glm::cross(HabitatGeometry::localUp(here.position), frame.ahead));
    frame.up   = glm::cross(frame.ahead, frame.side);
    return frame;
}

std::optional<SeatView> seatView(const std::vector<TramLine>& lines, const TrainSeat& seat,
                                 double seconds)
{
    if (seat.line >= lines.size() || !lines[seat.line].drawn)
    {
        return std::nullopt;
    }
    std::vector<Tram> cars;
    addTrains(cars, lines[seat.line], seat.line, seconds);
    for (const Tram& car : cars)
    {
        if (std::cmp_equal(car.train, seat.train) && std::cmp_equal(car.car, seat.car))
        {
            return seatIn(car, seat);
        }
    }
    return std::nullopt;
}

SeatView seatIn(const Tram& car, const TrainSeat& seat)
{
    const Vec3d ahead = car.last ? -car.forward : car.forward;
    const Vec3d side  = glm::normalize(glm::cross(HabitatGeometry::localUp(car.position), ahead));
    const Vec3d up    = glm::cross(ahead, side);
    return {
        .eye = car.position + (side * seat.x) + (ahead * seat.z) + (up * (kCarFloorM + seat.eyeM)),
        .forward = ahead,
        .up      = up,
        .speedMS = car.speedMS,
        .atStop  = car.atStop};
}

const Tram* carOf(std::span<const Tram> trams, const TrainSeat& seat)
{
    const auto found = std::ranges::find_if(trams, [&](const Tram& car) {
        return car.line == seat.line &&
               (car.kind == CarKind::DRIVING || car.kind == CarKind::COACH) &&
               std::cmp_equal(car.train, seat.train) && std::cmp_equal(car.car, seat.car);
    });
    return found == trams.end() ? nullptr : &*found;
}

const TramStop* nextStop(const TramLine& line, double alongM)
{
    const TramStop* next = nullptr;
    double          away = std::numeric_limits<double>::infinity();
    for (const TramStop& stop : line.stops)
    {
        // A train standing at a stop is at it, whichever side of it the rounding falls.
        double gap = std::fmod(stop.alongM - alongM + 0.5, line.lengthM);
        gap        = gap < 0.0 ? gap + line.lengthM : gap;
        if (gap < away)
        {
            away = gap;
            next = &stop;
        }
    }
    return next;
}

double secondsUntilTrain(const TramLine& line, std::size_t stop, double seconds)
{
    if (line.timetable.size() < 2 || stop >= line.stops.size())
    {
        return std::numeric_limits<double>::infinity();
    }
    // Where in a lap a train stands there with its doors open.
    double from = -1.0;
    double to   = -1.0;
    for (std::size_t k = 0; k + 1 < line.timetable.size(); ++k)
    {
        const TimetableKnot& a = line.timetable[k];
        const TimetableKnot& b = line.timetable[k + 1];
        if (b.alongM - a.alongM < 1e-9 &&
            std::abs(std::remainder(line.stops[stop].alongM - a.alongM, line.lengthM)) < 0.01)
        {
            from = a.timeS + kDoorsWaitS + kDoorsMoveS;
            to   = b.timeS - kDoorsShutS - kDoorsMoveS;
        }
    }
    if (from < 0.0)
    {
        return std::numeric_limits<double>::infinity();
    }
    double soonest = std::numeric_limits<double>::infinity();
    for (int which = 0; which < line.trams; ++which)
    {
        const double into = intoLap(line, which, seconds);
        if (into >= from && into <= to)
        {
            return 0.0;
        }
        soonest = std::min(soonest, from - into + (into > from ? line.journeyS : 0.0));
    }
    return soonest;
}

std::optional<OnPlatform> platformUnder(const std::vector<TramLine>& lines, const Vec3d& feet)
{
    for (std::size_t l = 0; l < lines.size(); ++l)
    {
        const TramLine& line = lines[l];
        for (std::size_t s = 0; line.drawn && s < line.stops.size(); ++s)
        {
            const RailPlatform* platform = platformOf(line, line.stops[s]);
            if (platform == nullptr ||
                glm::distance(feet, line.stops[s].position) > platform->lengthM)
            {
                continue;
            }
            // Beside the track where they are, for a platform bends with it.
            const RailFrame middle = railFrameAt(line, platform->alongM);
            const double    along  = glm::dot(feet - middle.position, middle.ahead);
            const RailFrame here   = railFrameAt(line, platform->alongM + along);
            const double    out    = glm::dot(feet - here.position, here.side) * platform->side;
            const double    height = glm::dot(feet - here.position, here.up);
            if (std::abs(along) <= 0.5 * platform->lengthM && out > kPlatformEdgeM - 0.4 &&
                out < kPlatformEdgeM + kPlatformWidthM && std::abs(height - kPlatformRiseM) < 0.6)
            {
                return OnPlatform{.line = l, .stop = s};
            }
        }
    }
    return std::nullopt;
}

StopStand standAt(const TramLine& line, const TramStop& stop)
{
    const RailFrame frame = railFrameAt(line, stop.alongM);
    if (const double side = platformSide(line, stop); side != 0.0)
    {
        return {.position = frame.at(side * (kPlatformEdgeM + 1.7), kPlatformRiseM),
                .along    = frame.ahead};
    }
    return {.position = frame.at(4.4, 0.0), .along = frame.ahead};
}

}  // namespace StarshipSimulator
