#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

/// Pixels to upload into a 2D texture: tightly packed rows, top row first.
struct TextureData
{
    std::uint32_t              width  = 0;
    std::uint32_t              height = 0;
    SDL_GPUTextureFormat       format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    std::span<const std::byte> pixels;
    bool                       mipmaps = true;  // generate the full mip chain on the GPU
};

/// Creates a sampled 2D texture and uploads the pixels (via its own command buffer, submitted
/// immediately; SDL_GPU orders submissions, so later frames see the data). Throws on failure.
[[nodiscard]] GpuTexture createTexture(SDL_GPUDevice* device, const TextureData& data);

/// Bytes to upload into a 3D texture of two 8-bit channels (RG8), x fastest and z slowest.
struct VolumeData
{
    std::uint32_t                 width  = 0;
    std::uint32_t                 height = 0;
    std::uint32_t                 depth  = 0;
    std::span<const std::uint8_t> pixels;
};

/// Creates a sampled 3D texture with its full mip chain, averaged down here on the CPU, and uploads
/// it like createTexture. The sizes have to be powers of two. Throws on failure.
[[nodiscard]] GpuTexture createVolumeTexture(SDL_GPUDevice* device, const VolumeData& data);

/// A 1x1 texture of one colour, for data that is not loaded (yet).
[[nodiscard]] GpuTexture createSolidTexture(SDL_GPUDevice* device, SDL_GPUTextureFormat format,
                                            std::span<const std::byte> pixel);

/// Linear filtering with mipmaps and anisotropy; U repeats (longitude), V clamps (latitude).
[[nodiscard]] GpuSampler createMapSampler(SDL_GPUDevice* device);

}  // namespace StarshipSimulator
