#include "StarshipSimulator/core/habitat/Landscape.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/SimplexNoise.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kBankWidthM       = 5.0;   // from the waterline up to the floodplain
constexpr double kShelfM           = 12.0;  // from the waterline down to full depth
constexpr double kDropOffM         = 95.0;  // and on down to the bottom of a deep lake
constexpr double kPlainHeightM     = 0.35;  // floodplain above the datum
constexpr double kMeanderWaveM     = 2600.0;
constexpr double kWoodsFeatureM    = 620.0;
constexpr int    kWoodsOctaves     = 4;
constexpr double kWoodsSoftness    = 0.06;  // noise range over which woods thin out
constexpr int    kCalibrationCount = 4096;
constexpr double kRiverTableStepM  = 4.0;

double wrapAngle(double angle)
{
    const double wrapped = std::fmod(angle, 2.0 * kPi);
    return wrapped < 0.0 ? wrapped + (2.0 * kPi) : wrapped;
}

/// Signed distance to a capsule whose radius runs from r0 to r1 along it.
double strokeDistance(const PlanStroke& stroke, const Vec2d& p)
{
    const Vec2d  from(stroke.x0, stroke.y0);
    const Vec2d  span   = Vec2d(stroke.x1, stroke.y1) - from;
    const double length = glm::dot(span, span);
    const double t = length > 1e-9 ? std::clamp(glm::dot(p - from, span) / length, 0.0, 1.0) : 0.0;
    return glm::distance(p, from + (span * t)) - std::lerp(stroke.r0, stroke.r1, t);
}

/// The strokes of a shape run together, the corners between them rounded over `roundM`.
double strokesDistance(const std::vector<PlanStroke>& strokes, const Vec2d& p, double roundM)
{
    double best = 1e9;
    for (const PlanStroke& stroke : strokes)
    {
        const double d = strokeDistance(stroke, p);
        const double h = std::clamp(0.5 + (0.5 * (best - d) / roundM), 0.0, 1.0);
        best           = std::lerp(best, d, h) - (roundM * h * (1.0 - h));
    }
    return best;
}

double angularDistance(double a, double b)
{
    return std::abs(std::remainder(a - b, 2.0 * kPi));
}

/// The line down the middle of a drawn lake, from one end along its band to the other: the ends of
/// its strokes of water, in order.
std::vector<Vec2d> spineOf(const LakeSpec& lake)
{
    std::vector<Vec2d> points;
    for (const PlanStroke& stroke : lake.water)
    {
        points.emplace_back(stroke.x0, stroke.y0);
        points.emplace_back(stroke.x1, stroke.y1);
    }
    std::ranges::sort(points, {}, &Vec2d::y);
    return points;
}

/// Where that line is across the band at a distance along it, holding on straight past its ends.
double spineAt(const std::vector<Vec2d>& spine, double along)
{
    if (along <= spine.front().y)
    {
        return spine.front().x;
    }
    for (std::size_t i = 1; i < spine.size(); ++i)
    {
        if (along <= spine[i].y)
        {
            const double span = std::max(spine[i].y - spine[i - 1].y, 1e-6);
            return std::lerp(spine[i - 1].x, spine[i].x, (along - spine[i - 1].y) / span);
        }
    }
    return spine.back().x;
}

/// The same line with its corners rounded off. Where the lake lies across the band, the line would
/// otherwise jump from one side of it to the other.
double spineAcross(const std::vector<Vec2d>& spine, double along, double scale)
{
    constexpr int kSamples = 8;  // to each side
    const double  reachM   = 200.0 * scale;
    double        sum      = 0.0;
    double        weights  = 0.0;
    for (int i = -kSamples; i <= kSamples; ++i)
    {
        const double off    = static_cast<double>(i) / (kSamples + 1);
        const double weight = 1.0 - (off * off);
        sum += weight * spineAt(spine, along + (off * reachM));
        weights += weight;
    }
    return sum / weights;
}

