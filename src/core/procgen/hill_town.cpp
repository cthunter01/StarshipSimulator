#include "StarshipSimulator/core/procgen/hill_town.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/Landscape.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/town_plan.h"

namespace StarshipSimulator::planning
{

namespace
{

constexpr double kStepM       = 4.0;   // between the points of a street
constexpr double kFieldM      = 4.0;   // between the soundings of the hillside
constexpr double kMainHalfM   = 3.1;   // the main street, from its middle to its edge
constexpr double kLaneHalfM   = 2.3;   // the streets above and below it
constexpr double kPathHalfM   = 1.1;   // steps and footpaths
constexpr double kTrackHalfM  = 1.7;   // the lanes out of town
constexpr double kRowM        = 36.0;  // from one street to the next up the hill
constexpr double kTightestM   = 25.0;  // two streets nearer than this run into one
constexpr double kLeastTilt   = 0.11;  // on flatter ground the streets keep to straighter lines
constexpr double kShoreM      = 9.0;   // buildings and streets keep this far from the water
constexpr double kRailStreetM = 11.0;  // and this far from the middle of the track
constexpr double kRailHouseM  = 13.0;
constexpr double kCutM        = 2.0;   // from the edge of a level strip to the untouched hillside
constexpr double kFillM       = 2.5;   // how far a retaining wall's fill reaches back over that
constexpr double kBuiltReachM = 30.0;  // ground this near paving is gardens, not fields
constexpr double kMapMarginM  = 24.0;
constexpr double kLampRangeM  = 14.0;
constexpr double kSquareHalfM = 21.0;  // the square, along the main street
constexpr double kSquareDeepM = 17.5;  // and from the main street's middle out over the valley
constexpr double kSquareBackM = 7.6;   // and back to the houses above it
constexpr double kMeadowMark  = 0.13;  // on the ground map: keeps the woods off, but is no lawn
constexpr double kMeadowLong  = 1.35;  // the meadows below a town, in half its length and width
constexpr double kMeadowWide  = 1.05;
constexpr double kChurchLongM = 37.0;  // the church's end of the terrace

/// Ground made level (a rectangle on the plan), blending into the hillside around it.
struct Pad
{
    Vec2d  centre{0.0};
    Vec2d  half{1.0};
    double angle  = 0.0;
    double height = 0.0;
    double blendM = kCutM;
};

/// Ground made to run evenly along a line, level across it.
struct Strip
{
    std::vector<Vec2d>  line;
    std::vector<double> height;  // at each point of it
    double              halfWidth = 2.0;
    double              blendM    = kCutM;
};

/// A street along the hill: how far up (v) it runs at each step along the town (u).
struct Contour
{
    double              halfWidth = kLaneHalfM;
    bool                main      = false;
    std::vector<double> v;
    std::vector<double> z;  // its level
    int                 first = 0;
    int                 last  = -1;
};

/// A way up through a street's retaining wall, or down from its edge.
struct Opening
{
    std::size_t street = 0;
    int         side   = 1;  // +1 uphill
    double      u      = 0.0;
    double      halfM  = 1.4;
};

// ---- Finishes -----------------------------------------------------------------------------------

/// Plaster (linear albedos): mostly warm whites, some ochres and greys, now and then a colour.
constexpr std::array<Vec3f, 14> kPlasters{
    {Vec3f(0.56F, 0.52F, 0.44F), Vec3f(0.58F, 0.55F, 0.49F), Vec3f(0.53F, 0.50F, 0.44F),
     Vec3f(0.55F, 0.50F, 0.40F), Vec3f(0.44F, 0.42F, 0.38F), Vec3f(0.50F, 0.44F, 0.33F),
     Vec3f(0.51F, 0.42F, 0.26F), Vec3f(0.46F, 0.35F, 0.19F), Vec3f(0.47F, 0.36F, 0.28F),
     Vec3f(0.37F, 0.24F, 0.16F), Vec3f(0.36F, 0.38F, 0.30F), Vec3f(0.35F, 0.38F, 0.39F),
     Vec3f(0.49F, 0.40F, 0.33F), Vec3f(0.40F, 0.37F, 0.32F)}};
/// How many draws in a hundred land on each.
constexpr std::array<int, 14>  kPlasterShare{16, 14, 12, 12, 6, 9, 8, 4, 4, 2, 3, 3, 4, 3};
constexpr std::array<Vec3f, 5> kShutters{
    {Vec3f(0.030F, 0.062F, 0.038F), Vec3f(0.085F, 0.050F, 0.028F), Vec3f(0.105F, 0.032F, 0.024F),
     Vec3f(0.075F, 0.105F, 0.125F), Vec3f(0.17F, 0.16F, 0.14F)}};
constexpr std::array<Vec3f, 4> kTimbers{
    {Vec3f(0.070F, 0.043F, 0.026F), Vec3f(0.105F, 0.066F, 0.039F), Vec3f(0.150F, 0.100F, 0.060F),
     Vec3f(0.135F, 0.118F, 0.098F)}};
constexpr Vec3f kPaleTrim(0.58F, 0.56F, 0.51F);
constexpr Vec3f kStoneTrim(0.34F, 0.32F, 0.28F);

Vec3f shade(const Vec3f& colour, double by)
{
    return colour * static_cast<float>(by);
}

Vec3f plaster(SplitMix64& random)
{
    int         pick  = static_cast<int>(random.uniform(0.0, 100.0));
    std::size_t which = 0;
    while (which + 1 < kPlasters.size() && pick >= kPlasterShare.at(which))
    {
        pick -= kPlasterShare.at(which);
        ++which;
    }
    const double tone = random.uniform(0.90, 1.05);
    return shade(kPlasters.at(which), tone);
}

/// Which roof of Building::roofColour: 0 brown-red, 1 dark brown, 2 grey-brown, 3 redder, 4 slate,
/// 5 weathered shingle.
std::uint8_t tiles(SplitMix64& random)
{
    const double pick = random.uniform();
    if (pick < 0.38)
    {
        return 0;
    }
    if (pick < 0.66)
    {
        return 1;
    }
    return pick < 0.86 ? 2 : 3;
}

/// The two families of houses, and how each is finished.
enum class HouseKind : std::uint8_t
{
    TOWNHOUSE,  // plastered, steep tiled roof
    CHALET,     // a boarded upper floor under a wide, shallow roof
};

void finishHouse(Building& b, HouseKind kind, int valleySide, SplitMix64& random)
{
    Finish& f           = b.finish;
    f.detailed          = true;
    f.wall              = plaster(random);
    f.trim              = random.uniform() < 0.7 ? kPaleTrim : kStoneTrim;
    f.timber            = kTimbers.at(random.next() % kTimbers.size());
    f.bayM              = random.uniform(2.35, 3.0);
    f.windowWidthM      = random.uniform(0.85, 1.1);
    f.windowHeightM     = random.uniform(1.2, 1.5);
    f.flowers           = random.uniform() < 0.35;
    f.chimneys          = random.uniform() < 0.3 ? 2 : 1;
    f.plinthM           = random.uniform(0.35, 0.9);
    const Vec3f shutter = kShutters.at(random.next() % kShutters.size());
    b.roofColour        = tiles(random);
    if (kind == HouseKind::CHALET)
    {
        b.roofPitchDeg  = random.uniform(22.0, 27.0);
        f.ridgeAcross   = true;
        f.eaveM         = random.uniform(1.0, 1.35);
        f.vergeM        = random.uniform(1.1, 1.6);
        f.cover         = random.uniform() < 0.35 ? RoofCover::SHINGLE : RoofCover::TILE;
        f.boardedFrom   = b.storeyHeightM * (b.storeys > 1 && random.uniform() < 0.75
                                                 ? b.storeys - 1.0
                                                 : static_cast<double>(b.storeys));
        f.balconySide   = valleySide;
        f.balconyStorey = std::max(1, b.storeys - 1);
        f.balconyShare  = random.uniform(0.6, 0.96);
        f.shutter       = random.uniform() < 0.6 ? shutter : Vec3f(0.0F);
        f.dormers       = 0;
        b.roofColour    = f.cover == RoofCover::SHINGLE ? std::uint8_t{5} : b.roofColour;
        return;
    }
    b.roofPitchDeg = random.uniform(36.0, 47.0);
    f.eaveM        = random.uniform(0.4, 0.7);
    f.vergeM       = random.uniform(0.18, 0.5);
    f.halfHip      = random.uniform() < 0.26 ? random.uniform(0.25, 0.45) : 0.0;
    f.surrounds    = random.uniform() < 0.55;
    f.shutter      = random.uniform() < 0.72 ? shutter : Vec3f(0.0F);
    f.dormers      = static_cast<int>(random.uniform(0.0, 2.6));
    if (random.uniform() < 0.16)
    {
        f.cover      = RoofCover::SLATE;
        b.roofColour = 4;
    }
    f.boardedFrom = random.uniform() < 0.3 ? b.wallHeight() : 1.0e3;  // or only the gable
    if (random.uniform() < 0.3)
    {
        f.balconySide   = valleySide;
        f.balconyStorey = std::max(1, b.storeys - 1);
        f.balconyShare  = random.uniform(0.25, 0.5);
    }
}

// ---- The builder --------------------------------------------------------------------------------

class HillTownBuilder
{
public:
    HillTownBuilder(const Site& site, const HillTownSite& town, const KeepClear& keepClear,
                    TerrainGrid& ground, std::size_t index, SplitMix64& random)
      : site_(site),
        town_(town),
        keepClear_(&keepClear),
        ground_(&ground),
        index_(index),
        random_(&random),
        check_{.site = site, .plane = town.plane, .valley = town.valley},
        wobble1_(random.uniform(0.0, 2.0 * kPi)),
        wobble2_(random.uniform(0.0, 2.0 * kPi))
    {
    }

    std::optional<HillTown> build()
    {
        soundHillside();
        layStreets();
        if (streets_.empty())
        {
            return std::nullopt;
        }
        laySquare();
        layLinks();
        layLanes();
        placeChurchAndHall();
        // The main street fills up first, then the ones next to it.
        std::vector<std::size_t> order(streets_.size());
        for (std::size_t k = 0; k < order.size(); ++k)
        {
            order[k] = k;
        }
        std::ranges::stable_sort(order, {}, [this](std::size_t k) {
            return std::abs(static_cast<int>(k) - static_cast<int>(main_));
        });
        for (const std::size_t k : order)
        {
            for (const int side : {1, -1})
            {
                houseRow(k, side);
            }
        }
        if (plan_.buildings.size() < 6)
        {
            return std::nullopt;
        }
        for (const Pad& pad : pads_)
        {
            grade(pad);
        }
        wallStreets();
        gradeStreets();
        for (Building& b : plan_.buildings)
        {
            settle(b);
        }
        furnishSquare();
        lightStreets();
        plantGardens();
        layLanding();
        plantVines();
        HillTown out;
        out.ground  = paintGround();
        out.radiusM = town_.halfLengthM;
        out.plan    = std::move(plan_);
        return out;
    }

private:
    // ---- Where things are -----------------------------------------------------------------------

    /// The plan position `u` along the town and `v` up the hill.
    [[nodiscard]] Vec2d  at(double u, double v) const { return (town_.along * u) + (up_ * v); }
    [[nodiscard]] double uOf(const Vec2d& p) const { return glm::dot(p, town_.along); }
    [[nodiscard]] double vOf(const Vec2d& p) const { return glm::dot(p, up_); }
    [[nodiscard]] double uAt(int i) const { return (i - middle_) * kStepM; }

    /// 0 in the middle of town, 1 on its (irregular) outline.
    [[nodiscard]] double reach(const Vec2d& p) const
    {
        const double x   = uOf(p) / town_.halfLengthM;
        const double y   = vOf(p) / town_.halfWidthM;
        const double phi = std::atan2(y, x);
        const double r   = std::hypot(x, y);
        return r / (1.0 + (0.12 * std::sin((3.0 * phi) + wobble1_)) +
                    (0.07 * std::sin((5.0 * phi) + wobble2_)));
    }

