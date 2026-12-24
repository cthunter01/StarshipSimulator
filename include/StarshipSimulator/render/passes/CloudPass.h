#pragma once

#include <cstdint>
#include <optional>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/procgen/clouds.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"

namespace StarshipSimulator
{

/// The deck of cloud over the valleys, with its shadows and the passing shower. Three times a
/// frame:
///   prepare()  before anything is drawn: how much sunlight gets how far into the deck, and from
///              that the map of light and shade that every surface below reads (shade()).
///   march()    once everything solid is drawn, outside any render pass: the clouds themselves, at
///              half the picture's size, up to whatever stands in front of them.
///   draw()     in the see-through pass: lays them over the picture.
class CloudPass
{
public:
    CloudPass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats);

    /// The habitat's cloud map (see makeHabitatClouds). Throws std::runtime_error on failure.
    void setMap(const CloudMap& clouds);

    /// What surfaces read through cloudShade() in shaders/include/clouds.glsl, with its sampler.
    [[nodiscard]] SDL_GPUTexture* shade() const { return shade_.get(); }
    [[nodiscard]] SDL_GPUSampler* shadeSampler() const { return wrapping_.get(); }

    void prepare(SDL_GPUCommandBuffer* commands, const gpu::FrameUniforms& frame,
                 const gpu::HabitatUniforms& habitat, const gpu::CloudUniforms& clouds);
    void march(SDL_GPUCommandBuffer* commands, const HabitatFrame& view, std::uint32_t width,
               std::uint32_t height);
    void draw(SDL_GPURenderPass* pass, const HabitatFrame& view) const;

private:
    void resize(std::uint32_t width, std::uint32_t height);
    /// Whether the light in the deck has changed too much to catch up with a few slices a frame.
    [[nodiscard]] bool lightJumped(const gpu::HabitatUniforms& habitat,
                                   const gpu::CloudUniforms&   clouds) const;

    SDL_GPUDevice*       device_;
    SDL_GPUTextureFormat color_;
    GpuGraphicsPipeline  light_;
    GpuGraphicsPipeline  shadeMap_;
    GpuGraphicsPipeline  distance_;
    GpuGraphicsPipeline  march_;
    GpuGraphicsPipeline  composite_;
    GpuSampler           wrapping_;  // repeats every way: the map, the shade and the noise
    GpuSampler           layered_;   // the light volume: repeats round and along, not in height
    GpuSampler           nearest_;
    GpuTexture           map_;
    GpuTexture           noise_;
    GpuTexture           depth_;  // the light volume: see cloud_light.frag
    GpuTexture           shade_;
    GpuTexture           distances_;
    GpuTexture           clouds_;
    std::uint32_t        width_  = 0;
    std::uint32_t        height_ = 0;

    std::optional<gpu::HabitatUniforms> litFor_;  // what the light volume was last full for
    float                               litShower_ = 0.0F;  // and how wide the shower was then
    std::uint32_t                       nextSlice_ = 0;     // and where it is being renewed
};

}  // namespace StarshipSimulator