/// How a drawn lake compares with the big ones: 1 for those, less for a pond, whose corners are
/// rounder and whose bays are smaller in the same measure.
double lakeScale(const LakeSpec& lake)
{
    constexpr double kFullSizeM = 180.0;  // from its middle to its nearer edge
    Vec2d            reach(0.0);
    for (const PlanStroke& s : lake.water)
    {
        reach = glm::max(reach, glm::max(glm::abs(Vec2d(s.x0, s.y0)) + s.r0,
                                         glm::abs(Vec2d(s.x1, s.y1)) + s.r1));
    }
    return std::clamp(std::min(reach.x, reach.y) / kFullSizeM, 0.08, 1.0);
}

}  // namespace

double drawnLakeDistance(const LakeSpec& lake, const Vec2d& local)
{
    const double scale = lakeScale(lake);
    double       shore = strokesDistance(lake.water, local, 60.0 * scale);
    if (!lake.islands.empty())
    {
        shore = std::max(shore, -strokesDistance(lake.islands, local, 18.0 * scale));
    }
    return shore;
}

Landscape::Landscape(const TerrainSpec& terrain, const LandscapeFrame& frame)
  : frame_(frame), meander_(hashSeed(terrain.seed, 4)), woods_(hashSeed(terrain.seed, 3))
{
    if (frame.around)
    {
        planAround(terrain);
        return;
    }
    drawnLakes_                = terrain.lakes;
    deepestM_                  = std::max(terrain.lakeDepthM, kWaterDepthM);
    floodplainM_               = std::min(terrain.floodplainM, kFloodplainM);
    const double landHalfWidth = ((0.5 * frame.stripAngle) - frame.windowHalfAngle) * frame.radiusM;
    const double margin        = std::max(0.2 * landHalfWidth, 30.0);  // water keeps off walkways
    const double floorLength   = frame.floorZMax - frame.floorZMin;
    const double endMargin     = std::max(0.03 * floorLength, 2.0 * kShelfM);
    riverZMin_                 = frame.floorZMin + endMargin;
    riverZMax_                 = frame.floorZMax - endMargin;

    // Rivers swing across the middle of each valley, never closer to the windows than the margin.
    const double halfWidth = 0.5 * terrain.riverWidthM;
    meanderM_              = std::clamp(0.3 * landHalfWidth, 0.0, 700.0);
    meanderM_ =
        std::min(meanderM_, std::max(0.0, landHalfWidth - margin - halfWidth - floodplainM_));
    if (halfWidth > 0.0 && landHalfWidth - margin - meanderM_ > halfWidth &&
        riverZMax_ > riverZMin_)
    {
        riverHalfWidthM_ = halfWidth;
    }

    // Tabulate the rivers' courses: the meander noise is too slow to evaluate per sample.
    if (hasRivers())
    {
        riverTableStep_ = kRiverTableStepM;
        const auto count =
            static_cast<std::size_t>(std::ceil((riverZMax_ - riverZMin_) / riverTableStep_)) + 1;
        riverTable_.resize(static_cast<std::size_t>(frame.stripCount));
        for (int valley = 0; valley < frame.stripCount; ++valley)
        {
            auto& table = riverTable_[static_cast<std::size_t>(valley)];
            table.resize(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                const double z     = riverZMin_ + (static_cast<double>(i) * riverTableStep_);
                const double slope = (courseAngle(valley, z + 2.0) - courseAngle(valley, z - 2.0)) /
                                     4.0 * frame.radiusM;
                table[i]           = Vec2d(courseAngle(valley, z), slope);
            }
        }
    }

    // Lakes: those drawn in the file, and in the valleys without any, some spread along the river.
    placeDrawnLakes(terrain);
    for (int valley = 0; valley < frame.stripCount; ++valley)
    {
        if (std::ranges::find(drawnLakes_, valley, &LakeSpec::band) == drawnLakes_.end())
        {
            placeLakesByChance(terrain, valley);
        }
    }

    // Woods: the noise level above which about forestCover of the floor lies.
    std::vector<double> samples;
    samples.reserve(kCalibrationCount);
    SplitMix64 random(hashSeed(terrain.seed, 5));
    for (int i = 0; i < kCalibrationCount; ++i)
    {
        const double z     = random.uniform(frame.floorZMin, frame.floorZMax);
        const double theta = random.uniform(0.0, 2.0 * kPi);
        const Vec3d  p(frame.radiusM * std::cos(theta), frame.radiusM * std::sin(theta), z);
        samples.push_back(woods_.fbm(p / kWoodsFeatureM, kWoodsOctaves));
    }
    const double cover = std::clamp(terrain.forestCover, 0.0, 1.0);
    const auto   index = static_cast<std::size_t>(
        std::clamp((1.0 - cover) * (kCalibrationCount - 1), 0.0, kCalibrationCount - 1.0));
    std::ranges::nth_element(samples, samples.begin() + static_cast<std::ptrdiff_t>(index));
    woodsThreshold_ = cover <= 0.0 ? 10.0 : samples[index];
}