    /// Dry, on the band, and clear of the railway.
    [[nodiscard]] bool open(const Vec2d& p, double shoreM, double railM) const
    {
        if (!check_.dry(p, shoreM))
        {
            return false;
        }
        const SurfaceSpot spot = town_.plane.surface(p);
        const LandBand&   band = site_.geometry->band(town_.valley);
        if (railwayDistance(site_.geometry->spec(), band, band.toPlan(spot.z, spot.theta)) < railM)
        {
            return false;
        }
        return !*keepClear_ || !(*keepClear_)(spot.z, spot.theta, railM);
    }

    /// How far into the hay meadows between the town and its lake a point is: 1 in them, 0 beyond
    /// their (ragged) edge. The woods were cleared from there long ago.
    [[nodiscard]] double meadow(const Vec2d& p) const
    {
        if (!town_.landmark)
        {
            return 0.0;
        }
        const Vec2d  d(uOf(p) + (0.75 * town_.halfLengthM), vOf(p) + (1.15 * town_.halfWidthM));
        const double phi = std::atan2(d.y, d.x);
        const double r   = std::hypot(d.x / (kMeadowLong * town_.halfLengthM),
                                      d.y / (kMeadowWide * town_.halfWidthM)) /
                           (1.0 + (0.09 * std::sin((4.0 * phi) + wobble2_)) +
                            (0.05 * std::sin((9.0 * phi) + wobble1_)));
        return 1.0 - glm::smoothstep(0.94, 1.0, r);
    }

    /// The hillside before anything was built, smoothed over a few metres.
    [[nodiscard]] double hillside(const Vec2d& p) const { return sample(natural_, p); }
    /// The same, tilted a little where it is nearly level, for the streets to follow.
    [[nodiscard]] double tilted(double u, double v) const
    {
        return sample(natural_, at(u, v)) + (tilt_ * v);
    }

    [[nodiscard]] double sample(const std::vector<double>& field, const Vec2d& p) const
    {
        const double x  = std::clamp((uOf(p) + fieldU_) / kFieldM, 0.0, fieldColumns_ - 1.001);
        const double y  = std::clamp((vOf(p) + fieldV_) / kFieldM, 0.0, fieldRows_ - 1.001);
        const auto   x0 = static_cast<std::size_t>(x);
        const auto   y0 = static_cast<std::size_t>(y);
        const double fx = x - static_cast<double>(x0);
        const double fy = y - static_cast<double>(y0);
        const auto   w  = static_cast<std::size_t>(fieldColumns_);
        const auto   h  = [&](std::size_t c, std::size_t r) { return field[(r * w) + c]; };
        return std::lerp(std::lerp(h(x0, y0), h(x0 + 1, y0), fx),
                         std::lerp(h(x0, y0 + 1), h(x0 + 1, y0 + 1), fx), fy);
    }

    /// Finds which way is up, and takes the soundings the streets are laid out by.
    void soundHillside()
    {
        up_               = rotate90(town_.along);
        double       rise = 0.0;
        const double off  = 0.7 * town_.halfWidthM;
        for (int i = -2; i <= 2; ++i)
        {
            const double u = 0.3 * i * town_.halfLengthM;
            rise += check_.height(at(u, off)) - check_.height(at(u, -off));
        }
        double slope = rise / 5.0 / (2.0 * off);
        if (std::abs(slope) < 0.02)
        {
            // On level ground "up" is away from the water.
            const auto shore = [&](double v) {
                const SurfaceSpot spot = town_.plane.surface(at(0.0, v));
                return site_.landscape->shoreDistance(spot.z, spot.theta, 600.0);
            };
            if (shore(off) < shore(-off))
            {
                up_   = -up_;
                slope = -slope;
            }
        }
        else if (slope < 0.0)
        {
            up_   = -up_;
            slope = -slope;
        }
        slope_ = std::max(slope, 0.0);
        tilt_  = std::max(kLeastTilt - slope_, 0.0);

        fieldU_       = (1.25 * town_.halfLengthM) + 100.0;
        fieldV_       = (1.3 * town_.halfWidthM) + 90.0;
        fieldColumns_ = static_cast<int>(std::ceil(2.0 * fieldU_ / kFieldM)) + 1;
        fieldRows_    = static_cast<int>(std::ceil(2.0 * fieldV_ / kFieldM)) + 1;
        const auto w  = static_cast<std::size_t>(fieldColumns_);
        const auto h  = static_cast<std::size_t>(fieldRows_);
        natural_.resize(w * h);
        for (std::size_t r = 0; r < h; ++r)
        {
            for (std::size_t c = 0; c < w; ++c)
            {
                natural_[(r * w) + c] =
                    check_.height(at((static_cast<double>(c) * kFieldM) - fieldU_,
                                     (static_cast<double>(r) * kFieldM) - fieldV_));
            }
        }
        for (int pass = 0; pass < 2; ++pass)
        {
            std::vector<double> smooth(natural_.size());
            for (std::size_t r = 0; r < h; ++r)
            {
                for (std::size_t c = 0; c < w; ++c)
                {
                    double sum = 0.0;
                    for (const int dr : {-1, 0, 1})
                    {
                        for (const int dc : {-1, 0, 1})
                        {
                            const auto rr = static_cast<std::size_t>(
                                std::clamp(static_cast<int>(r) + dr, 0, fieldRows_ - 1));
                            const auto cc = static_cast<std::size_t>(
                                std::clamp(static_cast<int>(c) + dc, 0, fieldColumns_ - 1));
                            sum += natural_[(rr * w) + cc];
                        }
                    }
                    smooth[(r * w) + c] = sum / 9.0;
                }
            }
            natural_ = std::move(smooth);
        }
    }

    // ---- Streets --------------------------------------------------------------------------------

    void layStreets()
    {
        const double span = (1.15 * town_.halfLengthM) + 80.0;
        middle_           = static_cast<int>(std::ceil(span / kStepM));
        steps_            = (2 * middle_) + 1;

        std::vector<double> rows{0.0};
        for (const double side : {-1.0, 1.0})
        {
            double v = 0.0;
            while (true)
            {
                v += side * random_->uniform(kRowM - 3.0, kRowM + 3.5);
                if (std::abs(v) > 0.98 * town_.halfWidthM)
                {
                    break;
                }
                rows.push_back(v);
            }
        }
        std::ranges::sort(rows);
        for (const double row : rows)
        {
            Contour street;
            street.main        = row == 0.0;
            street.halfWidth   = street.main ? kMainHalfM : kLaneHalfM;
            const double climb = street.main ? 0.0 : random_->uniform(-0.028, 0.028);
            street.v           = trace(row, climb);
            if (street.main)
            {
                main_ = streets_.size();
            }
            streets_.push_back(std::move(street));
        }
        // The main street runs straight past the square, and its level is the square's.
        Contour& main = streets_[main_];
        for (int i = 0; i < steps_; ++i)
        {
            const double u = std::abs(uAt(i) - (0.5 * kChurchLongM));
            main.v[static_cast<std::size_t>(i)] *=
                glm::smoothstep(kSquareHalfM + 14.0, kSquareHalfM + 70.0, u);
        }
        std::vector<Contour> kept;
        std::size_t          mainKept = 0;
        for (std::size_t k = 0; k < streets_.size(); ++k)
        {
            Contour& street = streets_[k];
            extend(k);
            if (street.last - street.first < 10)
            {
                continue;
            }
            level(street);
            if (k == main_)
            {
                mainKept = kept.size();
            }
            kept.push_back(street);
        }
        const bool hasMain = std::ranges::any_of(kept, &Contour::main);
        streets_           = hasMain ? std::move(kept) : std::vector<Contour>{};
        main_              = mainKept;
        for (const Contour& street : streets_)
        {
            pave(street);
        }
    }

    /// Follows a contour of the (tilted) hillside both ways from the middle of town, climbing a
    /// little as it goes, then takes the kinks out.
    [[nodiscard]] std::vector<double> trace(double v0, double climb) const
    {
        std::vector<double> v(static_cast<std::size_t>(steps_), v0);
        const double        level = tilted(0.0, v0);
        for (const int step : {1, -1})
        {
            double here = v0;
            for (int i = middle_ + step; i >= 0 && i < steps_; i += step)
            {
                const double u      = uAt(i);
                const double wanted = level + (climb * u);
                double       next   = here;
                for (int n = 0; n < 3; ++n)
                {
                    const double grade =
                        std::max((tilted(u, next + 3.0) - tilted(u, next - 3.0)) / 6.0, 0.06);
                    next += std::clamp((wanted - tilted(u, next)) / grade, -4.0, 4.0);
                }
                here = std::clamp(next, here - (0.42 * kStepM), here + (0.42 * kStepM));
                v[static_cast<std::size_t>(i)] = here;
            }
        }
        for (int pass = 0; pass < 3; ++pass)
        {
            v = smoothed(v, 4);
        }
        return v;
    }

    [[nodiscard]] static std::vector<double> smoothed(const std::vector<double>& in, int window)
    {
        std::vector<double> out(in.size());
        const int           count = static_cast<int>(in.size());
        for (int i = 0; i < count; ++i)
        {
            double sum = 0.0;
            int    n   = 0;
            for (int j = std::max(0, i - window); j <= std::min(count - 1, i + window); ++j)
            {
                sum += in[static_cast<std::size_t>(j)];
                ++n;
            }
            out[static_cast<std::size_t>(i)] = sum / n;
        }
        return out;
    }

    /// How far a street reaches each way: to the edge of town, the water, the railway, or where it
    /// would run into the one below. The main street goes on a little as the road out.
    void extend(std::size_t k)
    {
        Contour&     street = streets_[k];
        const double beyond = random_->uniform(0.86, 1.06);
        const auto   fits   = [&](int i) {
            const double v = street.v[static_cast<std::size_t>(i)];
            const Vec2d  p = at(uAt(i), v);
            if (!open(p, kShoreM, kRailStreetM) || reach(p) > (street.main ? 1.45 : beyond))
            {
                return false;
            }
            for (std::size_t other = 0; other < streets_.size(); ++other)
            {
                const bool nearer = std::abs(static_cast<int>(other) - static_cast<int>(main_)) <
                                    std::abs(static_cast<int>(k) - static_cast<int>(main_));
                if (nearer &&
                    std::abs(streets_[other].v[static_cast<std::size_t>(i)] - v) < kTightestM)
                {
                    return false;
                }
            }
            return true;
        };
        // From wherever along the town the street fits nearest its middle.
        int start = -1;
        for (int away = 0; away < middle_ - 2 && start < 0; ++away)
        {
            const bool onward = fits(middle_ + away);
            if (onward || fits(middle_ - away))
            {
                start = middle_ + (onward ? away : -away);
            }
        }
        if (start < 0)
        {
            return;
        }
        street.first = start;
        street.last  = start;
        while (street.first > 0 && fits(street.first - 1))
        {
            --street.first;
        }
        while (street.last + 1 < steps_ && fits(street.last + 1))
        {
            ++street.last;
        }
    }

    /// The street's own level: the hillside's along its middle, without its bumps.
    void level(Contour& street) const
    {
        street.z.resize(static_cast<std::size_t>(steps_));
        for (int i = 0; i < steps_; ++i)
        {
            street.z[static_cast<std::size_t>(i)] =
                hillside(at(uAt(i), street.v[static_cast<std::size_t>(i)]));
        }
        street.z = smoothed(smoothed(street.z, 5), 5);
        if (street.main)
        {
            // Dead level along the square and the church.
            const int    beyond = middle_ + 2;
            const double flat   = street.z[static_cast<std::size_t>(beyond)];
            for (int i = 0; i < steps_; ++i)
            {
                const double u = std::abs(uAt(i) - (0.5 * kChurchLongM));
                double&      z = street.z[static_cast<std::size_t>(i)];
                z = std::lerp(flat, z,
                              glm::smoothstep(kSquareHalfM + 20.0, kSquareHalfM + 75.0, u));
            }
        }
    }

