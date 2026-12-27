#include "StarshipSimulator/core/scenario/scenario.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <toml++/toml.hpp>

#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/astro/ephemeris.h"
#include "StarshipSimulator/core/habitat/day_schedule.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/metrics.h"
#include "StarshipSimulator/core/habitat/tree_species.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/utf8_path.h"

namespace StarshipSimulator
{

std::string tomlString(std::string_view text)
{
    std::string out = "\"";
    for (const char c : text)
    {
        switch (c)
        {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            default:
                out += c;
        }
    }
    return out + "\"";
}

namespace
{

int lineOf(const toml::node& node)
{
    return static_cast<int>(node.source().begin.line);
}

/// "earth_moon_l4, earth_moon_l5, ..."
std::string locationKeyList()
{
    std::string keys;
    for (const astro::Location location : astro::allLocations())
    {
        keys += std::format("{}{}", keys.empty() ? "" : ", ", astro::locationKey(location));
    }
    return keys;
}

/// "oneill_cylinder, kalpana_cylinder, ..."
std::string habitatKindKeyList()
{
    std::string keys;
    for (const HabitatKind kind : allHabitatKinds())
    {
        keys += std::format("{}{}", keys.empty() ? "" : ", ", habitatKindKey(kind));
    }
    return keys;
}

/// Reads typed values from one TOML table, remembering the first error.
class TableReader
{
public:
    TableReader(const toml::table& table, std::string name, std::optional<ScenarioError>& error)
      : table_(&table), name_(std::move(name)), error_(&error)
    {
    }

    /// Fails on keys that are not in the allowed list (catches typos).
    void allowOnly(std::initializer_list<std::string_view> keys)
    {
        for (const auto& [key, node] : *table_)
        {
            bool known = false;
            for (const std::string_view allowed : keys)
            {
                known = known || key.str() == allowed;
            }
            if (!known)
            {
                fail(std::format("unknown key '{}' in [{}]", key.str(), name_), lineOf(node));
            }
        }
    }

    void read(std::string_view key, double& value)
    {
        if (const toml::node* node = table_->get(key))
        {
            if (const auto number = node->value<double>();
                number && (node->is_floating_point() || node->is_integer()))
            {
                value = *number;
            }
            else
            {
                fail(std::format("'{}' in [{}] must be a number", key, name_), lineOf(*node));
            }
        }
    }

    void read(std::string_view key, bool& value)
    {
        if (const toml::node* node = table_->get(key))
        {
            if (const auto flag = node->value_exact<bool>())
            {
                value = *flag;
            }
            else
            {
                fail(std::format("'{}' in [{}] must be true or false", key, name_), lineOf(*node));
            }
        }
    }

    void read(std::string_view key, int& value)
    {
        if (const toml::node* node = table_->get(key))
        {
            if (const auto number = node->value_exact<std::int64_t>())
            {
                value = static_cast<int>(*number);
            }
            else
            {
                fail(std::format("'{}' in [{}] must be a whole number", key, name_), lineOf(*node));
            }
        }
    }

    void read(std::string_view key, std::uint64_t& value)
    {
        if (const toml::node* node = table_->get(key))
        {
            if (const auto number = node->value_exact<std::int64_t>(); number && *number >= 0)
            {
                value = static_cast<std::uint64_t>(*number);
            }
            else
            {
                fail(std::format("'{}' in [{}] must be a non-negative whole number", key, name_),
                     lineOf(*node));
            }
        }
    }

    void read(std::string_view key, std::string& value)
    {
        if (const toml::node* node = table_->get(key))
        {
            if (const auto text = node->value_exact<std::string>())
            {
                value = *text;
            }
            else
            {
                fail(std::format("'{}' in [{}] must be a string", key, name_), lineOf(*node));
            }
        }
    }

    void read(std::string_view key, EndcapShape& value)
    {
        const toml::node* node = table_->get(key);
        if (node == nullptr)
        {
            return;
        }
        std::string text;
        read(key, text);
        for (const EndcapShape shape :
             {EndcapShape::FLAT, EndcapShape::HEMISPHERE, EndcapShape::CONICAL_RAMP})
        {
            if (text == endcapShapeName(shape))
            {
                value = shape;
                return;
            }
        }
        fail(std::format("'{}' in [{}] must be flat, hemisphere or conical_ramp", key, name_),
             lineOf(*node));
    }

    void read(std::string_view key, TreeSpecies& value)
    {
        const toml::node* node = table_->get(key);
        if (node == nullptr)
        {
            return;
        }
        std::string text;
        read(key, text);
        for (std::size_t i = 0; i < kTreeSpeciesCount; ++i)
        {
            if (text == kTreeSpeciesKeys.at(i))
            {
                value = static_cast<TreeSpecies>(i);
                return;
            }
        }
        fail(std::format("'{}' in [{}] must be oak, spruce, poplar, birch, willow, alder, pine or "
                         "bush",
                         key, name_),
             lineOf(*node));
    }

    void read(std::string_view key, HabitatKind& value)
    {
        const toml::node* node = table_->get(key);
        if (node == nullptr)
        {
            return;
        }
        std::string text;
        read(key, text);
        if (const auto kind = habitatKindFromKey(text))
        {
            value = *kind;
            return;
        }
        fail(std::format("'{}' in [{}] must be one of {}", key, name_, habitatKindKeyList()),
             lineOf(*node));
    }

    void read(std::string_view key, astro::Location& value)
    {
        const toml::node* node = table_->get(key);
        if (node == nullptr)
        {
            return;
        }
        std::string text;
        read(key, text);
        if (const auto location = astro::locationFromKey(text))
        {
            value = *location;
            return;
        }
        fail(std::format("'{}' in [{}] must be one of {}", key, name_, locationKeyList()),
             lineOf(*node));
    }

    void read(std::string_view key, astro::SimTime& value)
    {
        const toml::node* node = table_->get(key);
        if (node == nullptr)
        {
            return;
        }
        std::string text;
        read(key, text);
        if (const auto time = astro::parseIsoTime(text))
        {
            value = *time;
        }
        else
        {
            fail(std::format("'{}' in [{}]: {}", key, name_, time.error()), lineOf(*node));
        }
    }

    /// A sub-table, if present (an error if the key exists but is not a table).
    [[nodiscard]] const toml::table* table(std::string_view key)
    {
        const toml::node* node = table_->get(key);
        if (node == nullptr)
        {
            return nullptr;
        }
        if (!node->is_table())
        {
            fail(std::format("'{}' in [{}] must be a table", key, name_), lineOf(*node));
            return nullptr;
        }
        return node->as_table();
    }

