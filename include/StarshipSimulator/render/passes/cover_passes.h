#pragma once

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/render/GpuGroundCover.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/GpuSettlements.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"

namespace StarshipSimulator
{

/// What covers the ground near by: grass, reeds, flowers, ferns, stones and driftwood. Placed by a
/// compute shader, then drawn before the landscape, most of which it hides close to the eye.
class CoverPass
{
public:
    CoverPass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats);

    /// Works out what is there this frame, on the tiles GpuGroundCover::prepare picked. Outside any
    /// other pass.
    void place(SDL_GPUCommandBuffer* commands, const GpuGroundCover& cover,
               const GpuLandscape& landscape, const GpuSettlements& settlements,
               const HabitatFrame& view) const;

    /// All that grows, and the gravel: before the landscape, which it hides.
    DrawStats draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                   const GpuGroundCover& cover, const HabitatFrame& view) const;

    /// The shade of the stones on the ground beside them, and then the stones themselves, or from
    /// a few metres off the shade would lie on them too: after the landscape, which it darkens.
    DrawStats drawStones(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                         const GpuGroundCover& cover, const HabitatFrame& view) const;

private:
    DrawStats drawKinds(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                        const GpuGroundCover& cover, const HabitatFrame& view,
                        bool withShade) const;

    GpuComputePipeline  place_;
    GpuGraphicsPipeline grass_;
    GpuGraphicsPipeline plants_;
    GpuGraphicsPipeline stones_;
    GpuGraphicsPipeline contacts_;
};

}  // namespace StarshipSimulator