    [[nodiscard]] static double along(const std::vector<double>& values, double index)
    {
        const double t = std::clamp(index, 0.0, static_cast<double>(values.size()) - 1.001);
        const auto   i = static_cast<std::size_t>(t);
        return std::lerp(values[i], values[i + 1], t - static_cast<double>(i));
    }
    [[nodiscard]] double index(double u) const { return (u / kStepM) + middle_; }
    [[nodiscard]] double vOn(const Contour& street, double u) const
    {
        return along(street.v, index(u));
    }
    [[nodiscard]] double zOn(const Contour& street, double u) const
    {
        return along(street.z, index(u));
    }
    /// The unit vector across the street at u, uphill.
    [[nodiscard]] Vec2d uphill(const Contour& street, double u) const
    {
        const double slant = (vOn(street, u + 5.0) - vOn(street, u - 5.0)) / 10.0;
        return glm::normalize((up_ * 1.0) - (town_.along * slant));
    }
    /// A point beside the street: `off` metres uphill from its middle.
    [[nodiscard]] Vec2d beside(const Contour& street, double u, double off) const
    {
        return at(u, vOn(street, u)) + (uphill(street, u) * off);
    }
    [[nodiscard]] bool covers(const Contour& street, double u) const
    {
        return u > uAt(street.first) && u < uAt(street.last);
    }

    void pave(const Contour& street)
    {
        Vec2d before = at(uAt(street.first), street.v[static_cast<std::size_t>(street.first)]);
        Vec2d coarse = before;
        for (int i = street.first + 1; i <= street.last; ++i)
        {
            const Vec2d here = at(uAt(i), street.v[static_cast<std::size_t>(i)]);
            plan_.paving.push_back(
                {.a = before, .b = here, .halfWidth = street.halfWidth + 0.32, .style = 0});
            before = here;
            // People walk longer stretches than the paving is laid in.
            if ((i - street.first) % 9 == 0 || i == street.last)
            {
                plan_.streets.push_back(
                    {.from = coarse, .to = here, .halfWidth = street.halfWidth});
                coarse = here;
            }
        }
    }

    // ---- The square, the links and the lanes ----------------------------------------------------

    void laySquare()
    {
        const Contour& main = streets_[main_];
        squareZ_            = zOn(main, 0.0);
        hasSquare_ = covers(main, -kSquareHalfM - 4.0) && covers(main, kSquareHalfM + kChurchLongM);
        if (!hasSquare_)
        {
            return;
        }
        const double angle = std::atan2(town_.along.y, town_.along.x);
        // The square and the church's end, one terrace out over the valley.
        const auto terrace = [&](double u0, double u1, double v0, double v1, std::uint8_t style) {
            plan_.paving.push_back({.box   = true,
                                    .a     = at(0.5 * (u0 + u1), 0.5 * (v0 + v1)),
                                    .b     = Vec2d(0.5 * (u1 - u0), 0.5 * (v1 - v0)),
                                    .angle = angle,
                                    .style = style});
        };
        terrace(-kSquareHalfM, kSquareHalfM, -kSquareDeepM, kSquareBackM, 255);
        terrace(kSquareHalfM, kSquareHalfM + kChurchLongM, -kSquareDeepM, -kMainHalfM + 0.2, 255);
        const double u1 = kSquareHalfM + kChurchLongM;
        pads_.push_back(
            {.centre = at(0.5 * (u1 - kSquareHalfM), 0.5 * (kSquareBackM - kSquareDeepM + 3.4)),
             .half   = Vec2d((0.5 * (u1 + kSquareHalfM)) - 2.2,
                             0.5 * (kSquareBackM + kSquareDeepM - 1.0)),
             .angle  = angle,
             .height = squareZ_});
    }

    /// Steps and paths from each street up to the next.
    void layLinks()
    {
        for (std::size_t k = 0; k + 1 < streets_.size(); ++k)
        {
            const Contour& low  = streets_[k];
            const Contour& high = streets_[k + 1];
            const double   from = std::max(uAt(low.first), uAt(high.first)) + 6.0;
            const double   to   = std::min(uAt(low.last), uAt(high.last)) - 6.0;
            // One by the square, the others spread along the street.
            std::vector<double> spots{(k % 2 == 0 ? -1.0 : 1.0) * (kSquareHalfM + 5.0)};
            if (high.main)
            {
                spots.front() = -kSquareHalfM - 4.0;
            }
            double u = from + random_->uniform(4.0, 26.0);
            while (u < to)
            {
                spots.push_back(u);
                u += random_->uniform(62.0, 105.0);
            }
            std::vector<double> laid;
            for (const double spot : spots)
            {
                const double lean = random_->uniform(-5.0, 5.0);
                const bool   room = std::ranges::none_of(
                    laid, [spot](double other) { return std::abs(other - spot) < 34.0; });
                if (spot > from && spot < to && room && layLink(k, spot, spot + lean))
                {
                    laid.push_back(spot);
                }
            }
        }
    }

    bool layLink(std::size_t k, double uLow, double uHigh)
    {
        const Contour& low  = streets_[k];
        const Contour& high = streets_[k + 1];
        const Vec2d    foot = beside(low, uLow, low.halfWidth - 0.2);
        const Vec2d    head = beside(high, uHigh, -high.halfWidth + 0.2);
        // Not through the church's terrace.
        if (hasSquare_ && high.main && uHigh > -kSquareHalfM - 2.0 &&
            uHigh < kSquareHalfM + kChurchLongM + 2.0)
        {
            return false;
        }
        const double lowZ   = zOn(low, uLow);
        const double highZ  = zOn(high, uHigh);
        const double length = glm::distance(foot, head);
        plan_.paving.push_back({.a = foot, .b = head, .halfWidth = kPathHalfM, .style = 255});
        strips_.push_back({.line      = {foot, head},
                           .height    = {lowZ - 0.05, highZ - 0.05},
                           .halfWidth = kPathHalfM + 0.2,
                           .blendM    = 1.6});
        openings_.push_back({.street = k, .side = 1, .u = uLow});
        openings_.push_back({.street = k + 1, .side = -1, .u = uHigh});
        if ((highZ - lowZ) / length > 0.13)
        {
            flight(foot, head, lowZ, highZ, kPathHalfM);
        }
        return true;
    }

    /// Steps from `foot` to `head`, with landings where the climb is long.
    void flight(const Vec2d& foot, const Vec2d& head, double lowZ, double highZ, double halfWidth)
    {
        const double length  = glm::distance(foot, head);
        const int    flights = std::max(1, static_cast<int>(std::lround(length / 9.0)));
        const double landing = flights > 1 ? 1.3 : 0.0;
        const Vec2d  dir     = (head - foot) / std::max(length, 1e-9);
        for (int i = 0; i < flights; ++i)
        {
            const double t0 = static_cast<double>(i) / flights;
            const double t1 = static_cast<double>(i + 1) / flights;
            plan_.stairs.push_back({.settlement = index_,
                                    .from       = foot + (dir * (t0 * length)),
                                    .to         = foot + (dir * ((t1 * length) - landing)),
                                    .lowM       = std::lerp(lowZ, highZ, t0),
                                    .highM      = std::lerp(lowZ, highZ, t1),
                                    .halfWidth  = halfWidth});
        }
    }

    /// The lanes out of town: to the landing on the lake, and to the railway.
    void layLanes()
    {
        const Contour& low = streets_.front();
        if (town_.landing)
        {
            findShore(*town_.landing);
            // A village that came by itself does not put its boathouse into a view kept open.
            if (!town_.drawn && shore_ &&
                (inGlade(*shore_) || inGlade(*shore_ + (rotate90(toWater_) * 11.0))))
            {
                shore_.reset();
                quay_.reset();
            }
        }
        if (quay_)
        {
            // From whichever end of the lowest street is nearer.
            const Vec2d ends0 = at(uAt(low.first), low.v[static_cast<std::size_t>(low.first)]);
            const Vec2d ends1 = at(uAt(low.last), low.v[static_cast<std::size_t>(low.last)]);
            const bool  start = glm::distance(ends0, *quay_) < glm::distance(ends1, *quay_);
            const Vec2d from  = start ? ends0 : ends1;
            const Vec2d out   = town_.along * (start ? -1.0 : 1.0);
            layLane(from, out, *quay_, -toWater_);
        }
        // A way down to the nearest stretch of the railway, for the station there.
        const LandBand& band = site_.geometry->band(town_.valley);
        const auto      rail = [&](const Vec2d& p) {
            const SurfaceSpot spot = town_.plane.surface(p);
            return railwayDistance(site_.geometry->spec(), band, band.toPlan(spot.z, spot.theta));
        };
        const double u =
            std::clamp(-0.28 * town_.halfLengthM, uAt(low.first) + 8.0, uAt(low.last) - 8.0);
        Vec2d       p     = beside(low, u, -low.halfWidth);
        const Vec2d begin = p;
        if (rail(p) > 160.0)
        {
            return;
        }
        for (int i = 0; i < 80 && rail(p) > 9.5; ++i)
        {
            const Vec2d gradient(rail(p + Vec2d(1.0, 0.0)) - rail(p - Vec2d(1.0, 0.0)),
                                 rail(p + Vec2d(0.0, 1.0)) - rail(p - Vec2d(0.0, 1.0)));
            p -= glm::normalize(gradient) * 2.0;
        }
        if (rail(p) < 12.0 && glm::distance(p, begin) > 12.0)
        {
            const Vec2d down = glm::normalize(p - begin);
            // Aside first, so that the lane comes down across the slope and not straight at it.
            const Vec2d side = p + (town_.along * 26.0);
            layLane(begin, glm::normalize(down + (town_.along * 1.6)), side, down);
            openings_.push_back({.street = 0, .side = -1, .u = u, .halfM = 3.4});
            station_ = side;
        }
    }

    /// Where the shore is, near a spot, and which way the water lies there.
    void findShore(const Vec2d& near)
    {
        const auto shore = [&](const Vec2d& p) {
            const SurfaceSpot spot = town_.plane.surface(p);
            return site_.landscape->shoreDistance(spot.z, spot.theta, 400.0);
        };
        Vec2d p = near;
        for (int i = 0; i < 60; ++i)
        {
            const Vec2d gradient(shore(p + Vec2d(1.5, 0.0)) - shore(p - Vec2d(1.5, 0.0)),
                                 shore(p + Vec2d(0.0, 1.5)) - shore(p - Vec2d(0.0, 1.5)));
            if (glm::length(gradient) < 1e-6)
            {
                return;
            }
            toWater_       = -glm::normalize(gradient);
            const double d = shore(p);
            if (std::abs(d) < 0.3)
            {
                break;
            }
            p += toWater_ * std::clamp(d, -8.0, 8.0);
        }
        // Which way the water opens out over a boat's length or two, not over a nick in the shore.
        const double far = 9.0;
        const Vec2d  wide(shore(p + Vec2d(far, 0.0)) - shore(p - Vec2d(far, 0.0)),
                          shore(p + Vec2d(0.0, far)) - shore(p - Vec2d(0.0, far)));
        if (glm::length(wide) > 1e-6)
        {
            toWater_ = -glm::normalize(wide);
        }
        if (std::abs(shore(p)) < 1.0 && glm::distance(p, near) < 120.0)
        {
            shore_ = p;
            quay_  = p - (toWater_ * 11.0);
        }
    }

    /// A lane from a to b (leaving along `out`, arriving along `in`), graded into the hillside.
    void layLane(const Vec2d& a, const Vec2d& out, const Vec2d& b, const Vec2d& in)
    {
        const double length = glm::distance(a, b);
        const int    pieces = std::max(4, static_cast<int>(length / 5.0));
        const double pull   = 0.9 * length;
        Strip        lane{.line = {}, .height = {}, .halfWidth = kTrackHalfM + 0.4, .blendM = 3.6};
        for (int i = 0; i <= pieces; ++i)
        {
            const double t  = static_cast<double>(i) / pieces;
            const double t2 = t * t;
            const double t3 = t2 * t;
            const Vec2d  p  = (a * ((2.0 * t3) - (3.0 * t2) + 1.0)) +
                              (out * (pull * (t3 - (2.0 * t2) + t))) +
                              (b * ((-2.0 * t3) + (3.0 * t2))) + (-in * (-pull * (t3 - t2)));
            if (!open(p, 5.0, 6.0))
            {
                return;
            }
            lane.line.push_back(p);
            lane.height.push_back(hillside(p));
        }
        // It starts on the street it leaves.
        lane.height.front() = nearestLevel(a);
        for (int pass = 0; pass < 6; ++pass)
        {
            for (std::size_t i = 1; i + 1 < lane.height.size(); ++i)
            {
                lane.height[i] =
                    (0.25 * (lane.height[i - 1] + lane.height[i + 1])) + (0.5 * lane.height[i]);
            }
        }
        for (std::size_t i = 0; i + 1 < lane.line.size(); ++i)
        {
            plan_.paving.push_back(
                {.a = lane.line[i], .b = lane.line[i + 1], .halfWidth = kTrackHalfM, .style = 0});
        }
        for (std::size_t i = 0; i + 6 < lane.line.size(); i += 6)
        {
            plan_.streets.push_back(
                {.from = lane.line[i], .to = lane.line[i + 6], .halfWidth = kTrackHalfM});
        }
        strips_.push_back(std::move(lane));
    }