void Landscape::placeLakesByChance(const TerrainSpec& terrain, int valley)
{
    const double landHalfWidth =
        ((0.5 * frame_.stripAngle) - frame_.windowHalfAngle) * frame_.radiusM;
    const double margin  = std::max(0.2 * landHalfWidth, 30.0);
    const double middle  = (valley + 0.5) * frame_.stripAngle;
    const int    count   = terrain.lakesPerValley;
    const double segment = (riverZMax_ - riverZMin_) / std::max(count, 1);
    SplitMix64   random(hashSeed(terrain.seed, 100 + static_cast<std::uint64_t>(valley)));
    for (int i = 0; i < count; ++i)
    {
        Lake lake;
        lake.valley = valley;
        lake.z      = riverZMin_ + (segment * (i + random.uniform(0.2, 0.8)));
        lake.theta  = hasRivers()
                          ? riverAngle(valley, lake.z)
                          : middle + (random.uniform(-0.3, 0.3) * meanderM_ / frame_.radiusM);
        const double offCentre = angularDistance(lake.theta, middle) * frame_.radiusM;
        const double room      = landHalfWidth - margin - offCentre;
        lake.halfWidthM        = std::min(terrain.lakeRadiusM * random.uniform(0.7, 1.2), room);
        lake.halfLengthM = std::min(lake.halfWidthM * random.uniform(1.3, 2.4), 0.45 * segment);
        if (lake.halfWidthM >= 5.0 && lake.halfLengthM >= 5.0)
        {
            lakes_.push_back(lake);
        }
    }
}

int Landscape::valleyAt(double theta) const
{
    const int valley = static_cast<int>(std::floor(wrapAngle(theta) / frame_.stripAngle));
    return std::clamp(valley, 0, frame_.stripCount - 1);
}

double Landscape::riverAngle(int valley, double z) const
{
    if (riverTable_.empty())
    {
        return meanderAngle(valley, z);
    }
    const auto&  table = riverTable_[static_cast<std::size_t>(valley)];
    const double t =
        std::clamp((z - riverZMin_) / riverTableStep_, 0.0, static_cast<double>(table.size() - 1));
    const auto i = std::min(static_cast<std::size_t>(t), table.size() - 2);
    return std::lerp(table[i].x, table[i + 1].x, t - static_cast<double>(i));
}

double Landscape::courseAngle(int valley, double z) const
{
    const double middle = (valley + 0.5) * frame_.stripAngle;
    double       across = (meanderAngle(valley, z) - middle) * frame_.radiusM;
    bool         led    = false;
    for (const LakeSpec& lake : drawnLakes_)
    {
        if (lake.band != valley || lake.water.empty())
        {
            continue;
        }
        const double             scale = lakeScale(lake);
        const std::vector<Vec2d> spine = spineOf(lake);
        const double             along = z - lake.alongM;
        const double away = std::max({0.0, spine.front().y - along, along - spine.back().y});
        across            = std::lerp(
            lake.acrossM + spineAcross(spine, along, scale), across,
            glm::smoothstep(100.0 * scale,
                            std::min(1700.0, 0.4 * (frame_.floorZMax - frame_.floorZMin)), away));
        led = true;
    }
    return led ? middle + (across / frame_.radiusM) : meanderAngle(valley, z);
}

