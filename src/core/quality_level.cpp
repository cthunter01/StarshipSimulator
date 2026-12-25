#include "StarshipSimulator/core/quality_level.h"

#include <optional>
#include <string_view>

namespace StarshipSimulator
{

std::string_view qualityLevelKey(QualityLevel level)
{
    switch (level)
    {
        case QualityLevel::LIGHTER:
            return "lighter";
        case QualityLevel::STANDARD:
            return "standard";
        case QualityLevel::HIGH:
            return "high";
    }
    return "standard";
}

std::optional<QualityLevel> qualityLevelNamed(std::string_view key)
{
    for (const QualityLevel level : kQualityLevels)
    {
        if (key == qualityLevelKey(level))
        {
            return level;
        }
    }
    return std::nullopt;
}

std::string_view qualityLevelName(QualityLevel level)
{
    switch (level)
    {
        case QualityLevel::LIGHTER:
            return "Lighter, for a slower machine";
        case QualityLevel::STANDARD:
            return "Standard";
        case QualityLevel::HIGH:
            return "High detail, for a fast desktop";
    }
    return "Standard";
}

std::string_view qualityLevelMeaning(QualityLevel level)
{
    switch (level)
    {
        case QualityLevel::LIGHTER:
            return "Under half the pixels, enlarged to the window. Coarser shadows and none in "
                   "corners, thinner grass far out, simpler reflections, loose stones and rail "
                   "clips only close by.";
        case QualityLevel::STANDARD:
            return "Everything as it is meant to look.";
        case QualityLevel::HIGH:
            return "Finer shadows, also in corners. More grass, and grass, flowers and pebbles "
                   "farther off; the track's stones and clips and the trains' bogies twice as far; "
                   "finer reflections. Better pictures, much slower.";
    }
    return "";
}

}  // namespace StarshipSimulator