    /// The level of the street nearest a point.
    [[nodiscard]] double nearestLevel(const Vec2d& p) const
    {
        double best  = std::numeric_limits<double>::max();
        double level = hillside(p);
        for (const Contour& street : streets_)
        {
            const double u = std::clamp(uOf(p), uAt(street.first), uAt(street.last));
            const double d = glm::distance(p, at(u, vOn(street, u)));
            if (d < best)
            {
                best  = d;
                level = zOn(street, u);
            }
        }
        return level;
    }

    // ---- Buildings ------------------------------------------------------------------------------

    /// Turns a building so that its front (side 0) looks against `away`.
    static double facing(const Vec2d& away) { return std::atan2(-away.x, away.y); }

    /// Points round a footprint, a couple of metres apart, and its middle.
    [[nodiscard]] static std::vector<Vec2d> outline(const Building& b)
    {
        std::vector<Vec2d> points{b.centre};
        const auto         around = corners(b.centre, b.halfSize, b.angle);
        for (std::size_t i = 0; i < around.size(); ++i)
        {
            const Vec2d& p = around.at(i);
            const Vec2d& q = around.at((i + 1) % 4);
            const int    n = std::max(1, static_cast<int>(glm::distance(p, q) / 1.8));
            for (int s = 0; s < n; ++s)
            {
                points.push_back(glm::mix(p, q, static_cast<double>(s) / n));
            }
        }
        return points;
    }

    /// Whether a building fits: on open ground, off the paving, clear of the others (all but
    /// `besides`).
    [[nodiscard]] bool fits(const Building& b, std::optional<std::size_t> besides = {},
                            double shoreM = kShoreM) const
    {
        for (const Vec2d& p : outline(b))
        {
            if (!open(p, shoreM, kRailHouseM) ||
                std::ranges::any_of(plan_.paving,
                                    [&](const Paving& paving) { return paving.distance(p) < 0.1; }))
            {
                return false;
            }
        }
        for (std::size_t i = 0; i < plan_.buildings.size(); ++i)
        {
            if (i != besides && footprintsOverlap(b, plan_.buildings[i]))
            {
                return false;
            }
        }
        return true;
    }

    std::size_t add(Building b)
    {
        b.settlement = index_;
        b.seed       = static_cast<std::uint32_t>(random_->next());
        plan_.buildings.push_back(b);
        return plan_.buildings.size() - 1;
    }

    /// The end wall (1 or 3) of a building turned by `angle` that looks along the town, away from
    /// the square.
    [[nodiscard]] int choirSide(double angle) const
    {
        return glm::dot(Vec2d(std::cos(angle), std::sin(angle)), town_.along) > 0.0 ? 1 : 3;
    }

    void placeChurchAndHall()
    {
        if (!hasSquare_)
        {
            return;
        }
        const Vec2d  down = -up_;
        const double navU = kSquareHalfM + 21.5;
        const double navV = -kSquareDeepM + 7.6;
        // The nave along the terrace, its long side to the valley.
        Building nave;
        nave.use           = BuildingUse::CHURCH;
        nave.centre        = at(navU, navV);
        nave.halfSize      = Vec2d(12.5, 5.2);
        nave.angle         = facing(down);
        nave.floorHeight   = squareZ_ + 0.25;
        nave.storeys       = 1;
        nave.storeyHeightM = 8.6;
        nave.roof          = RoofKind::GABLE;
        nave.roofPitchDeg  = 52.0;
        nave.roofColour    = 4;
        nave.frontSide     = 0;  // onto the street
        Finish& f          = nave.finish;
        f.detailed         = true;
        f.cover            = RoofCover::SLATE;
        f.eaveM            = 0.45;
        f.vergeM           = 0.2;
        f.plinthM          = 0.9;
        f.chimneys         = 0;
        f.wall             = Vec3f(0.57F, 0.54F, 0.47F);
        f.trim             = kStoneTrim;
        f.bayM             = 3.9;
        f.apseSide         = choirSide(nave.angle);
        f.windowWidthM     = 1.15;
        f.windowHeightM    = 4.2;
        add(nave);
        // The tower at the square's end of it, out over the valley: the thing one steers by.
        Building tower        = nave;
        tower.finish.apseSide = -1;
        tower.use             = BuildingUse::TOWER;
        tower.halfSize        = Vec2d(town_.landmark ? 2.9 : 2.5);
        tower.centre          = at(navU - 12.5 - tower.halfSize.x + 0.4, navV - 1.6);
        tower.storeyHeightM   = 3.6;
        tower.storeys         = random_->uniform() < 0.5 ? 5 : 6;
        tower.roof            = RoofKind::PYRAMID;
        const double pick     = random_->uniform();
        tower.finish.spire    = pick < 0.75 ? SpireKind::ONION : SpireKind::TENT;
        tower.finish.spireM   = 8.0;
        if (town_.landmark || pick < 0.4)
        {
            tower.finish.spire  = SpireKind::NEEDLE;
            tower.finish.spireM = 13.0;
        }
        if (town_.landmark)
        {
            tower.storeys       = 7;
            tower.finish.spireM = 21.0;
        }
        tower.frontSide = 0;
        add(tower);
        // The town hall across the square, above the main street.
        Building hall;
        hall.use           = BuildingUse::HALL;
        hall.halfSize      = Vec2d(8.4, 6.0);
        hall.centre        = at(3.0, kSquareBackM + 0.3 + hall.halfSize.y);
        hall.angle         = facing(up_);
        hall.floorHeight   = squareZ_ + 0.3;
        hall.storeys       = 3;
        hall.storeyHeightM = 3.5;
        hall.roof          = RoofKind::HIP;
        hall.roofPitchDeg  = 40.0;
        finishHouse(hall, HouseKind::TOWNHOUSE, 0, *random_);
        hall.finish.wall          = Vec3f(0.50F, 0.40F, 0.23F);
        hall.finish.trim          = kPaleTrim;
        hall.finish.surrounds     = true;
        hall.finish.boardedFrom   = 1.0e3;
        hall.finish.balconySide   = 0;
        hall.finish.balconyStorey = 1;
        hall.finish.balconyShare  = 0.3;
        hall.finish.shutter       = kShutters[0];
        hall.finish.dormers       = 2;
        hall.finish.bayM          = 2.75;
        if (fits(hall))
        {
            pads_.push_back(frontPad(streets_[main_], 3.0, 1, 8.7, hall, squareZ_));
            add(hall);
        }
    }

    /// Level ground from a street's edge to just inside a house's front.
    [[nodiscard]] Pad frontPad(const Contour& street, double u, int side, double halfFront,
                               const Building& b, double height, double from = 0.0) const
    {
        const Vec2d  away  = uphill(street, u) * static_cast<double>(side);
        const Vec2d  edge  = beside(street, u, side * (street.halfWidth + from));
        const double depth = glm::dot(b.centre - edge, away) - b.halfSize.y + 1.4;
        return {.centre = edge + (away * (0.5 * depth)),
                .half   = Vec2d(halfFront, 0.5 * std::max(depth, 0.2)),
                .angle  = facing(away),
                .height = height};
    }

    /// Houses along one side of a street.
    void houseRow(std::size_t k, int side)
    {
        const Contour& street = streets_[k];
        double         u      = uAt(street.first) + 1.5;
        const double   end    = uAt(street.last) - 1.5;
        while (u < end - 7.0)
        {
            const double deep  = reach(beside(street, u + 5.0, side * 9.0));
            const bool   dense = deep < 0.5;
            const double width = dense ? random_->uniform(8.0, 12.5) : random_->uniform(9.0, 13.5);
            const double depth = dense ? random_->uniform(10.0, 13.5) : random_->uniform(9.0, 12.5);
            const bool   close = random_->uniform() < (dense ? 0.55 : 0.08);
            const Vec2d  open  = dense ? Vec2d(1.6, 5.0) : Vec2d(4.5, 15.0);
            const Vec2d  room  = close ? Vec2d(0.1, 0.5) : open;
            const double gap   = random_->uniform(room.x, room.y);
            const bool   garden = random_->uniform() < (dense ? 0.05 : 0.14);
            const bool   tried =
                deep < 1.06 && !garden && placeHouse(k, side, u, width, depth, dense, deep);
            const double skipped = garden ? 9.0 : 2.5;
            u += tried ? width + gap : skipped;
        }
    }

    /// How many storeys a house has: more in the middle of town, the most along its main street.
    [[nodiscard]] static int storeysOf(double tall, bool dense, bool mainStreet)
    {
        if (!dense)
        {
            return tall < 0.24 ? 1 : 2;
        }
        if (tall < 0.42)
        {
            return 2;
        }
        return tall < 0.93 || !mainStreet ? 3 : 4;
    }

    /// The way in to a house on a terrace above street `k`: steps up through the wall at `door`,
    /// and a path from their head to the house `setback` behind it.
    void frontSteps(std::size_t k, double door, double setback, double z, double lift)
    {
        const Contour& street = streets_[k];
        const Vec2d    foot   = beside(street, door, street.halfWidth + 0.15);
        const Vec2d    head   = beside(street, door, street.halfWidth + kCutM + 0.7);
        plan_.stairs.push_back({.settlement = index_,
                                .from       = foot,
                                .to         = head,
                                .lowM       = z,
                                .highM      = z + lift,
                                .halfWidth  = 0.7});
        openings_.push_back({.street = k, .side = 1, .u = door, .halfM = 0.7});
        plan_.paving.push_back({.a         = head,
                                .b         = beside(street, door, street.halfWidth + setback),
                                .halfWidth = 0.65,
                                .style     = 255});
    }

    bool placeHouse(std::size_t k, int side, double u, double width, double depth, bool dense,
                    double deep)
    {
        const Contour& street = streets_[k];
        const double   mid    = u + (0.5 * width);
        const Vec2d    away   = uphill(street, mid) * static_cast<double>(side);
        const double   z      = zOn(street, mid);
        const bool     square =
            hasSquare_ && street.main && side > 0 && std::abs(mid) < kSquareHalfM + (0.5 * width);
        const double steep   = (hillside(beside(street, mid, side * 14.0)) - z) / 14.0 * side;
        const double setNear = random_->uniform(0.5, dense ? 1.0 : 2.0);
        const double setFar  = random_->uniform(3.4, 5.4);
        // Above a street on a slope, away from the middle of town, a house stands up on its own
        // terrace, with a front garden behind the street's wall.
        const bool   raised  = side > 0 && !dense && !square && steep > 0.1;
        const double inRow   = raised ? setFar : setNear;
        const double setback = square ? kSquareBackM - street.halfWidth + 0.25 : inRow;
        Building     b;
        b.centre        = beside(street, mid, side * (street.halfWidth + setback + (0.5 * depth)));
        b.halfSize      = Vec2d(0.5 * width, 0.5 * depth);
        b.angle         = facing(away);
        b.storeyHeightM = random_->uniform(2.65, 2.95);
        b.storeys       = storeysOf(random_->uniform(), dense, street.main);
        const bool chalet = random_->uniform() < (dense ? 0.16 : 0.5);
        const int  valley = side > 0 ? 0 : 2;
        b.use             = dense && street.main && random_->uniform() < 0.55 ? BuildingUse::SHOP
                                                                              : BuildingUse::HOUSE;
        finishHouse(b, chalet ? HouseKind::CHALET : HouseKind::TOWNHOUSE, valley, *random_);
        const bool across    = random_->uniform() < (street.main ? 0.5 : 0.68);
        b.finish.ridgeAcross = chalet || across;
        const bool hipped    = !chalet && random_->uniform() < 0.1;
        b.roof               = hipped ? RoofKind::HIP : RoofKind::GABLE;
        b.finish.ridgeAcross = hipped ? depth > width : b.finish.ridgeAcross;
        const double step    = random_->uniform(0.12, 0.42);
        const double lift =
            raised ? std::clamp(hillside(beside(street, mid, street.halfWidth + setback)) - z, 0.5,
                                1.5)
                   : 0.0;
        b.floorHeight = z + lift + step;
        if (!fits(b))
        {
            return false;
        }
        const double halfFront = (0.5 * width) + 0.25;
        pads_.push_back(raised
                            ? frontPad(street, mid, side, halfFront + 1.0, b, z + lift, kCutM + 0.3)
                            : frontPad(street, mid, side, halfFront, b, z));
        const std::size_t house = add(b);
        if (raised)
        {
            frontSteps(k, mid, setback, z, lift);
        }
        if (random_->uniform() < (dense ? 0.14 : 0.34))
        {
            addWing(house);
        }
        if (!dense && deep > 0.55 && random_->uniform() < 0.4)
        {
            addShed(house);
        }
        return true;
    }

