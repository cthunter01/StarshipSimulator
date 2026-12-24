#include "StarshipSimulator/render/passes/EyePass.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_stdinc.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/pipeline.h"

namespace StarshipSimulator
{

namespace
{

constexpr SDL_GPUTextureFormat kFormat = SDL_GPU_TEXTUREFORMAT_R16_FLOAT;

// The scene's average, in stops, that the exposure is right for as it is: a sunlit valley with a
// little sky.
constexpr float kReading = -2.45F;
// How long the eye takes to get most of the way there.
constexpr float kSeconds = 0.9F;

GpuTexture createReading(SDL_GPUDevice* device, std::uint32_t size, std::uint32_t levels)
{
    const SDL_GPUTextureCreateInfo info{
        .type                 = SDL_GPU_TEXTURETYPE_2D,
        .format               = kFormat,
        .usage                = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width                = size,
        .height               = size,
        .layer_count_or_depth = 1,
        .num_levels           = levels,
        .sample_count         = SDL_GPU_SAMPLECOUNT_1,
    };
    return {device, SDL_CreateGPUTexture(device, &info)};
}

}  // namespace

EyePass::EyePass(SDL_GPUDevice* device, const ShaderLibrary& shaders)
  : meter_(createReading(device, kGrid, kLevels)),
    stops_{createReading(device, 1, 1), createReading(device, 1, 1)}
{
    const GpuShader     vertex = shaders.load("fullscreen.vert");
    const GpuShader     meter  = shaders.load("meter.frag");
    const GpuShader     adapt  = shaders.load("adapt.frag");
    PipelineDescription description;
    description.vertexShader   = vertex.get();
    description.colorFormat    = kFormat;
    description.fragmentShader = meter.get();
    meterPipeline_             = createPipeline(device, description, "light meter");
    description.fragmentShader = adapt.get();
    adaptPipeline_             = createPipeline(device, description, "eye");

    const SDL_GPUSamplerCreateInfo info{
        .min_filter     = SDL_GPU_FILTER_LINEAR,
        .mag_filter     = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode    = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .max_lod        = static_cast<float>(kLevels),
    };
    linear_ = GpuSampler(device, SDL_CreateGPUSampler(device, &info));
    if (!linear_.valid() || !meter_.valid() || !stops_[0].valid() || !stops_[1].valid())
    {
        throw std::runtime_error(std::format("Cannot create the light meter: {}", SDL_GetError()));
    }
}

void EyePass::adapt(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* scene,
                    const EyeSettings& settings, bool cut)
{
    const auto draw = [&](SDL_GPUTexture* target, const GpuGraphicsPipeline& pipeline,
                          std::span<const SDL_GPUTextureSamplerBinding> sources) {
        const SDL_GPUColorTargetInfo color{
            .texture  = target,
            .load_op  = SDL_GPU_LOADOP_DONT_CARE,  // every pixel is written
            .store_op = SDL_GPU_STOREOP_STORE,
        };
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline.get());
        SDL_BindGPUFragmentSamplers(pass, 0, sources.data(), static_cast<Uint32>(sources.size()));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    };
    const SDL_GPUTextureSamplerBinding picture{.texture = scene, .sampler = linear_.get()};
    draw(meter_.get(), meterPipeline_, std::span(&picture, 1));
    SDL_GenerateMipmapsForGPUTexture(commands, meter_.get());

    const bool             there = cut || !started_;
    const gpu::EyeUniforms uniforms{
        .params = Vec4f(kReading - std::log2(settings.exposure), settings.strength,
                        -settings.stopsDown, settings.stopsUp),
        .pace   = Vec4f(there ? 1.0F : 1.0F - std::exp(-2.0F * settings.frameSeconds / kSeconds),
                        static_cast<float>(kLevels - 1), 0.0F, 0.0F)};
    const std::array<SDL_GPUTextureSamplerBinding, 2> sources{{
        {.texture = meter_.get(), .sampler = linear_.get()},
        {.texture = stops_.at(current_).get(), .sampler = linear_.get()},
    }};
    current_ = 1 - current_;
    SDL_PushGPUFragmentUniformData(commands, 0, &uniforms, sizeof(uniforms));
    draw(stops_.at(current_).get(), adaptPipeline_, sources);
    started_ = true;
}

}  // namespace StarshipSimulator
