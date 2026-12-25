#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/core/scenario/scenario.h"

// A postcard: the small file photo mode writes beside each picture, with everything needed to
// stand in the same place at the same moment and take exactly the same picture again.
namespace StarshipSimulator
{

/// A loose thing (a ball, a crate) that is not where the habitat put it.
struct MovedProp
{
    std::size_t index = 0;  // in the physics world; past the habitat's own, one that was thrown
    PropKind    kind  = PropKind::BALL;
    Vec3d       position{0.0};
    Quatd       orientation{1.0, 0.0, 0.0, 0.0};
    Vec3d       velocity{0.0};
    double      tint = 0.0;
};

struct Postcard
{
    static constexpr int kFormatVersion = 1;

    // The habitat: its file, and what to know it by should the file have changed since.
    std::string   habitatFile;  // "presets/NAME.toml" is the program's own, or beside the postcard
    std::string   habitatTitle;
    std::uint64_t seed             = 0;
    int           generatorVersion = Scenario::kGeneratorVersion;

    // The camera, in the habitat's own frame.
    Vec3d position{0.0};
    Quatd orientation{1.0, 0.0, 0.0, 0.0};  // camera to habitat
    float fovDeg = 50.0F;                   // vertical

    // The moment. The clock, the wind and the spin each keep their own time.
    astro::SimTime time;
    double         animationSeconds = 0.0;  // the wind, the water, the train, the birds, the people
    double         spinPhaseRad     = 0.0;
    double         gustDriftM       = 0.0;  // how far the wind has carried the gusts (gusts.h)
    double         flockDriftM      = 0.0;  // and the birds (birds.h)
    double         cloudDriftM      = 0.0;
    double         cloudTurnRad     = 0.0;
    float          mirrorAngleDeg   = 45.0F;
    bool           mirrorsFollowDay = true;

    // The weather, and whether it was held or is what that moment brings.
    bool  weatherHeld = false;
    float cloudCover  = 0.0F;
    float rain        = 0.0F;
    float wetness     = 0.0F;
    float mist        = 0.0F;
    float windMS      = 0.0F;
    bool  seasonHeld  = false;
    float season      = 0.0F;

    // The look of the picture.
    float        exposure       = 1.0F;
    bool         autoExposure   = true;
    float        haze           = 1.0F;
    float        starBrightness = 1.0F;
    float        milkyWay       = 1.0F;
    float        grade          = 0.0F;
    QualityLevel quality        = QualityLevel::STANDARD;
    float        cornerShade    = 0.72F;

    // How it was taken: the window it was composed in, how many times larger it was drawn, and
    // how many exposures were laid over each other.
    int  width        = 0;
    int  height       = 0;
    int  scale        = 1;
    int  exposures    = 1;
    bool longExposure = false;  // star trails, which only the shutter time could bring back

    std::vector<MovedProp> moved;

    /// The same view as a habitat file writes its bookmarks, to copy into one. Written as a
    /// comment; not read back.
    std::optional<Bookmark> bookmark;
};

/// Parses a postcard. Unknown keys and wrong types are errors, as in a habitat file.
[[nodiscard]] std::expected<Postcard, ScenarioError> parsePostcard(std::string_view toml);
/// Writes a postcard that parsePostcard reads back to the last bit.
[[nodiscard]] std::string serializePostcard(const Postcard& card);

[[nodiscard]] std::expected<Postcard, ScenarioError> loadPostcard(
    const std::filesystem::path& path);
[[nodiscard]] std::expected<void, std::string> savePostcard(const Postcard&              card,
                                                            const std::filesystem::path& path);

}  // namespace StarshipSimulator
