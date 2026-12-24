#pragma once

#include <cstdint>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

/// How far casters are pushed away from the light when they are drawn (depth bias, per unit of
/// slope). Next to nothing: the receivers allow for their own slope, so feet meet their shadows.
inline constexpr float kShadowSlopeBias = 0.25F;

/// The sun's shadow maps: a depth texture with a layer for each cascade and one more for the
/// hills' shade, and the sampler receivers read them with (they compare and filter themselves).
class ShadowMap
{
public:
    static constexpr SDL_GPUTextureFormat kFormat    = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    static constexpr std::uint32_t        kHillLayer = gpu::kShadowCascades;
    static constexpr std::uint32_t        kLayers    = kHillLayer + 1;

    ShadowMap(SDL_GPUDevice* device, std::uint32_t resolution);

    /// Makes the layers this many texels across. Throws std::runtime_error when they do not fit.
    void resize(std::uint32_t resolution);

    [[nodiscard]] SDL_GPUTexture* texture() const { return texture_.get(); }
    [[nodiscard]] SDL_GPUSampler* sampler() const { return sampler_.get(); }
    [[nodiscard]] std::uint32_t   resolution() const { return resolution_; }

    /// Starts drawing one layer, cleared. The other layers keep what they hold.
    [[nodiscard]] SDL_GPURenderPass* begin(SDL_GPUCommandBuffer* commands,
                                           std::uint32_t         layer) const;

private:
    SDL_GPUDevice* device_;
    std::uint32_t  resolution_ = 0;
    GpuTexture     texture_;
    GpuSampler     sampler_;
};

}  // namespace StarshipSimulator