double Landscape::meanderAngle(int valley, double z) const
{
    const double v     = static_cast<double>(valley) * 7.3;
    const double swing = meander_.sample(Vec3d(z / kMeanderWaveM, v, 0.5)) +
                         (0.35 * meander_.sample(Vec3d(z / (0.37 * kMeanderWaveM), v, 4.5)));
    return ((valley + 0.5) * frame_.stripAngle) + (swing / 1.35 * meanderM_ / frame_.radiusM);
}

double Landscape::riverDistance(int valley, double z, double theta) const
{
    const double zc    = std::clamp(z, riverZMin_, riverZMax_);
    const double along = z - zc;  // beyond the river's ends: rounded ends
    const auto&  table = riverTable_[static_cast<std::size_t>(valley)];
    const double t     = (zc - riverZMin_) / riverTableStep_;
    const auto   i     = std::min(static_cast<std::size_t>(t), table.size() - 2);
    const Vec2d  here  = glm::mix(table[i], table[i + 1], t - static_cast<double>(i));
    // Distance across the channel, corrected for the channel's slant where it swings.
    const double across =
        angularDistance(theta, here.x) * frame_.radiusM / std::sqrt(1.0 + (here.y * here.y));
    return std::hypot(across, along) - riverHalfWidthM_;
}

double Landscape::lakeDistance(const Lake& lake, double z, double theta) const
{
    const double dz = (z - lake.z) / lake.halfLengthM;
    const double arc =
        std::remainder(theta - lake.theta, 2.0 * kPi) * frame_.radiusM / lake.halfWidthM;
    const double e = std::hypot(dz, arc);
    if (e > 1.5)
    {
        return (e - 1.0) * std::min(lake.halfLengthM, lake.halfWidthM);  // far: no need for detail
    }
    // An irregular shore: the radius wobbles with direction.
    const double direction = std::atan2(arc, dz);
    const double wobble =
        1.0 + (0.12 * meander_.sample(Vec3d(2.0 * std::cos(direction), 2.0 * std::sin(direction),
                                            lake.z / 997.0)));
    return (e - wobble) * std::min(lake.halfLengthM, lake.halfWidthM);
}

double Landscape::riverBankDistance(double z, double theta, double far) const
{
    if (!hasRivers())
    {
        return far;
    }
    if (!frame_.around)
    {
        return std::min(far, riverDistance(valleyAt(theta), z, theta));
    }
    const Vec2d p     = frame_.around->toPlan(z, theta);
    const Vec2d river = riverAcross(p.y);
    return std::min(
        far, (std::abs(p.x - river.x) / std::sqrt(1.0 + (river.y * river.y))) - riverHalfWidthM_);
}

double Landscape::shoreDistance(double z, double theta, double far) const
{
    if (frame_.around)
    {
        return aroundShoreDistance(z, theta, far);
    }
    if (z < frame_.floorZMin - far || z > frame_.floorZMax + far)
    {
        return far;
    }
    const int valley = valleyAt(theta);
    double    best   = far;
    if (hasRivers())
    {
        best = std::min(best, riverDistance(valley, z, theta));
    }
    for (const Lake& lake : lakes_)
    {
        if (lake.valley != valley || std::abs(z - lake.z) >= (lake.halfLengthM * 1.2) + far)
        {
            continue;
        }
        if (lake.drawn)
        {
            const Vec2d local(std::remainder(theta - lake.theta, 2.0 * kPi) * frame_.radiusM,
                              z - lake.z);
            best = withIslands(std::min(best, drawnShore(lake, local)), lake, local);
        }
        else
        {
            best = std::min(best, lakeDistance(lake, z, theta));
        }
    }
    return best;
}

double Landscape::woodland(double z, double theta) const
{
    const double radius = frame_.around
                              ? frame_.around->profile->radiusAt(z).value_or(frame_.radiusM)
                              : frame_.radiusM;
    const Vec3d  p(radius * std::cos(theta), radius * std::sin(theta), z);
    const double n = woods_.fbm(p / kWoodsFeatureM, kWoodsOctaves);
    return glm::smoothstep(woodsThreshold_ - kWoodsSoftness, woodsThreshold_ + kWoodsSoftness, n);
}

