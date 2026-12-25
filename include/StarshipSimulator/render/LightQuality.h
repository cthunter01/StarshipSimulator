#pragma once

#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"
#include "StarshipSimulator/core/quality_level.h"

namespace StarshipSimulator
{

/// How finely the sun's shadows, the dimmer light in corners and the picture itself are drawn.
struct LightQuality
{
    gpu::ShadowSettings shadows;
    float               ambientOcclusion = 0.72F;  // strength; 0 leaves its passes out
    // The scene's size for the window's, each way: drawn smaller, it is enlarged to fill it.
    float pictureShare = 1.0F;
    // The level these settings belong to. What is drawn in a plainer or a finer way, or not so far
    // or farther out, goes by it (QualityLevel says where).
    QualityLevel level = QualityLevel::STANDARD;

    /// For slower machines: coarser shadow maps, no ambient occlusion, and under half the pixels;
    /// and what is least missed is left out.
    [[nodiscard]] static LightQuality lighter()
    {
        return {.shadows          = {.resolution = 1536},
                .ambientOcclusion = 0.0F,
                .pictureShare     = 0.67F,
                .level            = QualityLevel::LIGHTER};
    }

    /// For faster ones: finer shadow maps, and more of everything small, farther off.
    [[nodiscard]] static LightQuality high()
    {
        return {.shadows = {.resolution = 4096}, .level = QualityLevel::HIGH};
    }

    [[nodiscard]] static LightQuality forLevel(QualityLevel level)
    {
        switch (level)
        {
            case QualityLevel::LIGHTER:
                return lighter();
            case QualityLevel::STANDARD:
                return {};
            case QualityLevel::HIGH:
                return high();
        }
        return {};
    }
};

}  // namespace StarshipSimulator
