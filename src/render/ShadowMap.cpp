#include "StarshipSimulator/render/ShadowMap.h"

#include <cstdint>
#include <format>
#include <stdexcept>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_stdinc.h>

#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

ShadowMap::ShadowMap(SDL_GPUDevice* device, std::uint32_t resolution) : device_(device)
{
    const SDL_GPUSamplerCreateInfo info{
        .min_filter     = SDL_GPU_FILTER_NEAREST,
        .mag_filter     = SDL_GPU_FILTER_NEAREST,
        .mipmap_mode    = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    sampler_ = GpuSampler(device, SDL_CreateGPUSampler(device, &info));
    if (!sampler_.valid())
    {
        throw std::runtime_error(std::format("Cannot create a sampler: {}", SDL_GetError()));
    }
    resize(resolution);
}

void ShadowMap::resize(std::uint32_t resolution)
{
    if (resolution == resolution_)
    {
        return;
    }
    const SDL_GPUTextureCreateInfo info{
        .type   = SDL_GPU_TEXTURETYPE_2D_ARRAY,
        .format = kFormat,
        .usage  = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width  = resolution,
        .height = resolution,
        .layer_count_or_depth = kLayers,
        .num_levels           = 1,
        .sample_count         = SDL_GPU_SAMPLECOUNT_1,
    };
    SDL_GPUTextureCreateInfo strip = info;
    strip.type                     = SDL_GPU_TEXTURETYPE_2D;
    strip.usage                    = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    strip.height                   = resolution / kBlock;
    strip.layer_count_or_depth     = 1;
    texture_.reset();  // first, so there is only ever one set in memory
    bounds_.reset();
    texture_    = GpuTexture(device_, SDL_CreateGPUTexture(device_, &info));
    bounds_     = GpuTexture(device_, SDL_CreateGPUTexture(device_, &strip));
    resolution_ = resolution;
    if (!texture_.valid() || !bounds_.valid())
    {
        throw std::runtime_error(std::format("Cannot create the shadow maps: {}", SDL_GetError()));
    }
}

SDL_GPURenderPass* ShadowMap::begin(SDL_GPUCommandBuffer* commands, std::uint32_t layer) const
{
    const SDL_GPUDepthStencilTargetInfo target{
        .texture          = texture_.get(),
        .clear_depth      = 1.0F,
        .load_op          = SDL_GPU_LOADOP_CLEAR,
        .store_op         = SDL_GPU_STOREOP_STORE,
        .stencil_load_op  = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
        .cycle            = false,  // cycling would lose the layers that are kept between frames
        .layer            = static_cast<Uint8>(layer),
    };
    return SDL_BeginGPURenderPass(commands, nullptr, 0, &target);
}

SDL_GPURenderPass* ShadowMap::beginHillReach(SDL_GPUCommandBuffer* commands,
                                             std::uint32_t         quarter) const
{
    const SDL_GPUDepthStencilTargetInfo target{
        .texture          = texture_.get(),
        .load_op          = SDL_GPU_LOADOP_LOAD,
        .store_op         = SDL_GPU_STOREOP_STORE,
        .stencil_load_op  = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
        .cycle            = false,
        .layer            = static_cast<Uint8>(kSparingLayer),
    };
    SDL_GPURenderPass*    pass = SDL_BeginGPURenderPass(commands, nullptr, 0, &target);
    const std::uint32_t   half = hillReachAcross();
    const SDL_GPUViewport place{.x         = static_cast<float>(quarter * half),
                                .y         = static_cast<float>(half),
                                .w         = static_cast<float>(half),
                                .h         = static_cast<float>(half),
                                .min_depth = 0.0F,
                                .max_depth = 1.0F};
    SDL_SetGPUViewport(pass, &place);
    return pass;
}

SDL_GPURenderPass* ShadowMap::beginBounds(SDL_GPUCommandBuffer* commands) const
{
    const SDL_GPUDepthStencilTargetInfo target{
        .texture          = bounds_.get(),
        .load_op          = SDL_GPU_LOADOP_LOAD,
        .store_op         = SDL_GPU_STOREOP_STORE,
        .stencil_load_op  = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
        .cycle            = false,
    };
    return SDL_BeginGPURenderPass(commands, nullptr, 0, &target);
}

void ShadowMap::placeBounds(SDL_GPUCommandBuffer* commands) const
{
    const SDL_GPUTextureLocation from{.texture = bounds_.get()};
    const SDL_GPUTextureLocation to{.texture = texture_.get(), .layer = kSparingLayer};
    SDL_GPUCopyPass*             copy = SDL_BeginGPUCopyPass(commands);
    SDL_CopyGPUTextureToTexture(copy, &from, &to, resolution_, resolution_ / kBlock, 1, false);
    SDL_EndGPUCopyPass(copy);
}

}  // namespace StarshipSimulator