    /// A lower wing at one side of a house, making an L.
    void addWing(std::size_t house)
    {
        const Building main = plan_.buildings[house];
        const Vec2d    x(std::cos(main.angle), std::sin(main.angle));
        const Vec2d    y        = rotate90(x);
        const double   side     = random_->uniform() < 0.5 ? -1.0 : 1.0;
        const double   out      = random_->uniform(3.6, 5.4);
        const double   deep     = random_->uniform(5.2, 6.6);
        const double   back     = random_->uniform(-0.6, 1.0);
        Building       wing     = main;
        wing.use                = BuildingUse::HOUSE;
        wing.halfSize           = Vec2d(0.5 * out, 0.5 * std::min(deep, main.halfSize.y * 1.5));
        wing.centre             = main.centre + (x * (side * (main.halfSize.x + wing.halfSize.x))) +
                                  (y * (back * (main.halfSize.y - wing.halfSize.y)));
        wing.storeys            = std::max(1, main.storeys - 1);
        wing.frontSide          = -1;
        wing.roof               = RoofKind::GABLE;
        wing.finish.ridgeAcross = false;  // running into the house
        wing.finish.halfHip     = 0.0;
        wing.finish.dormers     = 0;
        wing.finish.chimneys    = 0;
        wing.finish.balconySide = -1;
        wing.finish.boardedFrom = random_->uniform() < 0.4 ? -10.0 : wing.finish.boardedFrom;
        if (fits(wing, house))
        {
            add(wing);
        }
    }

    /// A boarded shed in the garden.
    void addShed(std::size_t house)
    {
        const Building main = plan_.buildings[house];
        const Vec2d    x(std::cos(main.angle), std::sin(main.angle));
        const Vec2d    y        = rotate90(x);
        const double   side     = random_->uniform() < 0.5 ? -1.0 : 1.0;
        const double   away     = random_->uniform(2.0, 5.0);
        const double   back     = random_->uniform(-0.3, 0.9);
        Building       shed     = main;
        shed.use                = BuildingUse::BARN;
        const double wide       = random_->uniform(1.7, 2.6);
        const double deep       = random_->uniform(2.2, 3.4);
        shed.halfSize           = Vec2d(wide, deep);
        shed.centre             = main.centre + (x * (side * (main.halfSize.x + away + wide))) +
                                  (y * (back * main.halfSize.y));
        shed.storeys            = 1;
        shed.storeyHeightM      = random_->uniform(2.1, 2.5);
        shed.roof               = RoofKind::GABLE;
        shed.roofPitchDeg       = 28.0;
        shed.finish.ridgeAcross = true;
        shed.finish.eaveM       = 0.4;
        shed.finish.vergeM      = 0.4;
        shed.finish.halfHip     = 0.0;
        shed.finish.dormers     = 0;
        shed.finish.chimneys    = 0;
        shed.finish.balconySide = -1;
        shed.finish.boardedFrom = -10.0;
        shed.finish.plinthM     = 0.2;
        shed.finish.timber      = kTimbers[3];
        // On the hillside as it is: a step above the ground at its middle.
        shed.floorHeight = hillside(shed.centre) + 0.4;
        if (fits(shed))
        {
            add(shed);
        }
    }

    /// Takes a building's foundations down below the finished ground.
    void settle(Building& b) const
    {
        const auto around = corners(b.centre, b.halfSize, b.angle);
        double     low    = b.floorHeight;
        for (std::size_t i = 0; i < around.size(); ++i)
        {
            const double h        = check_.height(around.at(i));
            b.finish.ground.at(i) = h - b.floorHeight;
            low                   = std::min(low, h);
        }
        b.foundation = b.floorHeight - low + 1.6;  // coarser terrain far off shows no gap under it
    }

    // ---- Earthworks -----------------------------------------------------------------------------

    /// Calls `at(column, row, plan position)` for the grid's points over a rectangle of the plan.
    template <typename Visit>
    void forPoints(const Vec2d& low, const Vec2d& high, const Visit& visit) const
    {
        const TerrainGridLayout& layout = ground_->layout;
        const SurfaceSpot        s0     = town_.plane.surface(low);
        const SurfaceSpot        s1     = town_.plane.surface(high);
        const Vec2d              a      = ground_->cellAt(s0.z, s0.theta);
        const Vec2d              b      = ground_->cellAt(s1.z, s1.theta);
        const double span = std::remainder(b.x - a.x, static_cast<double>(layout.columns));
        const auto   c0   = static_cast<std::int64_t>(std::floor(std::min(a.x, a.x + span)));
        const auto   c1   = static_cast<std::int64_t>(std::ceil(std::max(a.x, a.x + span)));
        const auto   r0 = static_cast<std::int64_t>(std::max(std::floor(std::min(a.y, b.y)), 0.0));
        const auto   r1 = std::min(static_cast<std::int64_t>(std::ceil(std::max(a.y, b.y))),
                                   static_cast<std::int64_t>(layout.cells));
        const auto   columns = static_cast<std::int64_t>(layout.columns);
        for (std::int64_t r = r0; r <= r1; ++r)
        {
            const auto row = static_cast<std::uint32_t>(r);
            const auto z   = static_cast<double>(ground_->profile[row].x);
            for (std::int64_t c = c0; c <= c1; ++c)
            {
                const auto column = static_cast<std::uint32_t>(((c % columns) + columns) % columns);
                visit(column, row, town_.plane.toPlan(z, layout.theta(column)));
            }
        }
    }

    void raise(std::uint32_t column, std::uint32_t row, const Vec2d& p, double height,
               double weight)
    {
        if (weight <= 0.0 || !open(p, 2.5, 7.0))
        {
            return;  // the shore and the railway keep the ground they have
        }
        const double rise = town_.plane.riseOf(static_cast<double>(ground_->profile[row].y));
        const double was  = ground_->height(column, row) + rise;
        ground_->setHeight(column, row, std::lerp(was, height, weight) - rise);
    }

    void grade(const Pad& pad)
    {
        const Vec2d reach(glm::length(pad.half) + pad.blendM);
        forPoints(pad.centre - reach, pad.centre + reach,
                  [&](std::uint32_t column, std::uint32_t row, const Vec2d& p) {
                      const double d = boxDistance(p, pad.centre, pad.half, pad.angle);
                      raise(column, row, p, pad.height, 1.0 - glm::smoothstep(0.0, pad.blendM, d));
                  });
    }

    void grade(const Strip& strip)
    {
        for (std::size_t i = 0; i + 1 < strip.line.size(); ++i)
        {
            const Vec2d  a = strip.line[i];
            const Vec2d  b = strip.line[i + 1];
            const Vec2d  margin(strip.halfWidth + strip.blendM);
            const double length = std::max(glm::distance(a, b), 1e-9);
            const Vec2d  dir    = (b - a) / length;
            const bool   first  = i == 0;
            const bool   last   = i + 2 == strip.line.size();
            forPoints(glm::min(a, b) - margin, glm::max(a, b) + margin,
                      [&](std::uint32_t column, std::uint32_t row, const Vec2d& p) {
                          // Each piece takes the points abreast of it, so none is moved twice.
                          const double t = glm::dot(p - a, dir);
                          if ((t < 0.0 && !first) || (t >= length && !last))
                          {
                              return;
                          }
                          const double level = std::lerp(strip.height[i], strip.height[i + 1],
                                                         std::clamp(t / length, 0.0, 1.0));
                          const double d     = segmentDistance(p, a, b) - strip.halfWidth;
                          raise(column, row, p, level, 1.0 - glm::smoothstep(0.0, strip.blendM, d));
                      });
        }
    }

    /// Cuts the streets into the hillside, over everything else.
    void gradeStreets()
    {
        for (const Contour& street : streets_)
        {
            Strip strip{
                .line = {}, .height = {}, .halfWidth = street.halfWidth + 0.35, .blendM = kCutM};
            for (int i = street.first; i <= street.last; ++i)
            {
                strip.line.push_back(at(uAt(i), street.v[static_cast<std::size_t>(i)]));
                strip.height.push_back(street.z[static_cast<std::size_t>(i)]);
            }
            gradeAcross(strip);
        }
        for (const Strip& strip : strips_)
        {
            gradeAcross(strip);
        }
        if (hasSquare_)
        {
            grade(pads_.front());  // over the ends of the steps that come up to it
        }
    }

    /// Like grade(), but a point near two pieces of a bend goes by the nearer.
    void gradeAcross(const Strip& strip)
    {
        Vec2d low(std::numeric_limits<double>::max());
        Vec2d high(std::numeric_limits<double>::lowest());
        for (const Vec2d& p : strip.line)
        {
            low  = glm::min(low, p);
            high = glm::max(high, p);
        }
        const Vec2d margin(strip.halfWidth + strip.blendM);
        forPoints(low - margin, high + margin,
                  [&](std::uint32_t column, std::uint32_t row, const Vec2d& p) {
                      double best  = strip.halfWidth + strip.blendM;
                      double level = 0.0;
                      for (std::size_t i = 0; i + 1 < strip.line.size(); ++i)
                      {
                          const Vec2d  a  = strip.line[i];
                          const Vec2d  ab = strip.line[i + 1] - a;
                          const double t  = std::clamp(
                              glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-9), 0.0, 1.0);
                          const double d = glm::length(p - (a + (ab * t)));
                          if (d < best)
                          {
                              best  = d;
                              level = std::lerp(strip.height[i], strip.height[i + 1], t);
                          }
                      }
                      raise(column, row, p, level,
                            1.0 - glm::smoothstep(0.0, strip.blendM, best - strip.halfWidth));
                  });
    }

    // ---- Walls ----------------------------------------------------------------------------------

    /// A run of stonework from a to b with its fill on the side of `inside`.
    void wall(Vec2d a, Vec2d b, double topA, double topB, double footA, double footB,
              const Vec2d& inside, double farM, double parapetM, TopCover cover)
    {
        if (glm::dot(rotate90(b - a), inside) < 0.0)
        {
            std::swap(a, b);
            std::swap(topA, topB);
            std::swap(footA, footB);
        }
        plan_.masonry.push_back({.settlement = index_,
                                 .from       = a,
                                 .to         = b,
                                 .topFrom    = topA,
                                 .topTo      = topB,
                                 .footFrom   = footA,
                                 .footTo     = footB,
                                 .nearM      = 0.0,
                                 .farM       = farM,
                                 .parapetM   = parapetM,
                                 .cover      = cover});
    }

    [[nodiscard]] bool inBuilding(const Vec2d& p, double margin) const
    {
        return std::ranges::any_of(plan_.buildings, [&](const Building& b) {
            return boxDistance(p, b.centre, b.halfSize, b.angle) < margin;
        });
    }

    [[nodiscard]] bool opened(std::size_t k, int side, double u, double slack) const
    {
        return std::ranges::any_of(openings_, [&](const Opening& o) {
            return o.street == k && o.side == side && std::abs(o.u - u) < o.halfM + slack;
        });
    }