    /// Every table of an array of tables ([[...]]), none when the key is missing.
    [[nodiscard]] std::vector<const toml::table*> tables(std::string_view key)
    {
        std::vector<const toml::table*> found;
        const toml::node*               node = table_->get(key);
        if (node == nullptr)
        {
            return found;
        }
        const toml::array* array = node->as_array();
        if (array == nullptr)
        {
            fail(std::format("'{}' in [{}] must be a list of tables", key, name_), lineOf(*node));
            return found;
        }
        for (const toml::node& item : *array)
        {
            if (const toml::table* table = item.as_table())
            {
                found.push_back(table);
            }
            else
            {
                fail(std::format("'{}' in [{}] must be a list of tables", key, name_),
                     lineOf(item));
            }
        }
        return found;
    }

    /// A list of rows of `width` numbers each, e.g. [[0, 0, 10], [5, 5, 10]].
    [[nodiscard]] std::vector<std::vector<double>> rows(std::string_view key, std::size_t width)
    {
        std::vector<std::vector<double>> result;
        const toml::node*                node = table_->get(key);
        if (node == nullptr)
        {
            return result;
        }
        const auto wrong = [&](const toml::node& where) {
            fail(std::format("'{}' in [{}] must be a list of lists of {} numbers", key, name_,
                             width),
                 lineOf(where));
        };
        const toml::array* array = node->as_array();
        if (array == nullptr)
        {
            wrong(*node);
            return result;
        }
        for (const toml::node& item : *array)
        {
            const toml::array* row = item.as_array();
            if (row == nullptr || row->size() != width)
            {
                wrong(item);
                return result;
            }
            std::vector<double>& values = result.emplace_back();
            for (const toml::node& cell : *row)
            {
                const auto value = cell.value<double>();
                if (!value || !(cell.is_floating_point() || cell.is_integer()))
                {
                    wrong(cell);
                    return result;
                }
                values.push_back(*value);
            }
        }
        return result;
    }

    [[nodiscard]] int line() const { return lineOf(*table_); }

