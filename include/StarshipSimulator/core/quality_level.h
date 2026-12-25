#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace StarshipSimulator
{

/// How much work goes into the picture. What each level turns on: the light and the picture's size,
/// LightQuality::forLevel; how far the small things of the track reach, trackReach; the grass and
/// all that lies about, coverRecipe; and in the shaders, wherever lighterDetail and highDetail
/// (frame.glsl, from frame.time.z) are asked.
enum class QualityLevel : std::uint8_t
{
    LIGHTER  = 0,  // for a slower machine: fewer pixels, and without what is least missed
    STANDARD = 1,
    HIGH     = 2,  // for a faster one, or for a photograph
};

inline constexpr std::array<QualityLevel, 3> kQualityLevels{
    QualityLevel::LIGHTER, QualityLevel::STANDARD, QualityLevel::HIGH};

/// "lighter", "standard" or "high": how it is written on the command line and in a file.
[[nodiscard]] std::string_view qualityLevelKey(QualityLevel level);
/// The level with that key, or nothing.
[[nodiscard]] std::optional<QualityLevel> qualityLevelNamed(std::string_view key);
/// What the HUD calls it, and what it does in a sentence.
[[nodiscard]] std::string_view qualityLevelName(QualityLevel level);
[[nodiscard]] std::string_view qualityLevelMeaning(QualityLevel level);

}  // namespace StarshipSimulator