    /// Holds up the hillside above each street and the street itself above the slope below, where
    /// no house does.
    void wallStreets()
    {
        for (std::size_t k = 0; k < streets_.size(); ++k)
        {
            for (const int side : {1, -1})
            {
                wallStreet(k, side);
            }
        }
        if (!hasSquare_)
        {
            return;
        }
        // The terrace's great wall, and its returns at either end.
        const double u0    = -kSquareHalfM;
        const double u1    = kSquareHalfM + kChurchLongM;
        const auto   piece = [&](const Vec2d& a, const Vec2d& b, const Vec2d& inside) {
            const double ha = hillside(a);
            const double hb = hillside(b);
            if (std::max(squareZ_ - ha, squareZ_ - hb) < 0.3)
            {
                return;
            }
            wall(a, b, squareZ_ + 0.02, squareZ_ + 0.02, std::min(ha, squareZ_) - 1.5,
                 std::min(hb, squareZ_) - 1.5, inside, 3.2, 0.85, TopCover::FLAGSTONES);
        };
        const int pieces = 9;
        for (int i = 0; i < pieces; ++i)
        {
            const double a = std::lerp(u0, u1, static_cast<double>(i) / pieces);
            const double b = std::lerp(u0, u1, static_cast<double>(i + 1) / pieces);
            piece(at(a, -kSquareDeepM), at(b, -kSquareDeepM), up_);
        }
        for (int i = 0; i < 4; ++i)
        {
            const double a = std::lerp(-kSquareDeepM, -kMainHalfM - 0.6, i / 4.0);
            const double b = std::lerp(-kSquareDeepM, -kMainHalfM - 0.6, (i + 1) / 4.0);
            piece(at(u1, a), at(u1, b), -town_.along);
            // Its near end has the head of the steps in it.
            piece(at(u0, a), at(u0, b), town_.along);
        }
    }

    /// What there is beside a street, at one of the places along it where that is looked at.
    struct Beside
    {
        double u     = 0.0;
        bool   wall  = false;  // it needs one here
        bool   house = false;
    };
    static constexpr double kBesideStepM = 1.5;

    [[nodiscard]] bool alongSquare(const Contour& street, double u) const
    {
        return hasSquare_ && street.main && u > -kSquareHalfM - 0.5 && u < kSquareHalfM + 0.5;
    }

    /// How far from the middle of a street the wall beside it stands. Above the square that is back
    /// at the houses, not along the street.
    [[nodiscard]] double wallOut(const Contour& street, int side, double u) const
    {
        return side > 0 && alongSquare(street, u) ? kSquareBackM : street.halfWidth;
    }

    [[nodiscard]] std::vector<Beside> lookBeside(std::size_t k, int side) const
    {
        const Contour&      street = streets_[k];
        std::vector<Beside> along;
        for (const double u :
             evenSteps(uAt(street.first) + 1.0, uAt(street.last) - 1.0, kBesideStepM))
        {
            const bool terrace = side < 0 && hasSquare_ && street.main && u > -kSquareHalfM - 0.5 &&
                                 u < kSquareHalfM + kChurchLongM + 0.5;
            const double out   = wallOut(street, side, u);
            const Vec2d  probe = beside(street, u, side * (out + 1.1));
            // The ground behind the wall (or below it).
            const double level = check_.height(beside(street, u, side * (out + kCutM + 0.7)));
            const double z     = zOn(street, u);
            const bool   steep = side > 0 ? level - z > 0.4 : z - level > 0.45;
            const bool   house = inBuilding(probe, 0.15);
            along.push_back({.u     = u,
                             .wall  = steep && !terrace && !house && !opened(k, side, u, 0.15) &&
                                      !crossed(probe),
                             .house = house});
        }
        return along;
    }

    void wallStreet(std::size_t k, int side)
    {
        const Contour&            street = streets_[k];
        const std::vector<Beside> along  = lookBeside(k, side);
        for (std::size_t i = 0; i < along.size(); ++i)
        {
            if (!along[i].wall)
            {
                continue;
            }
            std::size_t j = i;
            while (j + 1 < along.size() && along[j + 1].wall && j - i < 4 &&
                   alongSquare(street, along[j + 1].u) == alongSquare(street, along[i].u))
            {
                ++j;
            }
            // Up against the house at either end, or halfway to the next place looked at.
            const bool before = i > 0 && along[i - 1].house;
            const bool after  = j + 1 < along.size() && along[j + 1].house;
            wallPiece(street, side, along[i].u - (before ? 1.2 : 0.5 * kBesideStepM),
                      along[j].u + (after ? 1.2 : 0.5 * kBesideStepM));
            i = j;
        }
    }

    /// One straight piece of the wall above a street (`side` +1) or below it (-1).
    void wallPiece(const Contour& street, int side, double uA, double uB)
    {
        const double zA     = zOn(street, uA);
        const double zB     = zOn(street, uB);
        const Vec2d  inside = uphill(street, 0.5 * (uA + uB));
        // The ground it holds up (or stands on), where the next piece will find it too.
        const double wide  = wallOut(street, side, 0.5 * (uA + uB));
        const auto   level = [&](double u) {
            return check_.height(beside(street, u, side * (wide + kCutM + 0.7)));
        };
        const double levelA = level(uA);
        const double levelB = level(uB);
        if (side > 0)
        {
            const double off = wide + 0.3;
            wall(beside(street, uA, off), beside(street, uB, off),
                 std::max(levelA, zA + 0.2) + 0.12, std::max(levelB, zB + 0.2) + 0.12, zA - 0.8,
                 zB - 0.8, inside, kFillM, 0.0, TopCover::GRASS);
            return;
        }
        const double off     = -(wide + kCutM + 0.25);
        const double drop    = std::max(zA - levelA, zB - levelB);
        const bool   parapet = drop > 1.1;
        wall(beside(street, uA, off), beside(street, uB, off), zA + 0.02, zB + 0.02, levelA - 1.2,
             levelB - 1.2, inside, kFillM + 0.1, parapet && street.main ? 0.75 : 0.0,
             street.main ? TopCover::FLAGSTONES : TopCover::GRASS);
        if (parapet && !street.main)
        {
            const Vec2d in = inside * 0.25;
            plan_.boundaries.push_back({.kind       = BoundaryKind::RAILS,
                                        .settlement = index_,
                                        .from       = beside(street, uA, off) + in,
                                        .to         = beside(street, uB, off) + in,
                                        .fromHeight = zA,
                                        .toHeight   = zB,
                                        .heightM    = 0.95});
        }
    }

    /// Whether a lane or a path other than the street itself runs over a point beside it.
    [[nodiscard]] bool crossed(const Vec2d& p) const
    {
        return std::ranges::any_of(strips_, [&](const Strip& strip) {
            for (std::size_t i = 0; i + 1 < strip.line.size(); ++i)
            {
                if (segmentDistance(p, strip.line[i], strip.line[i + 1]) < strip.halfWidth + 0.6)
                {
                    return true;
                }
            }
            return false;
        });
    }

    // ---- What stands about ----------------------------------------------------------------------

    void furniture(FurnitureKind kind, const Vec2d& p, double angle)
    {
        plan_.furniture.push_back({.kind       = kind,
                                   .settlement = index_,
                                   .position   = p,
                                   .angle      = angle,
                                   .height     = check_.height(p)});
    }

    void lamp(const Vec2d& p)
    {
        if (!check_.dry(p, 1.0) || inBuilding(p, 0.3))
        {
            return;
        }
        plan_.lamps.push_back(p);
        furniture(FurnitureKind::LAMP, p, 0.0);
    }

    void tree(const Vec2d& p, TreeSpecies species, double height)
    {
        if (check_.dry(p, 2.0))
        {
            plan_.trees.push_back({.settlement = index_,
                                   .position   = town_.plane.point(p, check_.height(p)),
                                   .species    = species,
                                   .heightM    = height});
        }
    }

    void prop(PropKind kind, const Vec2d& p, double angle)
    {
        const Vec3d  ground = town_.plane.point(p, check_.height(p));
        const double tint   = random_->uniform();
        plan_.props.push_back(
            {.kind        = kind,
             .position    = ground,
             .orientation = floorOrientation(ground, -angle, town_.plane.alongDirection(p)),
             .tint        = static_cast<float>(tint)});
    }

    void furnishSquare()
    {
        if (!hasSquare_)
        {
            return;
        }
        const double angle = std::atan2(town_.along.y, town_.along.x);
        furniture(FurnitureKind::FOUNTAIN, at(-3.0, -8.2), angle);
        // Limes along the edge of the terrace, benches under them looking out over the lake.
        for (int i = 0; i < 5; ++i)
        {
            const double u    = -17.5 + (8.6 * i);
            const double tall = random_->uniform(6.5, 8.5);
            tree(at(u, -kSquareDeepM + 2.9), TreeSpecies::BROADLEAF, tall);
            if (i < 4)
            {
                const double out = std::atan2(-up_.x, -up_.y);  // people face (sin, cos) of it
                plan_.furniture.push_back({.kind       = FurnitureKind::BENCH,
                                           .settlement = index_,
                                           .position   = at(u + 4.3, -kSquareDeepM + 2.2),
                                           .angle      = facing(up_),
                                           .height     = squareZ_});
                static_cast<void>(out);
            }
        }
        for (const double u : {-16.0, 0.0, 16.0})
        {
            lamp(at(u, -4.4));
        }
        lamp(at(kSquareHalfM + 1.0, -kSquareDeepM + 1.6));
        lamp(at(-kSquareHalfM + 1.5, -kSquareDeepM + 1.6));
        // The cafe, by the houses above the street.
        for (int i = 0; i < 4; ++i)
        {
            const Vec2d table = at(-17.0 + (3.4 * i), kSquareBackM - 1.7);
            prop(PropKind::TABLE, table, 0.0);
            if (i % 2 == 0)
            {
                furniture(FurnitureKind::PARASOL, table + (town_.along * 0.9), angle);
            }
            const int chairs = 2 + static_cast<int>(random_->uniform(0.0, 2.0));
            for (int c = 0; c < chairs; ++c)
            {
                const double turn = random_->uniform(-0.3, 0.3);
                const double a    = (2.0 * kPi * c / chairs) + turn;
                prop(PropKind::CHAIR, table + (Vec2d(std::cos(a), std::sin(a)) * 0.75),
                     a + (0.5 * kPi));
            }
        }
        for (int i = 0; i < 2; ++i)
        {
            furniture(FurnitureKind::STALL, at(9.5 + (5.0 * i), -10.0), facing(up_));
        }
        for (int i = 0; i < 5; ++i)
        {
            const double lean = random_->uniform(-0.12, 0.12);
            furniture(FurnitureKind::BICYCLE, at(13.8 + (0.62 * i), kSquareBackM - 1.3),
                      facing(town_.along) + lean);
        }
        for (const double u : {-6.5, 12.6})
        {
            furniture(FurnitureKind::PLANTER, at(u, kSquareBackM - 0.75), angle);
        }
    }

    void lightStreets()
    {
        for (const Contour& street : streets_)
        {
            const double from = std::max(uAt(street.first) + 8.0, -1.12 * town_.halfLengthM);
            const double to   = std::min(uAt(street.last) - 4.0, 1.12 * town_.halfLengthM);
            int          n    = 0;
            for (const double u : evenSteps(from, to, 25.0))
            {
                const double side = n++ % 2 == 0 ? 1.0 : -1.0;
                if (!hasSquare_ || !street.main || std::abs(u) >= kSquareHalfM + 2.0)
                {
                    lamp(beside(street, u, side * (street.halfWidth - 0.1)));
                }
            }
        }
        for (const Strip& strip : strips_)
        {
            if (strip.line.size() < 3)
            {
                continue;  // steps are lit from the streets at either end
            }
            for (std::size_t i = 4; i < strip.line.size(); i += 7)
            {
                const Vec2d dir = glm::normalize(strip.line[i] - strip.line[i - 1]);
                lamp(strip.line[i] + (rotate90(dir) * (kTrackHalfM + 0.3)));
            }
        }
    }

