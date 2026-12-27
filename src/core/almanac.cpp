#include "StarshipSimulator/core/almanac.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/astro/ephemeris.h"
#include "StarshipSimulator/core/astro/sky_objects.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/day_schedule.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/habitat/metrics.h"
#include "StarshipSimulator/core/habitat/mirror_optics.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/RotatingFrame.h"
#include "StarshipSimulator/core/units.h"

namespace StarshipSimulator
{

namespace
{

/// Flies a body from the floor until it comes back to it, and returns how far around the floor it
/// landed from where it started: positive spinward.
double landedOffBy(const HabitatGeometry& geometry, const Vec3d& start, const Vec3d& velocity)
{
    const RotatingFrame frame(geometry.omega());
    const double        radius = geometry.radius();
    const BodyState     from{.position = start, .velocity = velocity};
    const auto          outside = [&](double t) {
        const BodyState at = propagateFreeFlight(frame, from, t);
        return std::hypot(at.position.x, at.position.y) >= radius;
    };
    // Bracket the landing, then close in on it.
    double high = 0.05;
    while (!outside(high) && high < 600.0)
    {
        high *= 2.0;
    }
    double low = 0.0;
    for (int step = 0; step < 80; ++step)
    {
        const double middle            = 0.5 * (low + high);
        (outside(middle) ? high : low) = middle;
    }
    const BodyState landed = propagateFreeFlight(frame, from, high);
    // Both points are at angle 0 to start with, so the landing angle is the whole story.
    return std::remainder(std::atan2(landed.position.y, landed.position.x), 2.0 * kPi) * radius;
}

std::string metres(double value)
{
    if (std::abs(value) < 1.0)
    {
        return std::format("{:.1f} cm", value * 100.0);
    }
    return std::abs(value) < 1000.0 ? std::format("{:.1f} m", value)
                                    : std::format("{:.2f} km", value / 1000.0);
}

std::string hoursMinutes(double hour)
{
    const double wrapped = std::fmod(std::fmod(hour, 24.0) + 24.0, 24.0);
    return std::format("{:02}:{:02}", static_cast<int>(wrapped),
                       static_cast<int>((wrapped - std::floor(wrapped)) * 60.0));
}

/// Where you are: the numbers that change as you walk about.
AlmanacPage standingHere(const AlmanacState& state)
{
    const HabitatGeometry& geometry = *state.geometry;
    const double           radius   = std::hypot(state.eye.x, state.eye.y);
    const double           gravity  = geometry.gravityAt(radius);
    const double           floor    = geometry.gravityAt(geometry.radius());
    const double           pressure = geometry.spec().atmosphere.surfacePressurePa *
                                      pressureRatioAt(geometry.omega(), geometry.radius(), radius,
                                                      geometry.spec().atmosphere.temperatureK);
    const double           speed    = glm::length(state.velocity);
    const double           coriolis = 2.0 * geometry.omega() * speed;

    const bool sphere = geometry.kind() == HabitatKind::BERNAL_SPHERE;
    const bool torus  = geometry.kind() == HabitatKind::STANFORD_TORUS;
    // On a sphere the floor under you is nearer the axis the farther you are from the equator (in
    // a torus, the farther up the tube's side).
    const double below = sphere || torus ? geometry.floorRadiusAt(state.eye.z) : geometry.radius();

    AlmanacPage page;
    page.title = "Standing where you are";
    page.story =
        "Gravity here is made by the spin, and the spin only reaches you through the floor. Climb "
        "toward the axis and it fades away in proportion to how far out you are: at the axis "
        "there is none at all, and the air is thinner because nothing is holding it down.";
    page.facts.push_back(
        {.label = "Distance from the axis",
         .value = metres(radius),
         .note  = std::format("{:.0f}% of the way out to the floor{}", 100.0 * radius / below,
                              sphere || torus ? " under you" : "")});
    std::string weight;
    if (sphere && floor > 0.0)
    {
        const double latitude = radiansToDegrees(std::atan2(std::abs(state.eye.z), radius));
        weight = std::format("{:.0f}% of what it is at the equator; you are {:.0f} degrees from it",
                             100.0 * gravity / floor, latitude);
    }
    else if (torus && floor > 0.0)
    {
        weight =
            std::format("{:.0f}% of what it is at the bottom of the tube", 100.0 * gravity / floor);
    }
    else if (floor > 0.0)
    {
        weight = std::format("{:.0f}% of what it is on the floor", 100.0 * gravity / floor);
    }
    page.facts.push_back({.label = "Gravity",
                          .value = std::format("{:.3f} g", gravity / units::kStandardGravity),
                          .note  = weight});
    page.facts.push_back({.label = "Air pressure",
                          .value = std::format("{:.1f} kPa", pressure / 1000.0),
                          .note  = "it thins toward the axis, as on a mountain"});
    page.facts.push_back(
        {.label = "Coriolis on you now",
         .value = std::format("{:.3f} m/s^2", coriolis),
         .note = speed > 0.05 && gravity > 0.0
                     ? std::format("moving at {:.1f} m/s: {:.1f}% of your weight, pushing sideways",
                                   speed, 100.0 * coriolis / gravity)
                     : std::string("stand still and there is none; it only acts on what moves")});
    return page;
}

/// Whether the habitat is Kalpana One: a short cylinder lit through its glass ends.
bool kalpana(const AlmanacState& state)
{
    return state.geometry->kind() == HabitatKind::KALPANA_CYLINDER;
}

/// Whether the habitat is a Bernal sphere: a belt of land round its equator, windows at the poles.
bool sphere(const AlmanacState& state)
{
    return state.geometry->kind() == HabitatKind::BERNAL_SPHERE;
}

/// Whether the habitat is a Stanford torus: land round the bottom of a tube bent into a wheel.
bool torus(const AlmanacState& state)
{
    return state.geometry->kind() == HabitatKind::STANFORD_TORUS;
}

/// Whether the habitat is small enough to count its land in hectares and its people one by one.
bool small(const HabitatMetrics& metrics)
{
    return metrics.landAreaM2 < 1e7;
}

/// Whether the habitat's air makes weather of its own, and what kind.
std::string_view weatherRoom(const AlmanacState& state)
{
    if (torus(state))
    {
        return "too little for weather of its own: no cloud forms under the ceiling, only a "
               "morning mist";
    }
    return kalpana(state) || sphere(state)
               ? "enough for weather of its own: a low deck of cloud, rain and mist"
               : "enough for weather of its own: cloud, rain and mist over the valleys";
}

/// What kind of hoop the habitat is, for the hull's story.
const char* hoopName(const AlmanacState& state)
{
    if (sphere(state))
    {
        return "sphere";
    }
    return torus(state) ? "wheel" : "cylinder";
}

AlmanacPage theHabitat(const AlmanacState& state)
{
    const HabitatSpec&    spec    = state.geometry->spec();
    const HabitatMetrics& metrics = state.metrics;

    AlmanacPage page;
    page.title = "This habitat";
    if (torus(state))
    {
        const HabitatGeometry& geometry = *state.geometry;
        const TorusSpec&       tube     = spec.torus;
        page.story                      = std::format(
            "A wheel turning once a minute, with the land round the bottom of its rim: a tube "
            "bent into a ring. This is the Stanford torus, drawn up at a NASA summer study at "
            "Stanford in 1975 for ten thousand people. The land climbs the tube's sides on "
            "either hand and is terraced on up to the ceiling; the half of the ceiling facing the "
            "hub is glass. There is no far side overhead: only the ceiling, {} up, and through "
            "its windows the rest of the wheel. {} spokes lead up to the hub, where there is next "
            "to no gravity.",
            metres(2.0 * tube.tubeRadiusM), tube.spokes);
        page.facts.push_back(
            {.label = "Size",
             .value = std::format("a wheel {} across, its tube {}", metres(2.0 * spec.radiusM),
                                  metres(2.0 * tube.tubeRadiusM)),
             .note  = std::format(
                 "{} round; the land {} wide; a hub {} across", metres(2.0 * kPi * spec.radiusM),
                 metres(2.0 * geometry.band(0).halfWidthM), metres(2.0 * tube.hubRadiusM))});
    }
    else if (sphere(state))
    {
        const HabitatGeometry& geometry = *state.geometry;
        const double           edge     = geometry.floorZMax();
        page.story                      = std::format(
            "A sphere turning in sunlight, with the land on the inside of it: the shape of Island "
            "One, the first settlement Gerard O'Neill drew up, in the 1970s. A belt of land runs "
            "round its equator, and beyond it the ground climbs toward the poles, which are "
            "windows. (O'Neill grew the food in rings outside; here the fields share the land.) "
            "What is up there is more of the same ground, {} away.",
            metres(2.0 * spec.radiusM));
        page.facts.push_back(
            {.label = "Size",
             .value = std::format("a sphere {:.0f} m across", 2.0 * spec.radiusM),
             .note  = std::format(
                 "a belt of land {} wide and {} round; the ground climbs {} each way to the polar "
                 "slopes",
                 metres(2.0 * geometry.band(0).halfWidthM), metres(2.0 * kPi * spec.radiusM),
                 metres(spec.radiusM - geometry.floorRadiusAt(edge)))});
    }
    else if (kalpana(state))
    {
        page.story = std::format(
            "A short, wide cylinder turning in sunlight, with the land on the inside of it: "
            "Kalpana "
            "One, drawn up in 2007 as a first settlement small enough to build. Its sides have no "
            "windows. The land runs once round the inside, from one glass end to the other, and "
            "the light comes in through the ends. What is up there is more of the same ground, "
            "{} away.",
            metres(2.0 * spec.radiusM));
        page.facts.push_back(
            {.label = "Size",
             .value =
                 std::format("{:.0f} m across, {:.0f} m long", 2.0 * spec.radiusM, spec.lengthM),
             .note = std::format("a loop of land {} round", metres(2.0 * kPi * spec.radiusM))});
    }
    else
    {
        page.story =
            "A cylinder turning in sunlight, with the land on the inside of it. Three strips of "
            "ground alternate with three windows the length of the hull, and outside each window a "
            "mirror leans in to throw the sun onto the valley opposite. There is no dome over your "
            "head: what is up there is more of the same ground, eight kilometres away.";
        page.facts.push_back(
            {.label = "Size",
             .value = std::format("{:.1f} km across, {:.1f} km long", 2.0 * spec.radiusM / 1000.0,
                                  spec.lengthM / 1000.0),
             .note  = std::format("{} valleys and {} windows", spec.stripPairs, spec.stripPairs)});
    }
    page.facts.push_back(
        {.label = "Land",
         .value = small(metrics) ? std::format("{:.0f} hectares", metrics.landAreaM2 / 1e4)
                                 : std::format("{:.0f} km^2", metrics.landAreaM2 / 1e6),
         .note  = small(metrics) ? std::format("room for about {:.0f} people", metrics.population)
                                 : std::format("room for about {:.1f} million people",
                                               metrics.population / 1e6)});
    page.facts.push_back({.label = "Volume of air",
                          .value = metrics.volumeM3 < 1e9
                                       ? std::format("{:.0f} million m^3", metrics.volumeM3 / 1e6)
                                       : std::format("{:.0f} km^3", metrics.volumeM3 / 1e9),
                          .note  = std::string(weatherRoom(state))});
    if (state.towns > 0)
    {
        page.facts.push_back({.label = "Settled",
                              .value = std::format("{} towns, {} farms", state.towns, state.farms),
                              .note  = state.treeMillions < 0.1
                                           ? std::format("{} buildings and {:.0f} trees",
                                                         state.buildings, state.treeMillions * 1e6)
                                           : std::format("{} buildings and {:.1f} million trees",
                                                         state.buildings, state.treeMillions)});
    }
    if (state.tramLines > 0)
    {
        std::string lines = std::format("{} lines and {} stops, counting the lifts up to the hub",
                                        state.tramLines, state.tramStops);
        if (kalpana(state))
        {
            lines = std::format("a loop round the land, with {} stops", state.tramStops);
        }
        else if (sphere(state))
        {
            lines =
                std::format("a loop round the land and a funicular up to a window, with {} stops",
                            state.tramStops);
        }
        else if (torus(state))
        {
            lines = std::format(
                "a tram round the ring and a lift up each spoke to the hub, with "
                "{} stops",
                state.tramStops);
        }
        page.facts.push_back({.label = "Transit",
                              .value = std::format("{:.0f} km of track", state.trackKm),
                              .note  = lines});
    }
    return page;
}

AlmanacPage spinAndGravity(const AlmanacState& state)
{
    const HabitatGeometry& geometry = *state.geometry;
    const HabitatMetrics&  metrics  = state.metrics;
    const double           drop     = dropDeflection(geometry, 1.5);
    const double           jump     = jumpDeflection(geometry, 3.5);
    const double           half     = radiusForGravity(geometry, 0.5);

    AlmanacPage page;
    page.title = "Spin and gravity";
    page.story =
        "Nothing here falls, strictly speaking: the floor accelerates up into you. That is enough "
        "to stand on and to pour a drink with, but it is not quite gravity, and anything that "
        "leaves the floor gives the difference away. Let go of something and it lands a little "
        "behind you; jump, and you come down a little in front.";
    page.facts.push_back(
        {.label = "Spin",
         .value = std::format("{:.3f} rpm, one turn every {:.0f} s", metrics.rpm, metrics.periodS),
         .note  = std::format("the floor is moving at {:.0f} m/s", metrics.rimSpeed)});
    page.facts.push_back(
        {.label = "Floor gravity",
         .value = std::format("{:.2f} g", metrics.floorGravity / units::kStandardGravity),
         .note  = std::format("{:.1f}% weaker at your head than at your feet",
                              100.0 * metrics.headToFootGradient)});
    page.facts.push_back({.label = "Half gravity",
                          .value = metres(geometry.radius() - half),
                          .note  = "climb that far toward the axis and you weigh half as much"});
    const char* where = geometry.kind() == HabitatKind::BERNAL_SPHERE ? " (on the equator)" : "";
    page.facts.push_back(
        {.label = "Drop something from 1.5 m",
         .value = metres(std::abs(drop)),
         .note  = std::format("{}{}",
                              drop < 0.0 ? "it lands that far behind the spin, not straight down"
                                         : "it lands that far ahead of the spin",
                              where)});
    page.facts.push_back({.label = "Jump at 3.5 m/s",
                          .value = metres(std::abs(jump)),
                          .note  = jump > 0.0 ? "you come down that far ahead of where you left"
                                              : "you come down that far behind where you left"});
    page.facts.push_back(
        {.label = "Walking",
         .value = std::format("{:.1f}% of your weight", 100.0 * metrics.coriolisWalkingRatio),
         .note  = "the sideways push at a walking pace; you feel it on stairs"});
    if (torus(state))
    {
        // A spoke's lift climbs at 10 m/s: the push is sideways, round the wheel.
        const double push = 2.0 * geometry.omega() * 10.0;
        page.facts.push_back(
            {.label = "Riding a lift up a spoke",
             .value = std::format("{:.2f} m/s^2 sideways", push),
             .note  = std::format("{:.0f}% of your weight at the bottom, and more than all of it "
                                  "near the hub: the lift's walls hold you",
                                  100.0 * push / metrics.floorGravity)});
    }
    return page;
}

/// Kalpana One's day: mirrors outside the glass ends, shuttered at night.
AlmanacPage theShutters(const AlmanacState& state)
{
    const HabitatGeometry& geometry = *state.geometry;
    const double           angle    = state.mirrorAngleRad;
    const double           daylight = daylightFactor(angle);
    const auto             beams    = sunBeams(geometry, angle);
    const double           beyond   = beams.empty() || !beams.front().image
                                          ? 0.0
                                          : beams.front().image->z - geometry.profile().zMax();
    const double           rim = geometry.floorRadiusAt(geometry.profile().zMax());  // of the glass
    const double           sunUp = radiansToDegrees(std::atan2(rim, std::max(beyond, 1e-3)));

    AlmanacPage page;
    if (geometry.kind() == HabitatKind::BERNAL_SPHERE)
    {
        const double lowest = radiansToDegrees(
            polarWindowElevation(degreesToRadians(90.0), geometry.spec().sphere.windowLatitudeDeg));
        page.title = "The polar windows and the day";
        page.story = std::format(
            "The axis points at the Sun, so sunlight arrives along it, end on. Mirrors round each "
            "polar window fold that light in over the pole, and the day schedule sets them: the "
            "steeper they stand, the higher the light comes in. It never comes in lower than "
            "{:.0f} degrees above the window's rim, or none of "
            "it would get past the rim to the equator. The walls between the land and the glass "
            "are solid, so each window lights mostly the far half of the land. At night shutters "
            "close over the mirrors, and the windows show the stars.",
            lowest);
        page.facts.push_back(
            {.label = "Mirror angle now",
             .value = std::format("{:.0f} degrees", radiansToDegrees(angle)),
             .note  = std::format("45 is noon, 90 sunset; past 90 the shutters close")});
        page.facts.push_back(
            {.label = "The light",
             .value =
                 daylight > 0.0 ? std::format("{:.0f} degrees up", sunUp) : std::string("none"),
             .note = daylight > 0.0 ? "above each window's rim, coming in over both poles at once"
                                    : "the shutters are closed and the windows show the stars"});
        page.facts.push_back({.label = "Local time",
                              .value = hoursMinutes(state.localHour),
                              .note  = std::format("sunrise {}, sunset {}, a {:.1f} hour day",
                                                   hoursMinutes(state.day.sunriseHour),
                                                   hoursMinutes(sunsetHour(state.day)),
                                                   state.weather.dayLengthHours)});
        page.facts.push_back({.label = "Daylight",
                              .value = std::format("{:.0f}%", 100.0 * daylight),
                              .note  = "of what the mirrors can deliver at noon"});
        page.facts.push_back(
            {.label = "Windows",
             .value = std::format("{:.0f} hectares of glass", state.metrics.windowAreaM2 / 1e4),
             .note  = std::format("the caps round the two poles, beyond {:.0f} degrees of latitude",
                                  geometry.spec().sphere.windowLatitudeDeg)});
        return page;
    }
    page.title = "The shutters and the day";
    page.story =
        "The axis points at the pole of the ecliptic, square to the sunlight, so no sunlight "
        "falls along it. Mirrors outside each glass end catch the Sun and fold its light in "
        "through the glass, and the day schedule sets them as it sets the mirrors of a bigger "
        "cylinder: the steeper they stand, the higher the light comes in. At night shutters close "
        "over them, and the ends show the stars.";
    page.facts.push_back(
        {.label = "Mirror angle now",
         .value = std::format("{:.0f} degrees", radiansToDegrees(angle)),
         .note  = std::format("45 is noon, 90 sunset; past 90 the shutters close")});
    page.facts.push_back(
        {.label = "The light",
         .value = daylight > 0.0 ? std::format("{:.0f} degrees up", sunUp) : std::string("none"),
         .note  = daylight > 0.0 ? "at the ends, coming in from both at once"
                                 : "the shutters are closed and the ends show the stars"});
    page.facts.push_back(
        {.label = "Local time",
         .value = hoursMinutes(state.localHour),
         .note  = std::format("sunrise {}, sunset {}, a {:.1f} hour day",
                              hoursMinutes(state.day.sunriseHour),
                              hoursMinutes(sunsetHour(state.day)), state.weather.dayLengthHours)});
    page.facts.push_back({.label = "Daylight",
                          .value = std::format("{:.0f}%", 100.0 * daylight),
                          .note  = "of what the mirrors can deliver at noon"});
    page.facts.push_back(
        {.label = "Windows",
         .value = std::format("{:.0f} hectares of glass", state.metrics.windowAreaM2 / 1e4),
         .note  = std::format("the two ends, each {} across", metres(2.0 * geometry.radius()))});
    return page;
}

/// A torus's day: the mirror over the hub, the ring of mirrors round it, the louvres.
AlmanacPage theHubMirrors(const AlmanacState& state)
{
    const HabitatSpec& spec     = state.geometry->spec();
    const double       angle    = state.mirrorAngleRad;
    const double       daylight = daylightFactor(angle);
    const double       lean     = radiansToDegrees(hubLightTilt(angle));

    AlmanacPage page;
    page.title = "The hub's mirrors and the day";
    page.story = std::format(
        "The wheel's axis points at the pole of the ecliptic, so the Sun is always off to the "
        "side and the wheel never has to be turned to follow it. Over the hub hangs a flat mirror "
        "at 45 degrees that does not turn with the wheel: it is turned once a year to face the "
        "Sun, and sends the sunlight down the axis onto a ring of mirrors round the hub, which "
        "throw it straight out along every radius, through the windows in the tube's ceiling. "
        "The day schedule sets the ring: at noon the light comes straight down, in the evening "
        "it leans across the tube, and at night the louvres close. In the 1975 design the "
        "windows were louvres inside a shield of lunar soil {} thick, which stops cosmic rays "
        "but lets reflected light round; here you see straight out.",
        metres(spec.torus.shieldM));
    page.facts.push_back({.label = "Mirror angle now",
                          .value = std::format("{:.0f} degrees", radiansToDegrees(angle)),
                          .note = std::format("45 is noon, 90 sunset; past 90 the louvres close")});
    std::string light = std::format("leaning {:.0f} degrees across the tube", lean);
    if (daylight <= 0.0)
    {
        light = "none";
    }
    else if (lean < 0.5)
    {
        light = "straight down from the hub";
    }
    page.facts.push_back({.label = "The light",
                          .value = light,
                          .note  = daylight > 0.0
                                       ? "the ceiling's metal shades whatever cannot see the hub"
                                       : "the louvres are closed and the windows show the stars"});
    page.facts.push_back(
        {.label = "Local time",
         .value = hoursMinutes(state.localHour),
         .note  = std::format("sunrise {}, sunset {}, a {:.1f} hour day",
                              hoursMinutes(state.day.sunriseHour),
                              hoursMinutes(sunsetHour(state.day)), state.weather.dayLengthHours)});
    page.facts.push_back({.label = "Daylight",
                          .value = std::format("{:.0f}%", 100.0 * daylight),
                          .note  = "of what the mirrors can deliver at noon"});
    page.facts.push_back(
        {.label = "Windows",
         .value = std::format("{:.0f} hectares of glass", state.metrics.windowAreaM2 / 1e4),
         .note  = std::format("{:.0f}% of the tube's ceiling, the part facing the hub",
                              100.0 * spec.torus.ceilingWindowShare)});
    return page;
}

AlmanacPage theMirrors(const AlmanacState& state)
{
    const double angle    = state.mirrorAngleRad;
    const double daylight = daylightFactor(angle);
    const double sunUp    = radiansToDegrees(sunElevation(angle));

    AlmanacPage page;
    if (torus(state))
    {
        return theHubMirrors(state);
    }
    if (kalpana(state) || sphere(state))
    {
        return theShutters(state);
    }
    page.title = "The mirrors and the day";
    page.story =
        "The axis points at the sun, so sunlight arrives along it, end on. Outside each window a "
        "mirror hinged at the far end leans in and throws that light down the length of the "
        "habitat onto the valley opposite. Swing the mirror and the sun's image walks along the "
        "sky from one end to the other: morning, noon, evening. It is the same end every time -- "
        "there is no east or west in here, only sunward and anti-sunward.";
    page.facts.push_back({.label = "Mirror angle now",
                          .value = std::format("{:.0f} degrees", radiansToDegrees(angle)),
                          .note  = std::format("45 is noon, 90 sunset; past 90 no light gets in")});
    page.facts.push_back(
        {.label = "The sun's image",
         .value = daylight > 0.0 ? std::format("{:.0f} degrees up", sunUp) : std::string("below"),
         .note  = daylight > 0.0 ? "toward the anti-sunward end, where it rises and sets"
                                 : "the mirrors are shut and the windows show the stars"});
    page.facts.push_back(
        {.label = "Local time",
         .value = hoursMinutes(state.localHour),
         .note  = std::format("sunrise {}, sunset {}, a {:.1f} hour day",
                              hoursMinutes(state.day.sunriseHour),
                              hoursMinutes(sunsetHour(state.day)), state.weather.dayLengthHours)});
    page.facts.push_back({.label = "Daylight",
                          .value = std::format("{:.0f}%", 100.0 * daylight),
                          .note  = "of what the mirrors can deliver at noon"});
    page.facts.push_back(
        {.label = "Windows",
         .value = std::format("{:.0f} km^2 of glass", state.metrics.windowAreaM2 / 1e6),
         .note  = "you can walk out onto them and watch the stars sweep past under your feet"});
    return page;
}

AlmanacPage theHull(const AlmanacState& state)
{
    const HabitatMetrics& metrics = state.metrics;

    AlmanacPage page;
    page.title = "What it is made of";
    page.story = std::format(
        "A spinning hoop has to hold itself together against the weight of its own rotation, and "
        "the sum that decides whether it can be built does not care how big it is: only how fast "
        "the rim is moving. That is why a {} at one gravity can be made of steel, and why a "
        "ring the size of a continent cannot be made of anything that exists.",
        hoopName(state));
    page.facts.push_back(
        {.label = "The hull must hold",
         .value = std::format("{:.3f} MJ/kg", metrics.hoopSpecificStrength / 1e6),
         .note =
             "strength divided by density: the same number for any size of hoop at this speed"});
    page.facts.push_back({.label = "Which means",
                          .value = materialClassName(metrics.material),
                          .note  = buildableToday(metrics.material)
                                       ? "buildable with materials we have today"
                                       : "needs materials that do not exist yet"});
    page.facts.push_back({.label = "Rim speed",
                          .value = std::format("{:.0f} m/s", metrics.rimSpeed),
                          .note  = "what the hull is holding on to"});
    if (torus(state))
    {
        page.facts.push_back(
            {.label = "The shield",
             .value = std::format("{} of lunar soil", metres(state.geometry->spec().torus.shieldM)),
             .note  = "round the tube, not turning with it, so it adds nothing to what the hull "
                      "must hold"});
    }
    return page;
}

/// How much air there is to see through, and what weather it makes.
std::string airStory(const AlmanacState& state)
{
    const HabitatGeometry& geometry = *state.geometry;
    if (torus(state))
    {
        return std::format(
            "Only {} of air lies between you and the ceiling, and through its windows you look "
            "across the wheel through empty space. No cloud forms under a ceiling so low; mist "
            "lies in the bottom of the tube in the early morning. The study chose half an "
            "atmosphere: oxygen at nearly the pressure you breathe at sea level, with less "
            "nitrogen, so the hull has less to hold in.",
            metres(geometry.spanAcrossM()));
    }
    if (kalpana(state) || sphere(state))
    {
        return std::format(
            "{} of air lies between you and the ground overhead: enough to soften the far side a "
            "little, not to hide it. The inside of the habitat is still its own weather system, "
            "with a low deck of cloud that can close over the far side altogether.",
            metres(2.0 * geometry.radius()));
    }
    return "Eight kilometres of air lies between you and the ground overhead -- about as much as "
           "you look through straight up on Earth. That is why the far side is not sharp: it is "
           "behind a veil of the same blue that makes a distant hill blue, and it is lit by "
           "sunlight that has come the same distance. The whole inside of the habitat is its own "
           "weather system.";
}

AlmanacPage theAir(const AlmanacState& state)
{
    const HabitatGeometry& geometry   = *state.geometry;
    const AtmosphereSpec&  atmosphere = geometry.spec().atmosphere;
    const HabitatMetrics&  metrics    = state.metrics;

    AlmanacPage page;
    page.title = "The air and the view";
    page.story = airStory(state);
    page.facts.push_back({.label = "Pressure at the floor",
                          .value = std::format("{:.1f} kPa", atmosphere.surfacePressurePa / 1000.0),
                          .note  = std::format("{:.0f}% of it still there at the axis",
                                               100.0 * metrics.axisPressureRatio)});
    page.facts.push_back(
        {.label = "Temperature at the axis",
         .value = std::format("{:.0f} K colder", metrics.axisTemperatureDropK),
         .note  = "if the air were left to mix freely, as it is in a tall column on Earth"});
    page.facts.push_back({.label = torus(state) ? "Up to the ceiling" : "Across the habitat",
                          .value = metres(geometry.spanAcrossM()),
                          .note  = torus(state) ? "of air between you and the glass"
                                                : "of air between you and the land overhead"});
    page.facts.push_back({.label = "The weather now",
                          .value = std::format("{:.0f}% cloud", 100.0 * state.weather.cloudCover),
                          .note = state.weather.rain > 0.05
                                      ? std::format("raining; the ground is {:.0f}% wet",
                                                    100.0 * state.weather.wetness)
                                      : std::format("wind {:.1f} m/s {}", state.weather.windAlongMS,
                                                    kalpana(state) || sphere(state) || torus(state)
                                                        ? "round the land"
                                                        : "along the valley")});
    return page;
}

AlmanacPage theSkyOutside(const AlmanacState& state)
{
    const HabitatMetrics& metrics = state.metrics;

    AlmanacPage page;
    page.title = "The sky outside";
    page.story =
        kalpana(state)
            ? std::format(
                  "The stars outside are the real ones, in their real places, for the date on the "
                  "clock. They do not rise and set: they circle. The axis points at the pole of "
                  "the ecliptic, so through each glass end the whole sky turns round that pole "
                  "once every {:.0f} seconds. The Sun, the planets, Earth and the Moon all lie "
                  "near the ecliptic, beside the habitat, where the hull hides them.",
                  metrics.periodS)
            : "The stars outside are the real ones, in their real places, for the date on the "
              "clock. They do not rise and set: they sweep. The habitat turns once every couple of "
              "minutes, so the whole sky wheels past the windows at a pace you can watch, around "
              "the point the axis is aimed at. Everything else -- the planets, the Earth, the "
              "Moon -- keeps its own time.";
    if (torus(state))
    {
        page.story = std::format(
            "The stars outside are the real ones, in their real places, for the date on the "
            "clock. The axis points at the pole of the ecliptic, and the windows face the hub, "
            "so through them the whole sky streams past once every {:.0f} seconds. The Sun, the "
            "planets, Earth and the Moon all lie near the ecliptic, which is the plane of the "
            "wheel: most of the time the far side of the ring hides them. Look just above it or "
            "below it.",
            metrics.periodS);
    }
    if (sphere(state))
    {
        page.story = std::format(
            "The stars outside are the real ones, in their real places, for the date on the "
            "clock. They do not rise and set: they circle. The axis points at the Sun, so "
            "through each polar window the whole sky turns round the point straight ahead "
            "once every {:.0f} seconds. The Sun itself is hidden behind the mirrors, and "
            "the planets, Earth and the Moon lie off to the side, behind the walls.",
            metrics.periodS);
    }
    page.facts.push_back({.label = "Where this is",
                          .value = astro::locationName(state.location),
                          .note  = "the habitat holds station here"});
    page.facts.push_back(
        {.label = "The sky sweeps past at",
         .value = std::format("{:.2f} degrees a second", 360.0 / metrics.periodS),
         .note  = std::format("a full turn every {:.0f} seconds", metrics.periodS)});
    if (state.sky != nullptr)
    {
        for (const astro::VisibleBody& body : state.sky->bodies)
        {
            if (body.body == astro::Body::EARTH || body.body == astro::Body::MOON)
            {
                page.facts.push_back(
                    {.label = body.body == astro::Body::EARTH ? "Earth" : "The Moon",
                     .value = std::format("{:.2f} degrees across",
                                          radiansToDegrees(2.0 * body.angularRadius)),
                     .note  = std::format("{:.0f}% lit ({}), {:.0f} thousand km away",
                                          100.0 * astro::illuminatedFraction(body),
                                          astro::phaseName(astro::illuminatedFraction(body)),
                                          body.distanceKm / 1e3)});
            }
        }
    }
    if (state.partner)
    {
        page.facts.push_back(
            {.label = "The partner cylinder",
             .value = metres(state.partnerSeparationM),
             .note  = "turning the other way, so the pair has no net spin to fight"});
    }
    return page;
}

}  // namespace

double radiusForGravity(const HabitatGeometry& geometry, double fraction)
{
    return geometry.radius() * std::clamp(fraction, 0.0, 1.0);  // gravity is w^2 r: linear in r
}

double dropDeflection(const HabitatGeometry& geometry, double heightM)
{
    const double radius = geometry.radius() - heightM;
    return landedOffBy(geometry, Vec3d(radius, 0.0, 0.0), Vec3d(0.0));
}

double jumpDeflection(const HabitatGeometry& geometry, double speedMS)
{
    // Straight up is toward the axis, which from (R, 0, 0) is -x.
    return landedOffBy(geometry, Vec3d(geometry.radius(), 0.0, 0.0), Vec3d(-speedMS, 0.0, 0.0));
}

std::vector<AlmanacPage> almanacPages(const AlmanacState& state)
{
    if (state.geometry == nullptr)
    {
        return {};
    }
    return {theHabitat(state), standingHere(state), spinAndGravity(state), theMirrors(state),
            theAir(state),     theHull(state),      theSkyOutside(state)};
}

}  // namespace StarshipSimulator
