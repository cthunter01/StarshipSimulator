#pragma once

#include <cstdint>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/ShadowMap.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"

// Passes that work out light rather than draw things: the hills' shade, and ambient occlusion.
namespace StarshipSimulator
{

/// How high the hills' shade reaches over every place on the floor, into the shadow maps' last
/// layer (shaders/hill_shadow.frag).
class HillShadowPass
{
public:
    HillShadowPass(SDL_GPUDevice* device, const ShaderLibrary& shaders);

    void draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
              const GpuLandscape& landscape, const gpu::HabitatUniforms& habitat, int beam) const;

    /// How far away hills can be in the light's way (shaders/hill_reach.frag), into the quarter of
    /// a layer that ShadowMap::beginHillReach starts, `across` texels each way.
    void drawReach(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                   const GpuLandscape& landscape, const gpu::HabitatUniforms& habitat, int beam,
                   std::uint32_t across) const;

private:
    static void drawWith(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                         const GpuGraphicsPipeline& pipeline, const GpuLandscape& landscape,
                         const gpu::HabitatUniforms& habitat, const Vec4f& params);

    GpuGraphicsPipeline pipeline_;
    GpuGraphicsPipeline reach_;
};

/// The bounds of the depths in every block of the shadow maps' texels (shaders/shadow_bounds.frag),
/// by which receivers in the open and in deep shade know that there is nothing to work out.
class ShadowBoundsPass
{
public:
    ShadowBoundsPass(SDL_GPUDevice* device, const ShaderLibrary& shaders);

    /// Outside any render pass, once the first `cascades` cascades have been drawn. The others'
    /// bounds stay as they are.
    void draw(SDL_GPUCommandBuffer* commands, const ShadowMap& maps, std::uint32_t cascades) const;

private:
    GpuGraphicsPipeline pipeline_;
};

/// Dims the light from all round where things stand close together. Between the solid pass and the
/// see-through one: prepare() works it out at half size from the solid pass's distances, and
/// apply() multiplies it into the scene.
class AmbientOcclusionPass
{
public:
    AmbientOcclusionPass(SDL_GPUDevice* device, const ShaderLibrary& shaders,
                         const SceneFormats& formats);

    /// Outside any render pass, once `view.solid` holds this frame. `strength` 0..1 (or a little
    /// more). False when there was no room for its pictures: then leave out apply().
    bool prepare(SDL_GPUCommandBuffer* commands, const HabitatFrame& view, std::uint32_t width,
                 std::uint32_t height, float strength);
    void apply(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
               const HabitatFrame& view) const;

private:
    bool resize(std::uint32_t width, std::uint32_t height);
    void drawInto(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target,
                  const GpuGraphicsPipeline& pipeline, SDL_GPUTexture* first,
                  const SDL_GPUTextureSamplerBinding* second) const;

    SDL_GPUDevice*      device_;
    GpuGraphicsPipeline distancePipeline_;
    GpuGraphicsPipeline searchPipeline_;
    GpuGraphicsPipeline blurPipeline_;
    GpuGraphicsPipeline applyPipeline_;
    GpuSampler          nearest_;
    GpuTexture          distances_;  // half size: metres
    GpuTexture          rough_;      // before the blur
    GpuTexture          occlusion_;  // after it
    std::uint32_t       width_  = 0;
    std::uint32_t       height_ = 0;
};

}  // namespace StarshipSimulator