    /// Whether something planted at p has room.
    [[nodiscard]] bool freeGround(const Vec2d& p, double fromHouses, double fromPaving) const
    {
        return !inBuilding(p, fromHouses) &&
               std::ranges::none_of(
                   plan_.paving,
                   [&](const Paving& paving) { return paving.distance(p) < fromPaving; }) &&
               open(p, 4.0, 9.0);
    }

    void plantGardens()
    {
        // Fruit trees and a few big old ones, wherever there is room for them.
        const double area  = kPi * town_.halfLengthM * town_.halfWidthM;
        const int    tries = static_cast<int>(area / 95.0);
        for (int i = 0; i < tries; ++i)
        {
            const double u    = random_->uniform(-1.1, 1.1) * town_.halfLengthM;
            const double v    = random_->uniform(-1.1, 1.1) * town_.halfWidthM;
            const double tall = random_->uniform();
            const double size = random_->uniform();
            const Vec2d  p    = at(u, v);
            const double r    = reach(p);
            if (r > 1.12)
            {
                continue;
            }
            const bool big = tall < 0.16 && r > 0.25;
            if (freeGround(p, big ? 5.0 : 2.4, big ? 2.5 : 1.4) && treesNear(p) > (big ? 8.0 : 5.0))
            {
                tree(p, big && tall < 0.05 ? TreeSpecies::CONIFER : TreeSpecies::BROADLEAF,
                     big ? std::lerp(10.0, 15.0, size) : std::lerp(3.6, 6.2, size));
            }
        }
        plantOrchards();
        const std::size_t houses = plan_.buildings.size();
        for (std::size_t i = 0; i < houses; ++i)
        {
            garden(plan_.buildings[i]);
        }
    }

    /// Old fruit trees standing in the meadows: here in rows, there one by itself, with a few big
    /// ones that were left for their shade.
    void plantOrchards()
    {
        if (!town_.landmark)
        {
            return;
        }
        const double apart = 9.5;
        const int    rows  = static_cast<int>(2.2 * kMeadowLong * town_.halfLengthM / apart);
        const int    deep  = static_cast<int>(2.2 * kMeadowWide * town_.halfWidthM / apart);
        for (int i = 0; i < rows; ++i)
        {
            for (int j = 0; j < deep; ++j)
            {
                const double u    = ((i - (0.5 * rows)) * apart) - (0.75 * town_.halfLengthM);
                const double v    = ((j - (0.5 * deep)) * apart) - (1.15 * town_.halfWidthM);
                const double du   = random_->uniform(-1.3, 1.3);
                const double dv   = random_->uniform(-1.3, 1.3);
                const double here = random_->uniform();
                const double size = random_->uniform();
                const Vec2d  p    = at(u + du, v + dv);
                if (meadow(p) < 1.0 || reach(p) < 1.05 || inGlade(p) || !freeGround(p, 7.0, 3.5))
                {
                    continue;
                }
                // Orchards in some parts of it, open grass in the rest.
                const double patch =
                    std::sin((u * 0.031) + wobble1_) * std::sin((v * 0.043) + wobble2_);
                if (here < (patch > 0.25 ? 0.8 : 0.025))
                {
                    tree(p, TreeSpecies::BROADLEAF, std::lerp(4.2, 6.8, size));
                }
                else if (here > 0.992)
                {
                    tree(p, TreeSpecies::BROADLEAF, std::lerp(11.0, 16.0, size));
                }
            }
        }
    }

    /// Whether the habitat's file keeps this spot open, for a view.
    [[nodiscard]] bool inGlade(const Vec2d& p) const
    {
        const LandBand&   band = site_.geometry->band(town_.valley);
        const SurfaceSpot spot = town_.plane.surface(p);
        const Vec2d       here = band.toPlan(spot.z, spot.theta);
        return std::ranges::any_of(
            site_.geometry->spec().terrain.glades, [&](const GladeSpec& glade) {
                return glade.band == town_.valley &&
                       std::hypot(here.x - glade.acrossM, band.alongGap(glade.alongM, here.y)) <
                           glade.radiusM;
            });
    }

    [[nodiscard]] double treesNear(const Vec2d& p) const
    {
        const Vec3d here = town_.plane.point(p, 0.0);
        double      best = 100.0;
        for (const StandingTree& t : plan_.trees)
        {
            best = std::min(best, glm::distance(t.position, here));
        }
        return best;
    }

    /// Hedges and fences round a house's plot, and what grows and stands in it.
    void garden(const Building& b)
    {
        if ((b.use != BuildingUse::HOUSE && b.use != BuildingUse::SHOP) || b.frontSide < 0)
        {
            return;
        }
        const Vec2d  x(std::cos(b.angle), std::sin(b.angle));
        const Vec2d  y      = rotate90(x);  // away from the street
        const double r      = reach(b.centre);
        const double kindOf = random_->uniform();
        const double deep   = random_->uniform(5.0, 9.0);
        const double wide   = b.halfSize.x + random_->uniform(1.6, 3.8);
        const auto   kind   = kindOf < 0.5 ? BoundaryKind::HEDGE : BoundaryKind::PICKETS;
        const double high   = kind == BoundaryKind::HEDGE ? random_->uniform(0.9, 1.5) : 0.9;
        const auto   local  = [&](double px, double py) { return b.centre + (x * px) + (y * py); };
        if (r > 0.3)
        {
            const double back = b.halfSize.y + deep;
            const double near = -b.halfSize.y + 0.8;
            boundary(local(-wide, near), local(-wide, back), kind, high);
            boundary(local(-wide, back), local(wide, back), kind, high);
            boundary(local(wide, back), local(wide, near), kind, high);
        }
        const double spot = random_->uniform(-0.6, 0.6) * b.halfSize.x;
        const Vec2d  bed  = local(spot, b.halfSize.y + 3.4);
        if (random_->uniform() < 0.55 && freeGround(bed, 1.6, 1.6))
        {
            furniture(FurnitureKind::VEGETABLES, bed, b.angle);
        }
        else if (random_->uniform() < 0.3 && freeGround(bed, 1.8, 1.6))
        {
            furniture(FurnitureKind::LAUNDRY, bed, b.angle + 0.2);
        }
        const double by = random_->uniform();
        if (by < 0.2)
        {
            const Vec2d wood = local(-b.halfSize.x - 0.42, 0.25 * b.halfSize.y);
            if (freeGround(wood, 0.05, 0.4))
            {
                furniture(FurnitureKind::WOODPILE, wood, b.angle + (0.5 * kPi));
            }
        }
        else if (by < 0.38)
        {
            const Vec2d door = local(0.62 * b.halfSize.x, -b.halfSize.y - 0.32);
            plan_.furniture.push_back(
                {.kind       = by < 0.33 ? FurnitureKind::BICYCLE : FurnitureKind::HANDCART,
                 .settlement = index_,
                 .position   = door,
                 .angle      = by < 0.33 ? b.angle : b.angle + 0.3,
                 .height     = check_.height(door)});
        }
    }

    /// A hedge or a fence along a line, in pieces that follow the ground, wherever it has room.
    void boundary(const Vec2d& a, const Vec2d& b, BoundaryKind kind, double height)
    {
        const double length = glm::distance(a, b);
        const int    pieces = std::max(1, static_cast<int>(std::lround(length / 3.0)));
        for (int i = 0; i < pieces; ++i)
        {
            const Vec2d p = glm::mix(a, b, static_cast<double>(i) / pieces);
            const Vec2d q = glm::mix(a, b, static_cast<double>(i + 1) / pieces);
            if (!freeGround(p, 0.4, 0.5) || !freeGround(q, 0.4, 0.5) ||
                !freeGround(0.5 * (p + q), 0.4, 0.5) || nearWall(0.5 * (p + q)))
            {
                continue;
            }
            plan_.boundaries.push_back({.kind       = kind,
                                        .settlement = index_,
                                        .from       = p,
                                        .to         = q,
                                        .fromHeight = check_.height(p),
                                        .toHeight   = check_.height(q),
                                        .heightM    = height});
        }
    }

    /// Whether p is on a retaining wall or its fill.
    [[nodiscard]] bool nearWall(const Vec2d& p) const
    {
        return std::ranges::any_of(plan_.masonry, [&](const Masonry& m) {
            const Vec2d  dir = glm::normalize(m.to - m.from);
            const double t   = glm::dot(p - m.from, dir);
            const double s   = glm::dot(p - m.from, rotate90(dir));
            return t > -0.4 && t < glm::distance(m.from, m.to) + 0.4 && s > m.nearM - 0.4 &&
                   s < m.farM + 0.3;
        });
    }

    /// The landing: a jetty with boats along it, a boathouse, boats drawn up on the shore.
    void layLanding()
    {
        if (!shore_)
        {
            return;
        }
        const Vec2d  shore = *shore_;
        const Vec2d  side  = rotate90(toWater_);
        const double water = check_.waterLevel();
        const Vec2d  root  = shore - (toWater_ * 1.8);
        const Vec2d  end   = shore + (toWater_ * 17.0);
        plan_.jetties.push_back({.settlement = index_,
                                 .from       = root,
                                 .to         = end,
                                 .deckM      = water + 0.62,
                                 .halfWidth  = 0.85});
        plan_.jetties.push_back({.settlement = index_,
                                 .from       = end - (toWater_ * 0.9) - (side * 0.8),
                                 .to         = end - (toWater_ * 0.9) + (side * 6.5),
                                 .deckM      = water + 0.62,
                                 .halfWidth  = 0.8});
        const auto afloat = [&](const Vec2d& p, double angle) {
            plan_.furniture.push_back({.kind       = FurnitureKind::ROWING_BOAT,
                                       .settlement = index_,
                                       .position   = p,
                                       .angle      = angle,
                                       .height     = water - 0.12});
        };
        const double out = std::atan2(toWater_.y, toWater_.x) - (0.5 * kPi);  // bow to the water
        for (int i = 0; i < 5; ++i)
        {
            const double swing = random_->uniform(-0.14, 0.14);
            const double drift = random_->uniform(-0.4, 0.4);
            const double which = i % 2 == 0 ? 1.0 : -1.0;
            afloat(shore + (toWater_ * (5.2 + (2.9 * i) + drift)) + (side * (which * 1.75)),
                   out + swing);
        }
        for (int i = 0; i < 2; ++i)
        {
            const Vec2d  p     = shore - (toWater_ * 1.6) - (side * (3.0 + (2.3 * i)));
            const double swing = random_->uniform(-0.2, 0.2);
            furniture(FurnitureKind::ROWING_BOAT, p, out + swing);
        }
        // The boathouse, half over the water, its open end to the lake.
        Building house;
        house.use                = BuildingUse::BOATHOUSE;
        house.settlement         = index_;
        house.centre             = shore + (side * 11.0) + (toWater_ * 1.5);
        house.halfSize           = Vec2d(3.1, 5.4);
        house.angle              = facing(-toWater_);
        house.floorHeight        = water + 0.7;
        house.foundation         = 2.4;
        house.storeys            = 1;
        house.storeyHeightM      = 2.7;
        house.roof               = RoofKind::GABLE;
        house.roofPitchDeg       = 38.0;
        house.roofColour         = 5;
        house.seed               = static_cast<std::uint32_t>(random_->next());
        house.finish.detailed    = true;
        house.finish.ridgeAcross = true;
        house.finish.cover       = RoofCover::SHINGLE;
        house.finish.eaveM       = 0.6;
        house.finish.vergeM      = 0.7;
        house.finish.boardedFrom = -10.0;
        house.finish.chimneys    = 0;
        house.finish.plinthM     = 0.0;
        house.finish.timber      = kTimbers[1];
        const auto around        = corners(house.centre, house.halfSize, house.angle);
        for (std::size_t i = 0; i < around.size(); ++i)
        {
            house.finish.ground.at(i) =
                std::max(check_.height(around.at(i)), water - 1.0) - house.floorHeight;
        }
        plan_.buildings.push_back(house);
        if (quay_)
        {
            const Vec2d  quay  = *quay_;
            const double angle = std::atan2(side.y, side.x);
            plan_.paving.push_back({.box   = true,
                                    .a     = quay + (toWater_ * 5.2),
                                    .b     = Vec2d(9.0, 3.6),
                                    .angle = angle,
                                    .style = 255});
            lamp(quay + (toWater_ * 7.4) + (side * 2.0));
            lamp(quay + (toWater_ * 4.0) - (side * 7.5));
            for (const double s : {-5.0, 4.6})
            {
                furniture(FurnitureKind::BENCH, quay + (toWater_ * 2.6) + (side * s),
                          facing(-toWater_));
            }
        }
    }

