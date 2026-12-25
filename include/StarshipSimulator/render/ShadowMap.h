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

/// The sun's shadow maps: a depth texture with a layer for each cascade, one for the hills' shade
/// and one for what spares receivers work (the bounds of the depths in the cascades), and the
/// sampler receivers read them with (they compare and filter themselves).
class ShadowMap
{
public:
    static constexpr SDL_GPUTextureFormat kFormat       = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    static constexpr std::uint32_t        kHillLayer    = gpu::kShadowCascades;
    static constexpr std::uint32_t        kSparingLayer = kHillLayer + 1;
    static constexpr std::uint32_t        kLayers       = kSparingLayer + 1;
    /// Texels along each side of the blocks whose bounds are kept: as SHADOW_BLOCK in shadow.glsl.
    /// A tile for each cascade's nearest depths and one for its farthest lie side by side.
    static constexpr std::uint32_t kBlock = 8;
    static_assert(2 * gpu::kShadowCascades <= kBlock);

    ShadowMap(SDL_GPUDevice* device, std::uint32_t resolution);

    /// Makes the layers this many texels across. Throws std::runtime_error when they do not fit.
    void resize(std::uint32_t resolution);

    [[nodiscard]] SDL_GPUTexture* texture() const { return texture_.get(); }
    [[nodiscard]] SDL_GPUSampler* sampler() const { return sampler_.get(); }
    [[nodiscard]] std::uint32_t   resolution() const { return resolution_; }

    /// Starts drawing one layer, cleared. The other layers keep what they hold.
    [[nodiscard]] SDL_GPURenderPass* begin(SDL_GPUCommandBuffer* commands,
                                           std::uint32_t         layer) const;

    /// Starts drawing a quarter of kSparingLayer, hillReachAcross() texels square: how far hills
    /// may be in the way of the beam that casts (quarter 0) or of the other sun (1). The rest of
    /// the layer keeps what it holds.
    [[nodiscard]] SDL_GPURenderPass* beginHillReach(SDL_GPUCommandBuffer* commands,
                                                    std::uint32_t         quarter) const;
    [[nodiscard]] std::uint32_t      hillReachAcross() const { return resolution_ / 2; }

    /// Starts drawing the strip of bounds, which keeps what it holds: a tile is boundsTile() texels
    /// square. placeBounds() then lays the strip over the top of kSparingLayer.
    [[nodiscard]] SDL_GPURenderPass* beginBounds(SDL_GPUCommandBuffer* commands) const;
    void                             placeBounds(SDL_GPUCommandBuffer* commands) const;
    [[nodiscard]] std::uint32_t      boundsTile() const { return resolution_ / kBlock; }

private:
    SDL_GPUDevice* device_;
    std::uint32_t  resolution_ = 0;
    GpuTexture     texture_;
    GpuTexture     bounds_;  // apart, as the cascades are read while it is drawn
    GpuSampler     sampler_;
};

}  // namespace StarshipSimulator
