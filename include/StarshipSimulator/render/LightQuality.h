#pragma once

#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"

namespace StarshipSimulator
{

/// How finely the sun's shadows and the dimmer light in corners are drawn.
struct LightQuality
{
    gpu::ShadowSettings shadows;
    float               ambientOcclusion = 0.72F;  // strength; 0 leaves its passes out

    /// For slower machines: coarser shadow maps, and no ambient occlusion.
    [[nodiscard]] static LightQuality lighter()
    {
        return {.shadows = {.resolution = 1536}, .ambientOcclusion = 0.0F};
    }
};

}  // namespace StarshipSimulator