double Landscape::shapeNearWater(double natural, double shore, double floodplainM, double level,
                                 double deepestM)
{
    if (shore >= floodplainM)
    {
        return natural;
    }
    const double nearWater =
        shore >= 0.0 ? std::lerp(level, kPlainHeightM, glm::smoothstep(0.0, kBankWidthM, shore))
                     : level - (kWaterDepthM * glm::smoothstep(0.0, kShelfM, -shore)) -
                           (std::max(deepestM - kWaterDepthM, 0.0) *
                            glm::smoothstep(0.5 * kShelfM, kDropOffM, -shore));
    const double weight = 1.0 - glm::smoothstep(kBankWidthM, floodplainM, shore);
    return std::lerp(natural, nearWater, weight);
}

// ---- A band running round the axis --------------------------------------------------------------
//
// Laid out on the band's plan (x across, y along), the river runs once round the habitat and back
// into itself, so its meander is noise sampled round a circle; the lakes lie along it. Everything
// scales with the band, which may be a few hundred metres wide rather than kilometres.

void Landscape::planAround(const TerrainSpec& terrain)
{
    if (!frame_.around)
    {
        return;
    }
    const LandBand& band      = *frame_.around;
    const double    length    = band.alongLengthM();
    const double    halfWidth = band.halfWidthM;
    const double    margin    = std::max(0.2 * halfWidth, 15.0);  // water keeps off the walkways
    const double    halfRiver = 0.5 * terrain.riverWidthM;
    drawnLakes_               = terrain.lakes;
    deepestM_                 = std::max(terrain.lakeDepthM, kWaterDepthM);
    floodplainM_              = std::min(terrain.floodplainM, 0.25 * halfWidth);
    meanderM_                 = std::clamp(0.3 * halfWidth, 0.0, 700.0);
    meanderM_ = std::min(meanderM_, std::max(0.0, halfWidth - margin - halfRiver - floodplainM_));
    if (frame_.waterReachM)
    {
        // The floor rises away from the middle line and the water lies level: it keeps to the
        // bottom of the band.
        meanderM_ = std::min(meanderM_, std::max(0.0, *frame_.waterReachM - halfRiver));
    }
    if (halfRiver > 0.0 && halfWidth - margin - meanderM_ > halfRiver)
    {
        riverHalfWidthM_ = halfRiver;
        riverTableStep_  = kRiverTableStepM;
        const auto count = static_cast<std::size_t>(std::ceil(length / riverTableStep_));
        riverTableStep_  = length / static_cast<double>(count);  // a whole number of steps round
        auto& table      = riverTable_.emplace_back(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            const double along = band.alongMinM + (static_cast<double>(i) * riverTableStep_);
            const double slope = (aroundMeander(along + 2.0) - aroundMeander(along - 2.0)) / 4.0;
            table[i]           = Vec2d(aroundMeander(along), slope);
        }
    }

    // Lakes, spread round the band on the river's course.
    placeDrawnLakes(terrain);
    const int  lakes = terrain.lakes.empty() ? terrain.lakesPerValley : 0;
    SplitMix64 random(hashSeed(terrain.seed, 100));
    for (int i = 0; i < lakes; ++i)
    {
        const double segment = length / lakes;
        const double spot    = random.uniform(0.2, 0.8);
        double       along   = band.alongMinM + (segment * (i + spot));
        if (frame_.sections > 0)
        {
            const double arc     = length / frame_.sections;
            const int    section = ((2 * i) + 1) % frame_.sections;
            const double away    = (spot < 0.5 ? -1.0 : 1.0) * (0.15 + std::abs(spot - 0.5)) * arc;
            // The section's middle is at plan y = section * arc, wrapped into the band's range.
            const double middle = band.alongMinM + (0.5 * length);
            along               = std::remainder((section * arc) + away - middle, length) + middle;
        }
        const double swing   = random.uniform(-0.3, 0.3);
        const double across  = hasRivers() ? riverAcross(along).x : swing * meanderM_;
        const double room    = halfWidth - margin - std::abs(across);
        const double width   = random.uniform(0.7, 1.2);
        const double stretch = random.uniform(1.3, 2.4);
        Lake         lake;
        lake.valley     = 0;
        lake.plan       = Vec2d(across, along);
        lake.halfWidthM = std::min(terrain.lakeRadiusM * width, room);
        if (frame_.waterReachM)
        {
            // Wholly within the bottom of the band, where the level water can lie.
            const double reach = *frame_.waterReachM;
            lake.halfWidthM    = std::min(lake.halfWidthM, 0.8 * reach);
            const double limit = reach - lake.halfWidthM;
            lake.plan.x        = std::clamp(across, -limit, limit);
        }
        lake.halfLengthM     = std::min(lake.halfWidthM * stretch, 0.45 * segment);
        const SurfaceSpot at = band.toSurface(lake.plan);
        lake.z               = at.z;
        lake.theta           = at.theta;
        if (lake.halfWidthM >= 5.0 && lake.halfLengthM >= 5.0)
        {
            lakes_.push_back(lake);
        }
    }

    // Woods: the noise level above which about forestCover of the land lies.
    std::vector<double> samples;
    samples.reserve(kCalibrationCount);
    SplitMix64 woods(hashSeed(terrain.seed, 5));
    for (int i = 0; i < kCalibrationCount; ++i)
    {
        const double z     = woods.uniform(frame_.floorZMin, frame_.floorZMax);
        const double theta = woods.uniform(0.0, 2.0 * kPi);
        const double r     = band.profile->radiusAt(z).value_or(frame_.radiusM);
        const Vec3d  p(r * std::cos(theta), r * std::sin(theta), z);
        samples.push_back(woods_.fbm(p / kWoodsFeatureM, kWoodsOctaves));
    }
    const double cover = std::clamp(terrain.forestCover, 0.0, 1.0);
    const auto   index = static_cast<std::size_t>(
        std::clamp((1.0 - cover) * (kCalibrationCount - 1), 0.0, kCalibrationCount - 1.0));
    std::ranges::nth_element(samples, samples.begin() + static_cast<std::ptrdiff_t>(index));
    woodsThreshold_ = cover <= 0.0 ? 10.0 : samples[index];
}