    /// Reports a problem (only the first one counts).
    void fail(std::string message, int line)
    {
        if (!*error_)
        {
            *error_ = ScenarioError{.message = std::move(message), .line = line};
        }
    }

private:
    const toml::table*            table_;
    std::string                   name_;
    std::optional<ScenarioError>* error_;
};

void readEndcap(TableReader& parent, std::string_view key, const std::string& name,
                EndcapSpec& endcap, std::optional<ScenarioError>& error)
{
    const toml::table* table = parent.table(key);
    if (table == nullptr)
    {
        return;
    }
    TableReader reader(*table, name, error);
    reader.allowOnly(
        {"shape", "ramp_slope_deg", "ramp_top_radius_fraction", "upper_slope_deg", "hub_radius_m"});
    reader.read("shape", endcap.shape);
    reader.read("ramp_slope_deg", endcap.rampSlopeDeg);
    reader.read("ramp_top_radius_fraction", endcap.rampTopRadiusFraction);
    reader.read("upper_slope_deg", endcap.upperSlopeDeg);
    reader.read("hub_radius_m", endcap.hubRadiusM);
}

/// The torus's, the sphere's and the ring's own tables.
void readShapes(TableReader& habitat, HabitatSpec& spec, std::optional<ScenarioError>& error)
{
    if (const toml::table* torus = habitat.table("torus"))
    {
        TableReader reader(*torus, "habitat.torus", error);
        reader.allowOnly({"tube_radius_m", "hub_radius_m", "spokes", "spoke_radius_m",
                          "land_half_angle_deg", "ceiling_window_share", "sections", "shield_m"});
        reader.read("tube_radius_m", spec.torus.tubeRadiusM);
        reader.read("hub_radius_m", spec.torus.hubRadiusM);
        reader.read("spokes", spec.torus.spokes);
        reader.read("spoke_radius_m", spec.torus.spokeRadiusM);
        reader.read("land_half_angle_deg", spec.torus.landHalfAngleDeg);
        reader.read("ceiling_window_share", spec.torus.ceilingWindowShare);
        reader.read("sections", spec.torus.sections);
        reader.read("shield_m", spec.torus.shieldM);
    }
    if (const toml::table* sphere = habitat.table("sphere"))
    {
        TableReader reader(*sphere, "habitat.sphere", error);
        reader.allowOnly({"land_latitude_deg", "window_latitude_deg"});
        reader.read("land_latitude_deg", spec.sphere.landLatitudeDeg);
        reader.read("window_latitude_deg", spec.sphere.windowLatitudeDeg);
    }
    if (const toml::table* ring = habitat.table("ring"))
    {
        TableReader reader(*ring, "habitat.ring", error);
        reader.allowOnly({"wall_height_m", "sun_tilt_deg"});
        reader.read("wall_height_m", spec.ring.wallHeightM);
        reader.read("sun_tilt_deg", spec.ring.sunTiltDeg);
    }
}

std::vector<PlanStroke> strokesFrom(const std::vector<std::vector<double>>& rows)
{
    std::vector<PlanStroke> strokes;
    strokes.reserve(rows.size());
    for (const std::vector<double>& r : rows)
    {
        strokes.push_back({.x0 = r[0], .y0 = r[1], .r0 = r[2], .x1 = r[3], .y1 = r[4], .r1 = r[5]});
    }
    return strokes;
}

/// The lakes, hills and trees a file puts in by hand.
void readDrawnLand(TableReader& terrain, TerrainSpec& spec, std::optional<ScenarioError>& error)
{
    for (const toml::table* table : terrain.tables("lakes"))
    {
        TableReader reader(*table, "habitat.terrain.lakes", error);
        reader.allowOnly({"band", "along_m", "across_m", "water", "islands"});
        LakeSpec& lake = spec.lakes.emplace_back();
        reader.read("band", lake.band);
        reader.read("along_m", lake.alongM);
        reader.read("across_m", lake.acrossM);
        lake.water   = strokesFrom(reader.rows("water", 6));
        lake.islands = strokesFrom(reader.rows("islands", 6));
    }
    for (const toml::table* table : terrain.tables("hills"))
    {
        TableReader reader(*table, "habitat.terrain.hills", error);
        reader.allowOnly(
            {"band", "along_m", "across_m", "half_along_m", "half_across_m", "height_m"});
        HillSpec& hill = spec.hills.emplace_back();
        reader.read("band", hill.band);
        reader.read("along_m", hill.alongM);
        reader.read("across_m", hill.acrossM);
        reader.read("half_along_m", hill.halfAlongM);
        reader.read("half_across_m", hill.halfAcrossM);
        reader.read("height_m", hill.heightM);
    }
    for (const toml::table* table : terrain.tables("trees"))
    {
        TableReader reader(*table, "habitat.terrain.trees", error);
        reader.allowOnly({"band", "along_m", "across_m", "species", "height_m", "turn_deg"});
        TreeSite& tree = spec.trees.emplace_back();
        reader.read("band", tree.band);
        reader.read("along_m", tree.alongM);
        reader.read("across_m", tree.acrossM);
        reader.read("species", tree.species);
        reader.read("height_m", tree.heightM);
        reader.read("turn_deg", tree.turnDeg);
    }
    for (const toml::table* table : terrain.tables("glades"))
    {
        TableReader reader(*table, "habitat.terrain.glades", error);
        reader.allowOnly({"band", "along_m", "across_m", "radius_m"});
        GladeSpec& glade = spec.glades.emplace_back();
        reader.read("band", glade.band);
        reader.read("along_m", glade.alongM);
        reader.read("across_m", glade.acrossM);
        reader.read("radius_m", glade.radiusM);
    }
}

/// The towns in chosen places.
void readDrawnTowns(TableReader& settlements, SettlementSpec& spec,
                    std::optional<ScenarioError>& error)
{
    for (const toml::table* table : settlements.tables("towns"))
    {
        TableReader reader(*table, "habitat.settlements.towns", error);
        reader.allowOnly({"band", "along_m", "across_m", "heading_deg", "half_length_m",
                          "half_width_m", "landing_along_m", "landing_across_m"});
        TownSite& town = spec.towns.emplace_back();
        reader.read("band", town.band);
        reader.read("along_m", town.alongM);
        reader.read("across_m", town.acrossM);
        reader.read("heading_deg", town.headingDeg);
        reader.read("half_length_m", town.halfLengthM);
        reader.read("half_width_m", town.halfWidthM);
        if (table->contains("landing_along_m") || table->contains("landing_across_m"))
        {
            town.landing.emplace();
            reader.read("landing_along_m", town.landing->alongM);
            reader.read("landing_across_m", town.landing->acrossM);
        }
    }
}

void readRailway(const toml::table& table, RailwaySpec& spec, std::optional<ScenarioError>& error)
{
    TableReader reader(table, "habitat.railway", error);
    reader.allowOnly({"band", "route", "train_passes_at_s", "show_along_m", "show_across_m",
                      "cars_per_train", "tightest_curve_m"});
    reader.read("band", spec.band);
    for (const std::vector<double>& row : reader.rows("route", 2))
    {
        spec.route.push_back({.acrossM = row[0], .alongM = row[1]});
    }
    reader.read("train_passes_at_s", spec.trainPassesAtS);
    reader.read("show_along_m", spec.showAlongM);
    if (table.contains("show_across_m"))
    {
        reader.read("show_across_m", spec.showAcrossM.emplace());
    }
    reader.read("cars_per_train", spec.carsPerTrain);
    reader.read("tightest_curve_m", spec.tightestCurveM);
}

/// One railway, or a list of them: [habitat.railway] or [[habitat.railway]].
void readRailways(const toml::table& habitat, TableReader& parent, std::vector<RailwaySpec>& specs,
                  std::optional<ScenarioError>& error)
{
    const auto readOne = [&](const toml::table& table) {
        readRailway(table, specs.emplace_back(), error);
    };
    if (const toml::node* node = habitat.get("railway"); node != nullptr && node->is_array())
    {
        std::ranges::for_each(parent.tables("railway"),
                              [&](const toml::table* table) { readOne(*table); });
    }
    else if (const toml::table* only = parent.table("railway"))
    {
        readOne(*only);
    }
}

void readHabitat(const toml::table& table, HabitatSpec& spec, std::optional<ScenarioError>& error)
{
    TableReader habitat(table, "habitat", error);
    habitat.allowOnly({"type", "radius_m", "length_m", "surface_gravity_g", "strip_pairs",
                       "window_fraction", "population_density_per_km2", "sunward_endcap",
                       "antisunward_endcap", "torus", "sphere", "ring", "mirrors", "partner",
                       "atmosphere", "terrain", "settlements", "railway"});
    habitat.read("type", spec.kind);
    habitat.read("radius_m", spec.radiusM);
    habitat.read("length_m", spec.lengthM);
    habitat.read("surface_gravity_g", spec.surfaceGravityG);
    habitat.read("strip_pairs", spec.stripPairs);
    habitat.read("window_fraction", spec.windowFraction);
    habitat.read("population_density_per_km2", spec.populationDensityPerKm2);
    readEndcap(habitat, "sunward_endcap", "habitat.sunward_endcap", spec.sunwardEndcap, error);
    readEndcap(habitat, "antisunward_endcap", "habitat.antisunward_endcap", spec.antisunwardEndcap,
               error);
    readShapes(habitat, spec, error);

    if (const toml::table* mirrors = habitat.table("mirrors"))
    {
        TableReader reader(*mirrors, "habitat.mirrors", error);
        reader.allowOnly(
            {"opening_angle_deg", "reflectivity", "far_end_share", "highest_sun_deg", "sky_glass"});
        reader.read("sky_glass", spec.mirrors.skyGlass);
        reader.read("far_end_share", spec.mirrors.farEndShare);
        reader.read("highest_sun_deg", spec.mirrors.highestSunDeg);
        reader.read("opening_angle_deg", spec.mirrors.openingAngleDeg);
        reader.read("reflectivity", spec.mirrors.reflectivity);
    }
    if (const toml::table* partner = habitat.table("partner"))
    {
        TableReader reader(*partner, "habitat.partner", error);
        reader.allowOnly({"enabled", "separation_m"});
        reader.read("enabled", spec.partner.enabled);
        reader.read("separation_m", spec.partner.separationM);
    }
    if (const toml::table* atmosphere = habitat.table("atmosphere"))
    {
        TableReader reader(*atmosphere, "habitat.atmosphere", error);
        reader.allowOnly({"surface_pressure_kpa", "temperature_k", "aerosol_per_km"});
        double kilopascals = spec.atmosphere.surfacePressurePa / 1000.0;
        reader.read("surface_pressure_kpa", kilopascals);
        spec.atmosphere.surfacePressurePa = kilopascals * 1000.0;
        reader.read("temperature_k", spec.atmosphere.temperatureK);
        reader.read("aerosol_per_km", spec.atmosphere.aerosolPerKm);
    }
    if (const toml::table* terrain = habitat.table("terrain"))
    {
        TableReader reader(*terrain, "habitat.terrain", error);
        reader.allowOnly({"seed", "hill_height_m", "mountain_height_m", "feature_size_m",
                          "river_width_m", "lakes_per_valley", "lake_radius_m", "forest_cover",
                          "lake_depth_m", "floodplain_m", "rim_height_m", "rim_width_m", "lakes",
                          "trees", "glades", "hills"});
        reader.read("seed", spec.terrain.seed);
        reader.read("hill_height_m", spec.terrain.hillHeightM);
        reader.read("mountain_height_m", spec.terrain.mountainHeightM);
        reader.read("feature_size_m", spec.terrain.featureSizeM);
        reader.read("river_width_m", spec.terrain.riverWidthM);
        reader.read("lakes_per_valley", spec.terrain.lakesPerValley);
        reader.read("lake_radius_m", spec.terrain.lakeRadiusM);
        reader.read("forest_cover", spec.terrain.forestCover);
        reader.read("lake_depth_m", spec.terrain.lakeDepthM);
        reader.read("floodplain_m", spec.terrain.floodplainM);
        reader.read("rim_height_m", spec.terrain.rimHeightM);
        reader.read("rim_width_m", spec.terrain.rimWidthM);
        readDrawnLand(reader, spec.terrain, error);
    }
    if (const toml::table* settlements = habitat.table("settlements"))
    {
        TableReader reader(*settlements, "habitat.settlements", error);
        reader.allowOnly({"towns_per_valley", "town_radius_m", "farms_per_valley", "towns"});
        reader.read("towns_per_valley", spec.settlements.townsPerValley);
        reader.read("town_radius_m", spec.settlements.townRadiusM);
        reader.read("farms_per_valley", spec.settlements.farmsPerValley);
        readDrawnTowns(reader, spec.settlements, error);
    }
    readRailways(table, habitat, spec.railways, error);
}

/// A TOML float that reads back exactly (always with a decimal point or exponent).
std::string number(double value)
{
    std::string text = std::format("{}", value);
    if (text.find_first_of(".eEn") == std::string::npos)
    {
        text += ".0";
    }
    return text;
}

void readBookmarks(TableReader& top, Scenario& scenario, std::optional<ScenarioError>& error)
{
    for (const toml::table* table : top.tables("bookmarks"))
    {
        TableReader reader(*table, "bookmarks", error);
        reader.allowOnly({"name", "caption", "band", "along_m", "across_m", "above_m",
                          "heading_deg", "pitch_deg", "fov_deg", "local_hour", "weather",
                          "visit_s"});
        Bookmark& mark = scenario.bookmarks.emplace_back();
        reader.read("name", mark.name);
        reader.read("caption", mark.caption);
        if (table->contains("band"))
        {
            reader.read("band", mark.band.emplace());
        }
        reader.read("along_m", mark.alongM);
        reader.read("across_m", mark.acrossM);
        reader.read("above_m", mark.aboveM);
        reader.read("heading_deg", mark.headingDeg);
        reader.read("pitch_deg", mark.pitchDeg);
        reader.read("fov_deg", mark.fovDeg);
        double hour = -1.0;
        reader.read("local_hour", hour);
        if (table->contains("local_hour"))
        {
            mark.localHour = hour;
        }
        reader.read("weather", mark.weather);
        double visit = -1.0;
        reader.read("visit_s", visit);
        if (table->contains("visit_s"))
        {
            mark.visitS = visit;
        }
        if (mark.name.empty() || mark.aboveM < 0.0 || std::abs(mark.pitchDeg) > 90.0 ||
            mark.fovDeg < 10.0 || mark.fovDeg > 120.0 ||
            (mark.localHour && (hour < 0.0 || hour >= 24.0)) || (mark.visitS && visit < 0.0))
        {
            reader.fail(
                "a bookmark needs a name, a height of 0 or more, a pitch within 90 degrees, "
                "a field of view of 10..120, an hour of 0..24 and a visit of 0 seconds or more",
                reader.line());
        }
    }
}

/// The clouds a file puts in chosen places, and the shower it leaves falling.
void readDrawnSky(TableReader& climate, ClimateSpec& spec, std::optional<ScenarioError>& error)
{
    for (const toml::table* table : climate.tables("clouds"))
    {
        TableReader reader(*table, "climate.clouds", error);
        reader.allowOnly(
            {"band", "along_m", "across_m", "half_along_m", "half_across_m", "amount"});
        CloudSiteSpec& site = spec.clouds.emplace_back();
        reader.read("band", site.band);
        reader.read("along_m", site.alongM);
        reader.read("across_m", site.acrossM);
        reader.read("half_along_m", site.halfAlongM);
        reader.read("half_across_m", site.halfAcrossM);
        reader.read("amount", site.amount);
    }
    if (const toml::table* table = climate.table("shower"))
    {
        TableReader reader(*table, "climate.shower", error);
        reader.allowOnly({"band", "along_m", "across_m", "radius_m"});
        ShowerSpec& shower = spec.shower.emplace();
        reader.read("band", shower.band);
        reader.read("along_m", shower.alongM);
        reader.read("across_m", shower.acrossM);
        reader.read("radius_m", shower.radiusM);
    }
}

void readJourney(TableReader& top, Scenario& scenario, std::optional<ScenarioError>& error)
{
    const toml::table* table = top.table("journey");
    if (table == nullptr)
    {
        return;
    }
    TableReader reader(*table, "journey", error);
    reader.allowOnly({"from", "to", "from_landmark_along_m", "from_landmark_across_m",
                      "to_landmark_along_m", "to_landmark_across_m"});
    JourneySpec& journey = scenario.journey.emplace();
    reader.read("from", journey.from);
    reader.read("to", journey.to);
    reader.read("from_landmark_along_m", journey.fromLandmark.y);
    reader.read("from_landmark_across_m", journey.fromLandmark.x);
    reader.read("to_landmark_along_m", journey.toLandmark.y);
    reader.read("to_landmark_across_m", journey.toLandmark.x);
    const auto marked = [&](const std::string& name) {
        return std::ranges::find(scenario.bookmarks, name, &Bookmark::name) !=
               scenario.bookmarks.end();
    };
    if (journey.from == journey.to || !marked(journey.from) || !marked(journey.to))
    {
        reader.fail("a journey goes from one bookmark to another", reader.line());
    }
}

void readSkyAndDay(TableReader& top, Scenario& scenario, std::optional<ScenarioError>& error)
{
    if (const toml::table* sky = top.table("sky"))
    {
        TableReader reader(*sky, "sky", error);
        reader.allowOnly({"location", "start", "utc_offset_hours"});
        reader.read("location", scenario.sky.location);
        reader.read("start", scenario.sky.start);
        reader.read("utc_offset_hours", scenario.sky.utcOffsetHours);
    }
    if (const toml::table* day = top.table("day"))
    {
        TableReader reader(*day, "day", error);
        reader.allowOnly(
            {"enabled", "day_length_hours", "sunrise_hour", "noon_angle_deg", "night_angle_deg"});
        reader.read("enabled", scenario.day.enabled);
        reader.read("day_length_hours", scenario.day.dayLengthHours);
        reader.read("sunrise_hour", scenario.day.sunriseHour);
        reader.read("noon_angle_deg", scenario.day.noonAngleDeg);
        reader.read("night_angle_deg", scenario.day.nightAngleDeg);
    }
    if (const toml::table* climate = top.table("climate"))
    {
        TableReader reader(*climate, "climate", error);
        reader.allowOnly({"cloud_base_m", "cloud_top_m", "cloudiness", "raininess", "wind_speed_ms",
                          "mistiness", "year_days", "season_swing_hours", "season_at_epoch",
                          "cloud_wind_ms", "clouds", "shower"});
        reader.read("cloud_base_m", scenario.climate.cloudBaseM);
        reader.read("cloud_top_m", scenario.climate.cloudTopM);
        reader.read("cloudiness", scenario.climate.cloudiness);
        reader.read("raininess", scenario.climate.raininess);
        reader.read("wind_speed_ms", scenario.climate.windSpeedMS);
        reader.read("mistiness", scenario.climate.mistiness);
        reader.read("year_days", scenario.climate.yearDays);
        reader.read("season_swing_hours", scenario.climate.seasonSwingHours);
        reader.read("season_at_epoch", scenario.climate.seasonAtEpoch);
        reader.read("cloud_wind_ms", scenario.climate.cloudWindMS);
        readDrawnSky(reader, scenario.climate, error);
    }
}

/// Problems with the day and the climate (the habitat has its own validate()).
void dayAndClimateProblems(const Scenario& scenario, std::vector<std::string>& problems)
{
    const DayScheduleSpec& day = scenario.day;
    if (day.dayLengthHours < 1.0 || day.dayLengthHours > 23.0)
    {
        problems.emplace_back("the day must last between 1 and 23 hours");
    }
    if (day.sunriseHour < 0.0 || day.sunriseHour >= 24.0)
    {
        problems.emplace_back("sunrise must fall at an hour of 0 to 24");
    }
    if (day.noonAngleDeg < 20.0 || day.noonAngleDeg > 85.0)
    {
        problems.emplace_back("the noon mirror angle must be between 20 and 85 degrees");
    }
    if (day.nightAngleDeg < 90.0 || day.nightAngleDeg > 150.0)
    {
        problems.emplace_back(
            "the night mirror angle must be between 90 and 150 degrees, or sunlight still gets in "
            "at midnight");
    }
    if (const double headroom = headroomM(scenario.habitat);
        scenario.climate.cloudTopM > 0.8 * headroom)
    {
        problems.push_back(
            std::format("the cloud deck must stay well inside the habitat: its top belongs below "
                        "{:.0f} m, not {:.0f} m",
                        0.8 * headroom, scenario.climate.cloudTopM));
    }
    if (!validClimate(scenario.climate))
    {
        problems.emplace_back(
            "the climate needs a cloud deck 50 m or more above the floor (top above base), "
            "cloudiness, raininess and mistiness of 0..1, wind up to 40 m/s, a year of "
            "1..10000 days and a season swing of 0..8 hours; clouds in chosen places need a size, "
            "and an amount of -1..1");
    }
}

/// Problems with where and when the visit starts.
void skyAndStartProblems(const Scenario& scenario, std::vector<std::string>& problems)
{
    if (std::abs(scenario.sky.utcOffsetHours) > 14.0)
    {
        problems.emplace_back("the habitat's clock must be within 14 hours of UTC");
    }
    const HabitatSpec& spec  = scenario.habitat;
    const int          bands = bandCount(spec);
    if (scenario.start.band < 0 || scenario.start.band >= bands)
    {
        problems.push_back(
            spec.kind == HabitatKind::ONEILL_CYLINDER
                ? std::format("this habitat has valleys 0 to {}, so the visit cannot "
                              "start in valley {}",
                              bands - 1, scenario.start.band)
                : std::format("this habitat has one band of land (band 0), so the visit cannot "
                              "start on band {}",
                              scenario.start.band));
    }
    const auto there = [&](const auto& drawn) { return drawn.band >= 0 && drawn.band < bands; };
    if (!std::ranges::all_of(scenario.climate.clouds, there) ||
        (scenario.climate.shower && !there(*scenario.climate.shower)) ||
        !std::ranges::all_of(scenario.bookmarks, [&](const Bookmark& mark) {
            return !mark.band || (*mark.band >= 0 && *mark.band < bands);
        }))
    {
        problems.emplace_back(
            "a bookmark, a cloud or the shower is over a band of land the habitat does not have");
    }
    // Along an O'Neill cylinder's valley is z; the other kinds' land goes round the axis.
    const double halfAlong = spec.kind == HabitatKind::ONEILL_CYLINDER
                                 ? std::max(0.5 * spec.lengthM, 0.0)
                                 : kPi * spec.radiusM;
    if (std::abs(scenario.start.alongM) > halfAlong)
    {
        problems.push_back(
            std::format("the visit starts outside the habitat: it must begin within {:.0f} m of "
                        "the middle, not {:.0f} m",
                        halfAlong, scenario.start.alongM));
    }
}

std::string_view boolean(bool value)
{
    return value ? "true" : "false";
}

void writeEndcap(std::string& out, std::string_view table, const EndcapSpec& endcap)
{
    out += std::format("\n[habitat.{}]\nshape = {}\n", table,
                       tomlString(endcapShapeName(endcap.shape)));
    if (endcap.shape == EndcapShape::CONICAL_RAMP)
    {
        out += std::format(
            "ramp_slope_deg = {}\nramp_top_radius_fraction = {}\nupper_slope_deg = {}\n"
            "hub_radius_m = {}\n",
            number(endcap.rampSlopeDeg), number(endcap.rampTopRadiusFraction),
            number(endcap.upperSlopeDeg), number(endcap.hubRadiusM));
    }
}

/// The [habitat] table's own keys and the shape tables of its kind.
void writeShape(std::string& out, const HabitatSpec& spec)
{
    out += std::format("[habitat]\ntype = {}\nradius_m = {}\n",
                       tomlString(habitatKindKey(spec.kind)), number(spec.radiusM));
    if (spec.kind == HabitatKind::ONEILL_CYLINDER || spec.kind == HabitatKind::KALPANA_CYLINDER ||
        spec.kind == HabitatKind::BISHOP_RING)
    {
        out += std::format("length_m = {}\n", number(spec.lengthM));
    }
    out += std::format("surface_gravity_g = {}\n", number(spec.surfaceGravityG));
    if (spec.kind == HabitatKind::ONEILL_CYLINDER)
    {
        out += std::format("strip_pairs = {}\nwindow_fraction = {}\n", spec.stripPairs,
                           number(spec.windowFraction));
    }
    out += std::format("population_density_per_km2 = {}\n", number(spec.populationDensityPerKm2));
    switch (spec.kind)
    {
        case HabitatKind::ONEILL_CYLINDER:
            writeEndcap(out, "sunward_endcap", spec.sunwardEndcap);
            writeEndcap(out, "antisunward_endcap", spec.antisunwardEndcap);
            break;
        case HabitatKind::STANFORD_TORUS:
        {
            const TorusSpec& torus = spec.torus;
            out += std::format(
                "\n# The tube around the wheel, and what connects it to the hub.\n"
                "[habitat.torus]\ntube_radius_m = {}\nhub_radius_m = {}\nspokes = {}\n"
                "spoke_radius_m = {}\nland_half_angle_deg = {}\nceiling_window_share = {}\n"
                "sections = {}\nshield_m = {}\n",
                number(torus.tubeRadiusM), number(torus.hubRadiusM), torus.spokes,
                number(torus.spokeRadiusM), number(torus.landHalfAngleDeg),
                number(torus.ceilingWindowShare), torus.sections, number(torus.shieldM));
            break;
        }
        case HabitatKind::BERNAL_SPHERE:
            out += std::format(
                "\n# The band of land around the equator, and the windows at the poles.\n"
                "[habitat.sphere]\nland_latitude_deg = {}\nwindow_latitude_deg = {}\n",
                number(spec.sphere.landLatitudeDeg), number(spec.sphere.windowLatitudeDeg));
            break;
        case HabitatKind::BISHOP_RING:
            out += std::format("\n[habitat.ring]\nwall_height_m = {}\nsun_tilt_deg = {}\n",
                               number(spec.ring.wallHeightM), number(spec.ring.sunTiltDeg));
            break;
        case HabitatKind::KALPANA_CYLINDER:
            break;
    }
}

}  // namespace

astro::SimTime SkySpec::defaultStartTime()
{
    return astro::fromCalendar(
        {.year = 2045, .month = 6, .day = 15, .hour = 9, .minute = 0, .second = 0.0});
}

std::string ScenarioError::describe() const
{
    return line > 0 ? std::format("line {}: {}", line, message) : message;
}

std::expected<Scenario, ScenarioError> parseScenario(std::string_view toml)
{
    toml::table root;
    try
    {
        root = toml::parse(toml);
    }
    catch (const toml::parse_error& e)
    {
        return std::unexpected(ScenarioError{.message = std::string(e.description()),
                                             .line    = static_cast<int>(e.source().begin.line)});
    }

    Scenario                     scenario;
    std::optional<ScenarioError> error;
    TableReader                  top(root, "top level", error);
    top.allowOnly({"format_version", "generator_version", "title", "description", "habitat",
                   "start", "sky", "day", "climate", "bookmarks", "journey"});
    top.read("format_version", scenario.formatVersion);
    top.read("generator_version", scenario.generatorVersion);
    top.read("title", scenario.title);
    top.read("description", scenario.description);
    if (!error && scenario.formatVersion > Scenario::kFormatVersion)
    {
        return std::unexpected(ScenarioError{
            .message = std::format("file format {} is newer than this program supports ({})",
                                   scenario.formatVersion, Scenario::kFormatVersion),
            .line    = 0});
    }
    if (const toml::table* habitat = top.table("habitat"))
    {
        readHabitat(*habitat, scenario.habitat, error);
    }
    if (const toml::table* start = top.table("start"))
    {
        TableReader reader(*start, "start", error);
        reader.allowOnly({"band", "along_m", "across_m", "heading_deg", "valley", "z_m"});
        reader.read("valley", scenario.start.band);  // the names before M8
        reader.read("z_m", scenario.start.alongM);
        reader.read("band", scenario.start.band);
        reader.read("along_m", scenario.start.alongM);
        reader.read("across_m", scenario.start.acrossM);
        reader.read("heading_deg", scenario.start.headingDeg);
    }
    readSkyAndDay(top, scenario, error);
    readBookmarks(top, scenario, error);
    readJourney(top, scenario, error);
    if (error)
    {
        return std::unexpected(*error);
    }
    if (const auto problems = validate(scenario.habitat); !problems.empty())
    {
        const toml::node* habitat = root.get("habitat");
        return std::unexpected(ScenarioError{.message = problems.front(),
                                             .line    = habitat != nullptr ? lineOf(*habitat) : 0});
    }
    std::vector<std::string> settings;
    dayAndClimateProblems(scenario, settings);
    skyAndStartProblems(scenario, settings);
    if (!settings.empty())
    {
        return std::unexpected(ScenarioError{.message = settings.front(), .line = 0});
    }
    return scenario;
}

namespace
{

std::string strokeRows(const std::vector<PlanStroke>& strokes)
{
    std::string out = "[";
    for (const PlanStroke& s : strokes)
    {
        out += std::format("{}[{}, {}, {}, {}, {}, {}]", out.size() > 1 ? ", " : "", number(s.x0),
                           number(s.y0), number(s.r0), number(s.x1), number(s.y1), number(s.r1));
    }
    return out + "]";
}

/// Which band of land something is on, left out where it is the first (most have only one).
std::string bandLine(int band)
{
    return band != 0 ? std::format("band = {}\n", band) : std::string();
}

/// What a file draws by hand; nothing when it draws nothing, so files without any stay as they
/// were.
void writeDrawnTerrain(std::string& out, const TerrainSpec& terrain)
{
    const TerrainSpec plain;
    if (terrain.lakeDepthM != plain.lakeDepthM || terrain.floodplainM != plain.floodplainM ||
        terrain.rimHeightM != plain.rimHeightM || terrain.rimWidthM != plain.rimWidthM)
    {
        out += std::format(
            "lake_depth_m = {}\nfloodplain_m = {}\nrim_height_m = {}\nrim_width_m = {}\n",
            number(terrain.lakeDepthM), number(terrain.floodplainM), number(terrain.rimHeightM),
            number(terrain.rimWidthM));
    }
    for (const LakeSpec& lake : terrain.lakes)
    {
        out += std::format(
            "\n[[habitat.terrain.lakes]]\n{}along_m = {}\nacross_m = {}\nwater = {}\nislands = "
            "{}\n",
            bandLine(lake.band), number(lake.alongM), number(lake.acrossM), strokeRows(lake.water),
            strokeRows(lake.islands));
    }
    for (const HillSpec& hill : terrain.hills)
    {
        out += std::format(
            "\n[[habitat.terrain.hills]]\n{}along_m = {}\nacross_m = {}\nhalf_along_m = {}\n"
            "half_across_m = {}\nheight_m = {}\n",
            bandLine(hill.band), number(hill.alongM), number(hill.acrossM), number(hill.halfAlongM),
            number(hill.halfAcrossM), number(hill.heightM));
    }
    for (const TreeSite& tree : terrain.trees)
    {
        out += std::format(
            "\n[[habitat.terrain.trees]]\n{}along_m = {}\nacross_m = {}\nspecies = \"{}\"\n"
            "height_m = {}\nturn_deg = {}\n",
            bandLine(tree.band), number(tree.alongM), number(tree.acrossM),
            kTreeSpeciesKeys.at(static_cast<std::size_t>(tree.species)), number(tree.heightM),
            number(tree.turnDeg));
    }
    for (const GladeSpec& glade : terrain.glades)
    {
        out += std::format(
            "\n[[habitat.terrain.glades]]\n{}along_m = {}\nacross_m = {}\nradius_m = {}\n",
            bandLine(glade.band), number(glade.alongM), number(glade.acrossM),
            number(glade.radiusM));
    }
}

/// What the climate has only if the file says so.
void writeDrawnSky(std::string& out, const ClimateSpec& climate)
{
    if (climate.cloudWindMS > 0.0)
    {
        out += std::format("cloud_wind_ms = {}\n", number(climate.cloudWindMS));
    }
    if (climate.shower)
    {
        out += std::format("\n[climate.shower]\n{}along_m = {}\nacross_m = {}\nradius_m = {}\n",
                           bandLine(climate.shower->band), number(climate.shower->alongM),
                           number(climate.shower->acrossM), number(climate.shower->radiusM));
    }
    for (const CloudSiteSpec& site : climate.clouds)
    {
        out += std::format(
            "\n[[climate.clouds]]\n{}along_m = {}\nacross_m = {}\nhalf_along_m = {}\n"
            "half_across_m = {}\namount = {}\n",
            bandLine(site.band), number(site.alongM), number(site.acrossM), number(site.halfAlongM),
            number(site.halfAcrossM), number(site.amount));
    }
}

void writeTownsAndRailway(std::string& out, const HabitatSpec& spec)
{
    for (const TownSite& town : spec.settlements.towns)
    {
        out += std::format(
            "\n[[habitat.settlements.towns]]\n{}along_m = {}\nacross_m = {}\nheading_deg = {}\n"
            "half_length_m = {}\nhalf_width_m = {}\n",
            bandLine(town.band), number(town.alongM), number(town.acrossM), number(town.headingDeg),
            number(town.halfLengthM), number(town.halfWidthM));
        if (town.landing)
        {
            out += std::format("landing_along_m = {}\nlanding_across_m = {}\n",
                               number(town.landing->alongM), number(town.landing->acrossM));
        }
    }
    for (const RailwaySpec& railway : spec.railways)
    {
        std::string route;
        for (const PlanStop& stop : railway.route)
        {
            route += std::format("{}[{}, {}]", route.empty() ? "" : ", ", number(stop.acrossM),
                                 number(stop.alongM));
        }
        out += std::format(
            "\n{}\n{}route = [{}]\ntrain_passes_at_s = {}\nshow_along_m = {}\n"
            "cars_per_train = {}\n",
            spec.railways.size() > 1 ? "[[habitat.railway]]" : "[habitat.railway]",
            bandLine(railway.band), route, number(railway.trainPassesAtS),
            number(railway.showAlongM), railway.carsPerTrain);
        if (railway.tightestCurveM != RailwaySpec{}.tightestCurveM)
        {
            out += std::format("tightest_curve_m = {}\n", number(railway.tightestCurveM));
        }
        if (const std::optional<double> across = railway.showAcrossM)
        {
            out += std::format("show_across_m = {}\n", number(*across));
        }
    }
}

}  // namespace

std::string serializeBookmark(const Bookmark& mark)
{
    std::string out = std::format(
        "\n[[bookmarks]]\nname = {}\ncaption = {}\nalong_m = {}\nacross_m = {}\nabove_m = {}\n"
        "heading_deg = {}\npitch_deg = {}\nfov_deg = {}\n",
        tomlString(mark.name), tomlString(mark.caption), number(mark.alongM), number(mark.acrossM),
        number(mark.aboveM), number(mark.headingDeg), number(mark.pitchDeg), number(mark.fovDeg));
    if (mark.band)
    {
        out += std::format("band = {}\n", *mark.band);
    }
    if (mark.localHour)
    {
        out += std::format("local_hour = {}\n", number(*mark.localHour));
    }
    if (!mark.weather.empty())
    {
        out += std::format("weather = {}\n", tomlString(mark.weather));
    }
    if (mark.visitS)
    {
        out += std::format("visit_s = {}\n", number(*mark.visitS));
    }
    return out;
}

std::string serializeScenario(const Scenario& scenario)
{
    const HabitatSpec& spec = scenario.habitat;
    std::string        out;
    out += "# StarshipSimulator habitat scenario\n";
    out +=
        std::format("format_version = {}\ngenerator_version = {}\ntitle = {}\n",
                    scenario.formatVersion, scenario.generatorVersion, tomlString(scenario.title));
    if (!scenario.description.empty())
    {
        out += std::format("description = {}\n", tomlString(scenario.description));
    }
    out += "\n# Spin axis +Z points at the Sun. Gravity comes from spin: omega^2 * radius.\n";
    writeShape(out, spec);
    out += "\n# 45 degrees puts the sun overhead; 90 is sunset.\n";
    out += std::format("[habitat.mirrors]\nopening_angle_deg = {}\nreflectivity = {}\n",
                       number(spec.mirrors.openingAngleDeg), number(spec.mirrors.reflectivity));
    if (spec.mirrors.farEndShare != 1.0 || spec.mirrors.highestSunDeg != 40.0 ||
        spec.mirrors.skyGlass != 0.0)
    {
        out += std::format("sky_glass = {}\n", number(spec.mirrors.skyGlass));
        out += std::format("far_end_share = {}\nhighest_sun_deg = {}\n",
                           number(spec.mirrors.farEndShare), number(spec.mirrors.highestSunDeg));
    }
    if (spec.kind == HabitatKind::ONEILL_CYLINDER)
    {
        out += "\n# The counter-rotating partner cylinder, alongside (axis to axis).\n";
        out += std::format("[habitat.partner]\nenabled = {}\nseparation_m = {}\n",
                           boolean(spec.partner.enabled), number(spec.partner.separationM));
    }
    out += std::format("\n[habitat.atmosphere]\nsurface_pressure_kpa = {}\ntemperature_k = {}\n",
                       number(spec.atmosphere.surfacePressurePa / 1000.0),
                       number(spec.atmosphere.temperatureK));
    if (spec.atmosphere.aerosolPerKm != AtmosphereSpec{}.aerosolPerKm)
    {
        out += std::format("aerosol_per_km = {}\n", number(spec.atmosphere.aerosolPerKm));
    }
    const TerrainSpec& terrain = spec.terrain;
    out += std::format(
        "\n[habitat.terrain]\nseed = {}\nhill_height_m = {}\nmountain_height_m = {}\n"
        "feature_size_m = {}\nriver_width_m = {}\nlakes_per_valley = {}\nlake_radius_m = {}\n"
        "forest_cover = {}\n",
        terrain.seed, number(terrain.hillHeightM), number(terrain.mountainHeightM),
        number(terrain.featureSizeM), number(terrain.riverWidthM), terrain.lakesPerValley,
        number(terrain.lakeRadiusM), number(terrain.forestCover));
    writeDrawnTerrain(out, terrain);
    const SettlementSpec& settlements = spec.settlements;
    out += std::format(
        "\n[habitat.settlements]\ntowns_per_valley = {}\ntown_radius_m = {}\n"
        "farms_per_valley = {}\n",
        settlements.townsPerValley, number(settlements.townRadiusM), settlements.farmsPerValley);
    writeTownsAndRailway(out, spec);
    out += std::format(
        "\n# Where the visit begins: on a band of land, along and across it from its middle.\n"
        "[start]\nband = {}\nalong_m = {}\nacross_m = {}\nheading_deg = {}\n",
        scenario.start.band, number(scenario.start.alongM), number(scenario.start.acrossM),
        number(scenario.start.headingDeg));
    out += std::format("\n# Where the habitat is and when the visit begins (UTC).\n# Locations: {}",
                       locationKeyList());
    out += std::format("\n[sky]\nlocation = {}\nstart = {}\nutc_offset_hours = {}\n",
                       tomlString(astro::locationKey(scenario.sky.location)),
                       tomlString(astro::formatIsoTime(scenario.sky.start)),
                       number(scenario.sky.utcOffsetHours));
    const DayScheduleSpec& day = scenario.day;
    out += "\n# The mirrors' daily swing (local time): 90 degrees at sunrise and sunset.\n";
    out += std::format(
        "[day]\nenabled = {}\nday_length_hours = {}\nsunrise_hour = {}\nnoon_angle_deg = {}\n"
        "night_angle_deg = {}\n",
        boolean(day.enabled), number(day.dayLengthHours), number(day.sunriseHour),
        number(day.noonAngleDeg), number(day.nightAngleDeg));
    const ClimateSpec& climate = scenario.climate;
    out += "\n# Weather: the cloud deck over the valleys, how often it rains, and the year.\n";
    out += std::format(
        "[climate]\ncloud_base_m = {}\ncloud_top_m = {}\ncloudiness = {}\nraininess = {}\n"
        "wind_speed_ms = {}\nmistiness = {}\nyear_days = {}\nseason_swing_hours = {}\n"
        "season_at_epoch = {}\n",
        number(climate.cloudBaseM), number(climate.cloudTopM), number(climate.cloudiness),
        number(climate.raininess), number(climate.windSpeedMS), number(climate.mistiness),
        number(climate.yearDays), number(climate.seasonSwingHours), number(climate.seasonAtEpoch));
    writeDrawnSky(out, climate);
    for (const Bookmark& mark : scenario.bookmarks)
    {
        out += serializeBookmark(mark);
    }
    if (scenario.journey)
    {
        const JourneySpec& journey = *scenario.journey;
        out += std::format(
            "\n[journey]\nfrom = {}\nto = {}\nfrom_landmark_along_m = {}\n"
            "from_landmark_across_m = {}\nto_landmark_along_m = {}\nto_landmark_across_m = {}\n",
            tomlString(journey.from), tomlString(journey.to), number(journey.fromLandmark.y),
            number(journey.fromLandmark.x), number(journey.toLandmark.y),
            number(journey.toLandmark.x));
    }
    return out;
}

std::string describeHabitat(const HabitatSpec& spec)
{
    const HabitatMetrics metrics  = computeMetrics(spec);
    const double         landKm2  = metrics.landAreaM2 / 1e6;
    const char*          material = materialClassName(metrics.material);
    switch (spec.kind)
    {
        case HabitatKind::ONEILL_CYLINDER:
            break;
        case HabitatKind::KALPANA_CYLINDER:
            return std::format("{:.0f} m across, {:.0f} m long, {:.2f} g, {:.2f} km2 of land, {}",
                               2.0 * spec.radiusM, spec.lengthM, spec.surfaceGravityG, landKm2,
                               material);
        case HabitatKind::STANFORD_TORUS:
            return std::format(
                "a {:.1f} km wheel with a {:.0f} m tube, {:.2f} g, {:.2f} km2 of land, {}",
                2.0 * spec.radiusM / 1000.0, 2.0 * spec.torus.tubeRadiusM, spec.surfaceGravityG,
                landKm2, material);
        case HabitatKind::BERNAL_SPHERE:
            return std::format("a {:.0f} m sphere, {:.2f} g, {:.2f} km2 of land, {}",
                               2.0 * spec.radiusM, spec.surfaceGravityG, landKm2, material);
        case HabitatKind::BISHOP_RING:
            return std::format("a {:.0f} km ring, {:.0f} km wide, {:.2f} g, {:.0f} km2 of land, {}",
                               2.0 * spec.radiusM / 1000.0, spec.lengthM / 1000.0,
                               spec.surfaceGravityG, landKm2, material);
    }
    return std::format("{:.1f} km across, {:.0f} km long, {:.2f} g, {:.0f} km2 of land, {}",
                       2.0 * spec.radiusM / 1000.0, spec.lengthM / 1000.0, spec.surfaceGravityG,
                       landKm2, material);
}

std::vector<std::string> validateScenario(const Scenario& scenario)
{
    std::vector<std::string> problems = validate(scenario.habitat);
    if (!habitatKindBuilt(scenario.habitat.kind))
    {
        problems.push_back(
            std::format("a {} cannot be built yet", habitatKindName(scenario.habitat.kind)));
    }
    dayAndClimateProblems(scenario, problems);
    skyAndStartProblems(scenario, problems);
    return problems;
}

std::expected<Scenario, ScenarioError> loadScenario(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return std::unexpected(
            ScenarioError{.message = std::format("cannot open {}", utf8String(path)), .line = 0});
    }
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    auto              scenario = parseScenario(text);
    if (!scenario)
    {
        scenario.error().message =
            std::format("{}: {}", utf8String(path.filename()), scenario.error().message);
    }
    return scenario;
}

std::expected<void, std::string> saveScenario(const Scenario&              scenario,
                                              const std::filesystem::path& path)
{
    std::error_code ignored;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ignored);
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        return std::unexpected(std::format("cannot write {}", utf8String(path)));
    }
    file << serializeScenario(scenario);
    if (!file)
    {
        return std::unexpected(std::format("failed writing {}", utf8String(path)));
    }
    return {};
}

}  // namespace StarshipSimulator
