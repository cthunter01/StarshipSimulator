#include "StarshipSimulator/core/habitat/habitat_spec.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator
{

double endcapDepthInside(const EndcapSpec& endcap, double radiusM)
{
    if (endcap.shape != EndcapShape::CONICAL_RAMP)
    {
        return 0.0;
    }
    const double topRadius = endcap.rampTopRadiusFraction * radiusM;
    const double lower = (radiusM - topRadius) / std::tan(degreesToRadians(endcap.rampSlopeDeg));
    const double upper =
        (topRadius - endcap.hubRadiusM) / std::tan(degreesToRadians(endcap.upperSlopeDeg));
    return lower + upper;
}

double minimumPartnerSeparation(const HabitatSpec& spec)
{
    return 2.0 * (spec.radiusM + spec.lengthM);
}

const char* endcapShapeName(EndcapShape shape)
{
    switch (shape)
    {
        case EndcapShape::FLAT:
            return "flat";
        case EndcapShape::HEMISPHERE:
            return "hemisphere";
        case EndcapShape::CONICAL_RAMP:
            return "conical_ramp";
    }
    return "flat";
}

namespace
{

void validateEndcap(const EndcapSpec& endcap, const char* which, double radiusM,
                    std::vector<std::string>& problems)
{
    if (endcap.shape != EndcapShape::CONICAL_RAMP)
    {
        return;
    }
    if (endcap.rampSlopeDeg < 5.0 || endcap.rampSlopeDeg > 60.0 || endcap.upperSlopeDeg < 5.0 ||
        endcap.upperSlopeDeg > 70.0)
    {
        problems.push_back(
            std::format("{} endcap: ramp slopes must be 5..60 and 5..70 degrees", which));
    }
    if (endcap.rampTopRadiusFraction <= 0.05 || endcap.rampTopRadiusFraction >= 0.95)
    {
        problems.push_back(
            std::format("{} endcap: ramp top radius must be 5%..95% of the radius", which));
    }
    if (endcap.hubRadiusM < 5.0 || endcap.hubRadiusM >= endcap.rampTopRadiusFraction * radiusM)
    {
        problems.push_back(std::format(
            "{} endcap: hub radius must be at least 5 m and below the ramp top", which));
    }
}

/// The terrain, water, woods and settlements.
void validateLand(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    if (spec.terrain.featureSizeM < 50.0 || spec.terrain.hillHeightM < 0.0 ||
        spec.terrain.mountainHeightM < 0.0)
    {
        problems.emplace_back(
            "terrain needs a feature size of at least 50 m and non-negative heights");
    }
    const TerrainSpec& terrain = spec.terrain;
    if (terrain.riverWidthM < 0.0 || terrain.riverWidthM > 300.0 || terrain.lakesPerValley < 0 ||
        terrain.lakesPerValley > 8 || terrain.lakeRadiusM < 10.0 || terrain.lakeRadiusM > 3000.0)
    {
        problems.emplace_back(
            "water needs a river width of 0..300 m, 0..8 lakes per valley and lakes of 10..3000 m");
    }
    if (terrain.forestCover < 0.0 || terrain.forestCover > 0.9)
    {
        problems.emplace_back("forest cover must be between 0 and 0.9");
    }
    const SettlementSpec& settlements = spec.settlements;
    if (settlements.townsPerValley < 0 || settlements.townsPerValley > 12 ||
        settlements.townRadiusM < 40.0 || settlements.townRadiusM > 800.0 ||
        settlements.farmsPerValley < 0 || settlements.farmsPerValley > 60)
    {
        problems.emplace_back(
            "settlements need 0..12 towns per valley of 40..800 m and 0..60 farms per valley");
    }
}

/// Whether everything drawn by hand lies on a band the habitat has.
bool onItsBands(const HabitatSpec& spec)
{
    const int  bands = bandCount(spec);
    const auto there = [&](const auto& drawn) { return drawn.band >= 0 && drawn.band < bands; };
    return std::ranges::all_of(spec.terrain.lakes, there) &&
           std::ranges::all_of(spec.terrain.hills, there) &&
           std::ranges::all_of(spec.terrain.trees, there) &&
           std::ranges::all_of(spec.terrain.glades, there) &&
           std::ranges::all_of(spec.settlements.towns, there) &&
           std::ranges::all_of(spec.railways, there);
}

void validateRailways(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    for (const RailwaySpec& railway : spec.railways)
    {
        if (railway.carsPerTrain < 1 || railway.carsPerTrain > 8 || railway.route.size() < 3)
        {
            problems.emplace_back(
                "a railway has 1..8 cars to a train and at least 3 points on a route");
        }
        if (railway.tightestCurveM < 40.0 || railway.tightestCurveM > 1000.0)
        {
            problems.emplace_back("a railway's tightest curve has a radius of 40..1000 m");
        }
        if (railwayOn(spec, railway.band) != &railway)
        {
            problems.emplace_back("a band of land has one railway at most");
        }
    }
}

/// How wide a band of land is: from one end wall to the other, across a valley from window to
/// window, or over the bottom of a sphere's or a tube's curve.
double widthOfLand(const HabitatSpec& spec)
{
    switch (spec.kind)
    {
        case HabitatKind::ONEILL_CYLINDER:
            return 2.0 * kPi * spec.radiusM * (1.0 - spec.windowFraction) /
                   std::max(spec.stripPairs, 1);
        case HabitatKind::BERNAL_SPHERE:
            return 2.0 * spec.radiusM * degreesToRadians(spec.sphere.landLatitudeDeg);
        case HabitatKind::STANFORD_TORUS:
            return 2.0 * spec.torus.tubeRadiusM * degreesToRadians(spec.torus.landHalfAngleDeg);
        case HabitatKind::KALPANA_CYLINDER:
        case HabitatKind::BISHOP_RING:
            break;
    }
    return spec.lengthM;
}

/// What a file draws by hand.
void validateDrawnLand(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    const TerrainSpec& terrain = spec.terrain;
    if (!onItsBands(spec))
    {
        problems.emplace_back("something is drawn on a band of land the habitat does not have");
    }
    // What the mountains along the glass have to fit in: from one end wall to the other, or across
    // a valley from window to window.
    const double between  = widthOfLand(spec);
    const double thinnest = std::min(100.0, 0.1 * between);
    if (terrain.lakeDepthM < 1.1 || terrain.lakeDepthM > 40.0 || terrain.floodplainM < 5.0 ||
        terrain.floodplainM > 220.0)
    {
        problems.emplace_back("lakes are 1.1..40 m deep and floodplains 5..220 m wide");
    }
    // How wide the mountains are matters only where there are some.
    if (terrain.rimHeightM < 0.0 || terrain.rimHeightM > 0.25 * spec.radiusM ||
        (terrain.rimHeightM > 0.0 &&
         (terrain.rimWidthM < thinnest || terrain.rimWidthM > 0.4 * between)))
    {
        problems.emplace_back(
            "mountains along the glass are at most a quarter of the radius high, and 100 m (or a "
            "tenth of the land) to 0.4 of the land wide");
    }
    const auto drawn = [](const PlanStroke& s) { return s.r0 > 0.0 && s.r1 > 0.0; };
    for (const LakeSpec& lake : terrain.lakes)
    {
        if (lake.water.empty() || !std::ranges::all_of(lake.water, drawn) ||
            !std::ranges::all_of(lake.islands, drawn))
        {
            problems.emplace_back("a drawn lake needs strokes of water, each wider than nothing");
        }
    }
    for (const HillSpec& hill : terrain.hills)
    {
        if (hill.halfAlongM < 20.0 || hill.halfAcrossM < 20.0 || hill.heightM < 0.0 ||
            hill.heightM > 0.25 * spec.radiusM)
        {
            problems.emplace_back(
                "a hill reaches at least 20 m each way and is at most a quarter of the radius "
                "high");
        }
    }
    if (!std::ranges::all_of(terrain.trees, [](const TreeSite& tree) {
            return tree.heightM >= 1.0 && tree.heightM <= 40.0;
        }))
    {
        problems.emplace_back("a tree planted by hand is 1..40 m tall");
    }
    for (const TownSite& town : spec.settlements.towns)
    {
        if (town.halfLengthM < 40.0 || town.halfLengthM > 800.0 || town.halfWidthM < 20.0 ||
            town.halfWidthM > 800.0)
        {
            problems.emplace_back(
                "a town reaches 40..800 m along its main street and 20..800 m to each side");
        }
    }
    validateRailways(spec, problems);
    if (spec.mirrors.farEndShare < 0.0 || spec.mirrors.farEndShare > 1.0 ||
        spec.mirrors.highestSunDeg < 20.0 || spec.mirrors.highestSunDeg > 85.0 ||
        spec.mirrors.skyGlass < 0.0 || spec.mirrors.skyGlass > 1.0)
    {
        problems.emplace_back(
            "the far end's share of the light and the glass's glow are 0..1, the sun 20..85 "
            "degrees");
    }
}

/// Spin gravity on the floor.
void validateSpin(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    if (spec.surfaceGravityG < 0.05 || spec.surfaceGravityG > 2.0)
    {
        problems.emplace_back("surface gravity must be between 0.05 g and 2 g");
    }
}

/// The mirrors and the air, common to every kind.
void validateAirAndLight(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    if (spec.mirrors.reflectivity < 0.0 || spec.mirrors.reflectivity > 1.0)
    {
        problems.emplace_back("mirror reflectivity must be between 0 and 1");
    }
    if (spec.atmosphere.surfacePressurePa < 1000.0 || spec.atmosphere.temperatureK < 150.0 ||
        spec.atmosphere.temperatureK > 400.0)
    {
        problems.emplace_back("atmosphere needs at least 1 kPa and a temperature of 150..400 K");
    }
}

/// An O'Neill cylinder: the rules Island Three was built to.
void validateOneill(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    if (spec.radiusM < 100.0 || spec.radiusM > 20000.0)
    {
        problems.emplace_back("radius must be between 100 m and 20 km");
    }
    if (spec.lengthM < 500.0 || spec.lengthM > 200000.0)
    {
        problems.emplace_back("length must be between 500 m and 200 km");
    }
    validateSpin(spec, problems);
    if (spec.stripPairs < 1 || spec.stripPairs > 6)
    {
        problems.emplace_back("strip pairs must be between 1 and 6");
    }
    if (spec.windowFraction < 0.1 || spec.windowFraction > 0.8)
    {
        problems.emplace_back("window fraction must be between 0.1 and 0.8");
    }
    validateAirAndLight(spec, problems);
    validateLand(spec, problems);
    validateDrawnLand(spec, problems);
    if (spec.partner.enabled && spec.partner.separationM < minimumPartnerSeparation(spec))
    {
        problems.push_back(std::format(
            "the partner cylinder must be at least {:.0f} km away (axis to axis) so the mirrors "
            "clear each other",
            minimumPartnerSeparation(spec) / 1000.0));
    }
    validateEndcap(spec.sunwardEndcap, "sunward", spec.radiusM, problems);
    validateEndcap(spec.antisunwardEndcap, "anti-sunward", spec.radiusM, problems);
    const double endcaps = endcapDepthInside(spec.sunwardEndcap, spec.radiusM) +
                           endcapDepthInside(spec.antisunwardEndcap, spec.radiusM);
    if (problems.empty() && spec.lengthM - endcaps < 0.2 * spec.lengthM)
    {
        problems.push_back(std::format(
            "the endcap ramps ({:.0f} m) leave too little flat floor in a {:.0f} m cylinder",
            endcaps, spec.lengthM));
    }
}

void validateKalpana(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    if (spec.radiusM < 100.0 || spec.radiusM > 20000.0)
    {
        problems.emplace_back("radius must be between 100 m and 20 km");
    }
    if (spec.lengthM < 100.0 || spec.lengthM > 20000.0)
    {
        problems.emplace_back("length must be between 100 m and 20 km");
    }
    validateSpin(spec, problems);
    validateAirAndLight(spec, problems);
    validateLand(spec, problems);
    validateDrawnLand(spec, problems);
}

void validateTorus(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    const TorusSpec& torus = spec.torus;
    if (spec.radiusM < 200.0 || spec.radiusM > 20000.0)
    {
        problems.emplace_back("the floor must be between 200 m and 20 km from the axis");
    }
    validateSpin(spec, problems);
    if (torus.tubeRadiusM < 20.0 || torus.tubeRadiusM > 600.0 ||
        torus.tubeRadiusM > 0.35 * spec.radiusM)
    {
        problems.push_back(std::format(
            "the tube's radius must be between 20 and 600 m, and no more than {:.0f} m on a wheel "
            "this size",
            0.35 * spec.radiusM));
    }
    if (torus.hubRadiusM < 5.0 || torus.hubRadiusM > 0.25 * spec.radiusM)
    {
        problems.emplace_back(
            "the hub's radius must be at least 5 m and at most a quarter of the "
            "floor's");
    }
    if (torus.spokes < 0 || torus.spokes > 12 || torus.spokeRadiusM < 1.0 ||
        torus.spokeRadiusM > torus.tubeRadiusM)
    {
        problems.emplace_back(
            "a torus has 0 to 12 spokes, each at least 1 m and at most a tube "
            "wide");
    }
    if (torus.landHalfAngleDeg < 5.0 || torus.landHalfAngleDeg > 60.0 ||
        torus.ceilingWindowShare < 0.0 || torus.ceilingWindowShare > 0.9)
    {
        problems.emplace_back(
            "the land must reach 5 to 60 degrees up the tube's sides, and the "
            "windows take 0 to 90% of its circumference");
    }
    if (torus.sections < 0 || torus.sections > 24)
    {
        problems.emplace_back("a torus has 0 to 24 sections of town and farmland");
    }
    validateAirAndLight(spec, problems);
    validateLand(spec, problems);
    validateDrawnLand(spec, problems);
}

void validateSphere(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    const SphereSpec& sphere = spec.sphere;
    if (spec.radiusM < 100.0 || spec.radiusM > 20000.0)
    {
        problems.emplace_back("radius must be between 100 m and 20 km");
    }
    validateSpin(spec, problems);
    if (sphere.landLatitudeDeg < 5.0 || sphere.landLatitudeDeg > 60.0 ||
        sphere.windowLatitudeDeg < sphere.landLatitudeDeg + 5.0 || sphere.windowLatitudeDeg > 85.0)
    {
        problems.emplace_back(
            "the land must reach 5 to 60 degrees of latitude, and the polar "
            "windows begin at least 5 degrees beyond it and before 85");
    }
    validateAirAndLight(spec, problems);
    validateLand(spec, problems);
    validateDrawnLand(spec, problems);
}

void validateRing(const HabitatSpec& spec, std::vector<std::string>& problems)
{
    if (spec.radiusM < 100000.0 || spec.radiusM > 3.0e9)
    {
        problems.emplace_back("a ring's radius must be between 100 km and 3 million km");
    }
    if (spec.lengthM < 10000.0 || spec.lengthM > spec.radiusM)
    {
        problems.emplace_back("a ring must be at least 10 km wide and no wider than its radius");
    }
    if (spec.ring.wallHeightM < 1000.0 || spec.ring.wallHeightM > 0.5 * spec.radiusM)
    {
        problems.emplace_back("a ring's walls must be between 1 km and half its radius high");
    }
    validateSpin(spec, problems);
    validateAirAndLight(spec, problems);
    validateLand(spec, problems);
}

}  // namespace

std::vector<std::string> validate(const HabitatSpec& spec)
{
    std::vector<std::string> problems;
    switch (spec.kind)
    {
        case HabitatKind::ONEILL_CYLINDER:
            validateOneill(spec, problems);
            break;
        case HabitatKind::KALPANA_CYLINDER:
            validateKalpana(spec, problems);
            break;
        case HabitatKind::STANFORD_TORUS:
            validateTorus(spec, problems);
            break;
        case HabitatKind::BERNAL_SPHERE:
            validateSphere(spec, problems);
            break;
        case HabitatKind::BISHOP_RING:
            validateRing(spec, problems);
            break;
    }
    return problems;
}

bool habitatKindBuilt(HabitatKind kind)
{
    // Every kind can be described and saved; the worlds inside them arrive one M8 step at a time.
    return kind != HabitatKind::BISHOP_RING;
}

bool axisPointsAtSun(HabitatKind kind)
{
    return kind != HabitatKind::KALPANA_CYLINDER && kind != HabitatKind::STANFORD_TORUS;
}

HabitatSpec normalizedForKind(const HabitatSpec& spec)
{
    HabitatSpec normal = spec;
    if (spec.kind == HabitatKind::KALPANA_CYLINDER)
    {
        normal.sunwardEndcap     = makeEndcap(EndcapShape::FLAT);
        normal.antisunwardEndcap = makeEndcap(EndcapShape::FLAT);
    }
    if (spec.kind != HabitatKind::ONEILL_CYLINDER)
    {
        // Only O'Neill's cylinders fly in counter-rotating pairs; the other kinds' files do not
        // mention a partner, and the default would otherwise give them one.
        normal.partner.enabled = false;
    }
    return normal;
}

const char* habitatKindKey(HabitatKind kind)
{
    switch (kind)
    {
        case HabitatKind::ONEILL_CYLINDER:
            return "oneill_cylinder";
        case HabitatKind::KALPANA_CYLINDER:
            return "kalpana_cylinder";
        case HabitatKind::STANFORD_TORUS:
            return "stanford_torus";
        case HabitatKind::BERNAL_SPHERE:
            return "bernal_sphere";
        case HabitatKind::BISHOP_RING:
            return "bishop_ring";
    }
    return "oneill_cylinder";
}

const char* habitatKindName(HabitatKind kind)
{
    switch (kind)
    {
        case HabitatKind::ONEILL_CYLINDER:
            return "O'Neill cylinder";
        case HabitatKind::KALPANA_CYLINDER:
            return "Kalpana cylinder";
        case HabitatKind::STANFORD_TORUS:
            return "Stanford torus";
        case HabitatKind::BERNAL_SPHERE:
            return "Bernal sphere";
        case HabitatKind::BISHOP_RING:
            return "Bishop ring";
    }
    return "habitat";
}

std::vector<HabitatKind> allHabitatKinds()
{
    return {HabitatKind::ONEILL_CYLINDER, HabitatKind::KALPANA_CYLINDER,
            HabitatKind::STANFORD_TORUS, HabitatKind::BERNAL_SPHERE, HabitatKind::BISHOP_RING};
}

std::optional<HabitatKind> habitatKindFromKey(std::string_view key)
{
    for (const HabitatKind kind : allHabitatKinds())
    {
        if (key == habitatKindKey(kind))
        {
            return kind;
        }
    }
    return std::nullopt;
}

DaylightKind daylightKindFor(HabitatKind kind)
{
    switch (kind)
    {
        case HabitatKind::ONEILL_CYLINDER:
            return DaylightKind::MIRROR_STRIPS;
        case HabitatKind::KALPANA_CYLINDER:
            return DaylightKind::END_CAPS;
        case HabitatKind::STANFORD_TORUS:
            return DaylightKind::OVERHEAD_MIRROR;
        case HabitatKind::BERNAL_SPHERE:
            return DaylightKind::POLAR_WINDOWS;
        case HabitatKind::BISHOP_RING:
            return DaylightKind::OPEN_SKY;
    }
    return DaylightKind::MIRROR_STRIPS;
}

const RailwaySpec* railwayOn(const HabitatSpec& spec, int band)
{
    const auto found = std::ranges::find(spec.railways, band, &RailwaySpec::band);
    return found != spec.railways.end() ? &*found : nullptr;
}

int bandCount(const HabitatSpec& spec)
{
    return spec.kind == HabitatKind::ONEILL_CYLINDER ? spec.stripPairs : 1;
}

double headroomM(const HabitatSpec& spec)
{
    switch (spec.kind)
    {
        case HabitatKind::STANFORD_TORUS:
            return 2.0 * spec.torus.tubeRadiusM;
        case HabitatKind::BISHOP_RING:
            return spec.ring.wallHeightM;
        case HabitatKind::ONEILL_CYLINDER:
        case HabitatKind::KALPANA_CYLINDER:
        case HabitatKind::BERNAL_SPHERE:
            break;
    }
    return spec.radiusM;
}

int torusSectionAt(const TorusSpec& torus, double theta)
{
    if (torus.sections <= 0)
    {
        return -1;
    }
    const double arc   = 2.0 * kPi / static_cast<double>(torus.sections);
    const double turns = (theta / arc) + 0.5;
    const auto   index = static_cast<long long>(std::floor(turns));
    const auto   count = static_cast<long long>(torus.sections);
    return static_cast<int>(((index % count) + count) % count);
}

bool torusKeepsOut(const TorusSpec& torus, double theta, bool towns)
{
    const int section = torusSectionAt(torus, theta);
    if (section < 0)
    {
        return false;
    }
    const bool townSection = section % 2 == 0;
    return towns ? !townSection : townSection;
}

}  // namespace StarshipSimulator