void Landscape::placeDrawnLakes(const TerrainSpec& terrain)
{
    for (const LakeSpec& drawn : terrain.lakes)
    {
        Lake lake;
        lake.valley = drawn.band;
        lake.plan   = Vec2d(drawn.acrossM, drawn.alongM);
        lake.drawn  = drawn;
        lake.scale  = lakeScale(drawn);
        for (const PlanStroke& s : drawn.water)
        {
            lake.halfLengthM =
                std::max({lake.halfLengthM, std::abs(s.y0) + s.r0, std::abs(s.y1) + s.r1});
            lake.halfWidthM =
                std::max({lake.halfWidthM, std::abs(s.x0) + s.r0, std::abs(s.x1) + s.r1});
        }
        const SurfaceSpot at = frame_.around
                                   ? frame_.around->toSurface(lake.plan)
                                   : SurfaceSpot{.z     = drawn.alongM,
                                                 .theta = ((drawn.band + 0.5) * frame_.stripAngle) +
                                                          (drawn.acrossM / frame_.radiusM)};
        lake.z               = at.z;
        lake.theta           = at.theta;
        lakes_.push_back(std::move(lake));
    }
}

double Landscape::drawnShore(const Lake& lake, const Vec2d& local) const
{
    if (!lake.drawn)
    {
        return 1e9;
    }
    const double shore = drawnLakeDistance(*lake.drawn, local);
    if (std::abs(shore) > 80.0)
    {
        return shore;  // far from the shore: no need for detail
    }
    return shore + shoreDetail(lake, local);
}

double Landscape::withIslands(double shore, const Lake& lake, const Vec2d& local) const
{
    if (!lake.drawn || lake.drawn->islands.empty() || std::abs(local.x) >= lake.halfWidthM ||
        std::abs(local.y) >= lake.halfLengthM)
    {
        return shore;
    }
    return std::max(shore, shoreDetail(lake, local) -
                               strokesDistance(lake.drawn->islands, local, 18.0 * lake.scale));
}

