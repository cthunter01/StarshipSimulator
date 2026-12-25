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
            return "High detail";
    }
    return "Standard";
}

}  // namespace StarshipSimulator
