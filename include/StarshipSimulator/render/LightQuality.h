#pragma once

#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"

namespace StarshipSimulator
{

/// How finely the sun's shadows, the dimmer light in corners and the picture itself are drawn.
struct LightQuality
{
    gpu::ShadowSettings shadows;
    float               ambientOcclusion = 0.72F;  // strength; 0 leaves its passes out
    // The scene's size for the window's, each way: drawn smaller, it is enlarged to fill it.
    float pictureShare = 1.0F;

    /// For slower machines: coarser shadow maps, no ambient occlusion, and under half the pixels.
    [[nodiscard]] static LightQuality lighter()
    {
        return {.shadows = {.resolution = 1536}, .ambientOcclusion = 0.0F, .pictureShare = 0.67F};
    }
};

}  // namespace StarshipSimulator