double Landscape::shoreDetail(const Lake& lake, const Vec2d& local) const
{
    // Bays and points tens of metres across, and the raggedness of the water's edge.
    const double small = std::max(lake.scale, 0.35);
    const double bays =
        9.0 * lake.scale *
        meander_.sample(Vec3d(local / (95.0 * lake.scale), 21.5 + (lake.plan.y / 997.0)));
    const double nicks = 2.2 * small * small * meander_.sample(Vec3d(local / (21.0 * small), 33.5));
    return bays + nicks;
}

double Landscape::aroundMeander(double alongM) const
{
    // Noise round a circle, so the river's course closes on itself after one turn.
    if (!frame_.around)
    {
        return 0.0;
    }
    const LandBand& band   = *frame_.around;
    const double    length = band.alongLengthM();
    const double    wave   = std::clamp(length / 4.0, 100.0, kMeanderWaveM);
    const double    ring   = length / (2.0 * kPi * wave);
    const double    phase  = 2.0 * kPi * (alongM - band.alongMinM) / length;
    const Vec2d     round(std::cos(phase), std::sin(phase));
    const double    swing  = meander_.sample(Vec3d(round * ring, 0.5)) +
                             (0.35 * meander_.sample(Vec3d(round * (ring / 0.37), 4.5)));
    double          across = swing / 1.35 * meanderM_;
    // The river runs in and out of the lakes drawn on its way, wherever they lie across the band.
    for (const LakeSpec& lake : drawnLakes_)
    {
        const double away = std::abs(std::remainder(alongM - lake.alongM, length));
        across = std::lerp(lake.acrossM, across,
                           glm::smoothstep(250.0 * lakeScale(lake), 0.22 * length, away));
    }
    return across;
}

Vec2d Landscape::riverAcross(double alongM) const
{
    if (riverTable_.empty() || !frame_.around)
    {
        return Vec2d(0.0);
    }
    const auto& table = riverTable_.front();
    const auto  count = static_cast<double>(table.size());
    double      t     = std::fmod((alongM - frame_.around->alongMinM) / riverTableStep_, count);
    t                 = t < 0.0 ? t + count : t;
    const auto i      = std::min(static_cast<std::size_t>(t), table.size() - 1);
    const auto next   = (i + 1) % table.size();
    return glm::mix(table[i], table[next], t - static_cast<double>(i));
}

double Landscape::aroundShoreDistance(double z, double theta, double far) const
{
    if (!frame_.around)
    {
        return far;
    }
    const LandBand& band = *frame_.around;
    const Vec2d     p    = band.toPlan(z, theta);
    if (std::abs(p.x) > band.halfWidthM + far)
    {
        return far;
    }
    double best = far;
    if (hasRivers())
    {
        best = std::min(best, riverBankDistance(z, theta, far));
    }
    const double length = band.alongLengthM();
    for (const Lake& lake : lakes_)
    {
        const double along = std::remainder(p.y - lake.plan.y, length);
        if (std::abs(along) > (lake.halfLengthM * 1.2) + far)
        {
            continue;
        }
        if (lake.drawn)
        {
            best = std::min(best, drawnShore(lake, Vec2d(p.x - lake.plan.x, along)));
            continue;
        }
        const double da   = along / lake.halfLengthM;
        const double dx   = (p.x - lake.plan.x) / lake.halfWidthM;
        const double e    = std::hypot(da, dx);
        const double size = std::min(lake.halfLengthM, lake.halfWidthM);
        if (e > 1.5)
        {
            best = std::min(best, (e - 1.0) * size);
            continue;
        }
        // An irregular shore, as in a valley's lakes.
        const double direction = std::atan2(dx, da);
        const double wobble =
            1.0 + (0.12 * meander_.sample(Vec3d(2.0 * std::cos(direction),
                                                2.0 * std::sin(direction), lake.plan.y / 997.0)));
        best = std::min(best, (e - wobble) * size);
    }
    // Islands stand clear of the river that runs through their lake.
    for (const Lake& lake : lakes_)
    {
        best = withIslands(best, lake, Vec2d(p.x - lake.plan.x, band.alongGap(lake.plan.y, p.y)));
    }
    return best;
}

}  // namespace StarshipSimulator