    /// Whether one could work between rows of vines here: the row about level, the slope under it
    /// steady, and no crag anywhere along it.
    [[nodiscard]] bool evenSlope(const Vec2d& p, const Vec2d& q) const
    {
        const Vec2d along = glm::normalize(q - p);
        const Vec2d up(-along.y, along.x);
        double      least = 1e9;
        double      most  = -1e9;
        for (const double t : {0.0, 0.25, 0.5, 0.75, 1.0})
        {
            const Vec2d  at = glm::mix(p, q, t);
            const double rise =
                (check_.height(at + (up * 2.0)) - check_.height(at - (up * 2.0))) / 4.0;
            const double lean =
                (check_.height(at + (along * 1.2)) - check_.height(at - (along * 1.2))) / 2.4;
            least = std::min(least, rise);
            most  = std::max(most, rise);
            if (std::abs(rise) > 0.62 || std::abs(lean) > 0.34)
            {
                return false;
            }
        }
        return most - least < 0.40;
    }

    /// Terraces of vines on the flank of the town that catches the sun.
    void plantVines()
    {
        if (slope_ < 0.14)
        {
            return;
        }
        const Contour& main = streets_[main_];
        // Beyond the end of the streets, the way the main street runs out of town.
        for (const double end : {1.0, -1.0})
        {
            const double from = (end > 0.0 ? 0.92 : -0.92) * town_.halfLengthM;
            int          rows = 0;
            for (int r = 0; r < 9; ++r)
            {
                const double off = 8.0 + (4.6 * r);
                bool         any = false;
                for (int i = 0; i < 16; ++i)
                {
                    const double ua = from + (end * 5.5 * i);
                    const double ub = from + (end * 5.5 * (i + 1));
                    const Vec2d  p  = beside(main, ua, off);
                    const Vec2d  q  = beside(main, ub, off);
                    if (std::abs(ub) > fieldU_ - 30.0 || !freeGround(p, 7.0, 4.0) ||
                        !freeGround(q, 7.0, 4.0) || treesNear(p) < 3.0 || !evenSlope(p, q))
                    {
                        continue;
                    }
                    plan_.boundaries.push_back({.kind       = BoundaryKind::VINES,
                                                .settlement = index_,
                                                .from       = p,
                                                .to         = q,
                                                .fromHeight = check_.height(p),
                                                .toHeight   = check_.height(q),
                                                .heightM    = 1.7});
                    tended_.push_back(0.5 * (p + q));
                    any = true;
                }
                rows += any ? 1 : 0;
            }
            if (rows >= 5)
            {
                return;  // one slope of them is enough
            }
        }
    }

    // ---- The ground map -------------------------------------------------------------------------

    /// The corners of all that the ground map has to hold.
    [[nodiscard]] std::pair<Vec2d, Vec2d> mapReach() const
    {
        Vec2d      low(std::numeric_limits<double>::max());
        Vec2d      high(std::numeric_limits<double>::lowest());
        const auto take = [&](const Vec2d& p) {
            low  = glm::min(low, p);
            high = glm::max(high, p);
        };
        for (const double su : {-1.0, 1.0})
        {
            for (const double sv : {-1.0, 1.0})
            {
                take(at(su * 1.2 * town_.halfLengthM, sv * 1.2 * town_.halfWidthM));
                if (town_.landmark)
                {
                    take(at(((su * 1.15 * kMeadowLong) - 0.75) * town_.halfLengthM,
                            ((sv * 1.15 * kMeadowWide) - 1.15) * town_.halfWidthM));
                }
            }
        }
        for (const Paving& paving : plan_.paving)
        {
            take(paving.reachMin());
            take(paving.reachMax());
        }
        return {low - kMapMarginM, high + kMapMarginM};
    }

    [[nodiscard]] GroundMap paintGround()
    {
        for (const Building& b : plan_.buildings)
        {
            if (b.use != BuildingUse::BOATHOUSE)
            {
                plan_.paving.push_back({.box   = true,
                                        .a     = b.centre,
                                        .b     = b.halfSize + Vec2d(0.5),
                                        .angle = b.angle,
                                        .style = 255});
            }
        }
        GroundMap map;
        const auto [low, high] = mapReach();
        map.origin             = glm::floor(low);
        map.width              = static_cast<std::uint32_t>(std::ceil(high.x - map.origin.x));
        map.height             = static_cast<std::uint32_t>(std::ceil(high.y - map.origin.y));
        const std::size_t         count = static_cast<std::size_t>(map.width) * map.height;
        std::vector<float>        nearest(count, static_cast<float>(kBuiltReachM));
        std::vector<std::uint8_t> style(count, 0);
        std::vector<float>        light(count, 0.0F);
        std::vector<float>        tended(count, 0.0F);
        const auto over = [&](const Vec2d& from, const Vec2d& to, const auto& paint) {
            const auto x0 =
                static_cast<std::uint32_t>(std::clamp(from.x - map.origin.x, 0.0, map.width - 1.0));
            const auto x1 =
                static_cast<std::uint32_t>(std::clamp(to.x - map.origin.x, 0.0, map.width - 1.0));
            const auto y0 = static_cast<std::uint32_t>(
                std::clamp(from.y - map.origin.y, 0.0, map.height - 1.0));
            const auto y1 =
                static_cast<std::uint32_t>(std::clamp(to.y - map.origin.y, 0.0, map.height - 1.0));
            for (std::uint32_t y = y0; y <= y1; ++y)
            {
                for (std::uint32_t x = x0; x <= x1; ++x)
                {
                    paint((static_cast<std::size_t>(y) * map.width) + x,
                          map.origin + Vec2d(x, y) + 0.5);
                }
            }
        };
        for (const Paving& paving : plan_.paving)
        {
            over(paving.reachMin() - Vec2d(kBuiltReachM), paving.reachMax() + Vec2d(kBuiltReachM),
                 [&](std::size_t i, const Vec2d& p) {
                     const auto d = static_cast<float>(paving.distance(p));
                     if (d < nearest[i])
                     {
                         nearest[i] = d;
                         style[i]   = paving.style;
                     }
                 });
        }
        for (const Vec2d& spot : plan_.lamps)
        {
            over(spot - Vec2d(kLampRangeM), spot + Vec2d(kLampRangeM),
                 [&](std::size_t i, const Vec2d& p) {
                     const Vec2d d = p - spot;
                     light[i] += static_cast<float>(std::exp(-glm::dot(d, d) / (2.0 * 4.5 * 4.5)));
                 });
        }
        for (const Vec2d& spot : tended_)
        {
            over(spot - Vec2d(9.0), spot + Vec2d(9.0), [&](std::size_t i, const Vec2d& p) {
                tended[i] = std::max(
                    tended[i],
                    static_cast<float>(1.0 - glm::smoothstep(4.0, 9.0, glm::distance(p, spot))));
            });
        }
        map.texels.resize(count * 4);
        constexpr double kRange = 0.5 * kGroundMapDistanceRange;
        for (std::uint32_t y = 0; y < map.height; ++y)
        {
            for (std::uint32_t x = 0; x < map.width; ++x)
            {
                const std::size_t i = (static_cast<std::size_t>(y) * map.width) + x;
                const Vec2d       p = map.origin + Vec2d(x, y) + 0.5;
                const auto        d = static_cast<double>(nearest[i]);
                // Mown and gardened round the paving and wherever someone tends it; the rest of the
                // town's land is meadow, long grass and what rock comes through it.
                const double within = 1.0 - glm::smoothstep(0.95, 1.15, reach(p));
                const double built  = std::max(
                    {1.0 - glm::smoothstep(0.12 * kBuiltReachM, 0.36 * kBuiltReachM, d),
                     static_cast<double>(tended[i]), kMeadowMark * std::max(within, meadow(p))});
                map.texels[(i * 4) + 0] = toByte((d + kRange) / (2.0 * kRange));
                map.texels[(i * 4) + 1] = style[i];
                map.texels[(i * 4) + 2] = toByte(built);
                map.texels[(i * 4) + 3] = toByte(0.9 * static_cast<double>(light[i]));
            }
        }
        return map;
    }

    Site                 site_;
    HillTownSite         town_;
    const KeepClear*     keepClear_;
    TerrainGrid*         ground_;
    std::size_t          index_;
    SplitMix64*          random_;
    GroundCheck          check_;
    Vec2d                up_{0.0};        // up the hill, on the plan
    double               slope_   = 0.0;  // how steeply
    double               tilt_    = 0.0;
    double               wobble1_ = 0.0;
    double               wobble2_ = 0.0;
    std::vector<double>  natural_;
    double               fieldU_       = 0.0;
    double               fieldV_       = 0.0;
    int                  fieldColumns_ = 0;
    int                  fieldRows_    = 0;
    int                  middle_       = 0;  // the lattice's step at u = 0
    int                  steps_        = 0;
    std::vector<Contour> streets_;  // up the hill, the lowest first
    std::size_t          main_      = 0;
    bool                 hasSquare_ = false;
    double               squareZ_   = 0.0;
    std::vector<Pad>     pads_;
    std::vector<Strip>   strips_;
    std::vector<Opening> openings_;
    std::optional<Vec2d> shore_;
    std::optional<Vec2d> quay_;
    std::optional<Vec2d> station_;
    Vec2d                toWater_{0.0};
    std::vector<Vec2d>   tended_;
    TownPlan             plan_;
};

}  // namespace

std::optional<HillTown> buildHillTown(const Site& site, const HillTownSite& town,
                                      const KeepClear& keepClear, TerrainGrid& ground,
                                      std::size_t index, SplitMix64& random)
{
    return HillTownBuilder(site, town, keepClear, ground, index, random).build();
}

void finishFarm(Building& building, const GroundCheck& check)
{
    SplitMix64 random(hashSeed(building.seed, 0xFA21));
    if (building.use == BuildingUse::BARN)
    {
        building.finish.detailed    = true;
        building.finish.ridgeAcross = building.halfSize.y > building.halfSize.x;
        building.finish.boardedFrom = random.uniform(1.0, 2.6);
        building.finish.wall        = plaster(random);
        building.finish.timber      = kTimbers.at(random.next() % kTimbers.size());
        building.finish.eaveM       = 0.9;
        building.finish.vergeM      = 0.7;
        building.finish.chimneys    = 0;
        building.roofColour         = tiles(random);
    }
    else
    {
        const bool chalet = random.uniform() < 0.6;
        finishHouse(building, chalet ? HouseKind::CHALET : HouseKind::TOWNHOUSE, 0, random);
        building.finish.ridgeAcross = building.halfSize.y > building.halfSize.x;
    }
    const auto around = corners(building.centre, building.halfSize, building.angle);
    for (std::size_t i = 0; i < around.size(); ++i)
    {
        building.finish.ground.at(i) = check.height(around.at(i)) - building.floorHeight;
    }
}

double railwayDistance(const HabitatSpec& spec, const LandBand& band, const Vec2d& plan)
{
    const RailwaySpec* railway = railwayOn(spec, band.index);
    double             best    = 1.0e9;
    if (railway == nullptr)
    {
        return best;
    }
    const std::vector<PlanStop>& route = railway->route;
    for (std::size_t i = 0; i < route.size(); ++i)
    {
        // Each point in the turn of the band nearest the one asked about; the route closes on
        // itself.
        const PlanStop& a = route[i];
        const PlanStop& b = route[(i + 1) % route.size()];
        const Vec2d     from(a.acrossM, band.alongGap(plan.y, a.alongM));
        const Vec2d     to(b.acrossM, from.y + band.alongGap(a.alongM, b.alongM));
        best = std::min(best, segmentDistance(Vec2d(plan.x, 0.0), from, to));
    }
    return best;
}

}  // namespace StarshipSimulator::planning
