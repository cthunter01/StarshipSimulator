#include "StarshipSimulator/render/passes/CloudPass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/clouds.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"
#include "StarshipSimulator/render/pipeline.h"
#include "StarshipSimulator/render/texture.h"

namespace StarshipSimulator
{

namespace
{

// The light volume: round the habitat, along it, and up through the deck.
constexpr std::uint32_t kLightAround = 512;
constexpr std::uint32_t kLightAlong  = 256;
constexpr std::uint32_t kLightSlices = 20;
// It is laid out in the clouds' own frame, where only the sun moves, so a few slices a frame keep
// up with it.
constexpr std::uint32_t kSlicesPerFrame = 3;

constexpr std::uint32_t kShadeAround = 1024;
constexpr std::uint32_t kShadeAlong  = 512;

constexpr SDL_GPUTextureFormat kLightFormat    = SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT;
constexpr SDL_GPUTextureFormat kShadeFormat    = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
constexpr SDL_GPUTextureFormat kDistanceFormat = SDL_GPU_TEXTUREFORMAT_R16_FLOAT;

GpuSampler createSampler(SDL_GPUDevice* device, SDL_GPUFilter filter,
                         SDL_GPUSamplerAddressMode across, SDL_GPUSamplerAddressMode deep)
{
    const SDL_GPUSamplerCreateInfo info{
        .min_filter     = filter,
        .mag_filter     = filter,
        .mipmap_mode    = filter == SDL_GPU_FILTER_LINEAR ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR
                                                          : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = across,
        .address_mode_v = across,
        .address_mode_w = deep,
        .max_lod        = 1000.0F,
    };
    GpuSampler sampler(device, SDL_CreateGPUSampler(device, &info));
    if (!sampler.valid())
    {
        throw std::runtime_error(std::format("Cannot create a sampler: {}", SDL_GetError()));
    }
    return sampler;
}

GpuTexture createTarget(SDL_GPUDevice* device, SDL_GPUTextureType type, SDL_GPUTextureFormat format,
                        std::uint32_t width, std::uint32_t height, std::uint32_t depth = 1)
{
    const SDL_GPUTextureCreateInfo info{
        .type                 = type,
        .format               = format,
        .usage                = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width                = width,
        .height               = height,
        .layer_count_or_depth = depth,
        .num_levels           = 1,
        .sample_count         = SDL_GPU_SAMPLECOUNT_1,
    };
    GpuTexture texture(device, SDL_CreateGPUTexture(device, &info));
    if (!texture.valid())
    {
        throw std::runtime_error(std::format("Cannot create a {}x{}x{} cloud texture: {}", width,
                                             height, depth, SDL_GetError()));
    }
    return texture;
}

GpuGraphicsPipeline createFullscreen(SDL_GPUDevice* device, const ShaderLibrary& shaders,
                                     std::string_view fragmentName, SDL_GPUTextureFormat format)
{
    const GpuShader     vertex   = shaders.load("fullscreen.vert");
    const GpuShader     fragment = shaders.load(fragmentName);
    PipelineDescription description;
    description.vertexShader   = vertex.get();
    description.fragmentShader = fragment.get();
    description.colorFormat    = format;
    return createPipeline(device, description, fragmentName);
}

SDL_GPUColorTargetInfo target(SDL_GPUTexture* texture, bool keep = false)
{
    return {
        .texture  = texture,
        .load_op  = keep ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE,
        .store_op = SDL_GPU_STOREOP_STORE,
        .cycle    = !keep,
    };
}

}  // namespace

CloudPass::CloudPass(SDL_GPUDevice* device, const ShaderLibrary& shaders,
                     const SceneFormats& formats)
  : device_(device),
    color_(formats.color),
    light_(createFullscreen(device, shaders, "cloud_light.frag", kLightFormat)),
    shadeMap_(createFullscreen(device, shaders, "cloud_shade.frag", kShadeFormat)),
    distance_(createFullscreen(device, shaders, "cloud_distance.frag", kDistanceFormat)),
    march_(createFullscreen(device, shaders, "clouds.frag", formats.color)),
    wrapping_(createSampler(device, SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
                            SDL_GPU_SAMPLERADDRESSMODE_REPEAT)),
    layered_(createSampler(device, SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
                           SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE)),
    nearest_(createSampler(device, SDL_GPU_FILTER_NEAREST, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
                           SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE)),
    depth_(createTarget(device, SDL_GPU_TEXTURETYPE_3D, kLightFormat, kLightAround, kLightAlong,
                        kLightSlices)),
    shade_(createTarget(device, SDL_GPU_TEXTURETYPE_2D, kShadeFormat, kShadeAround, kShadeAlong))
{
    {
        const GpuShader     vertex      = shaders.load("fullscreen.vert");
        const GpuShader     fragment    = shaders.load("cloud_composite.frag");
        PipelineDescription description = scenePipeline(formats);
        description.vertexShader        = vertex.get();
        description.fragmentShader      = fragment.get();
        description.blend               = BlendMode::ALPHA;
        composite_                      = createPipeline(device, description, "clouds");
    }
    const CloudNoise noise = makeCloudNoise();
    noise_                 = createVolumeTexture(
        device,
        {.width = noise.size, .height = noise.size, .depth = noise.size, .pixels = noise.texels});
    // Until a habitat is generated: a clear sky.
    constexpr std::array<std::uint8_t, 2> kClear{0, 0};
    map_ = createSolidTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8_UNORM,
                              std::as_bytes(std::span(kClear)));
}

void CloudPass::setMap(const CloudMap& clouds)
{
    if (clouds.width == 0 || clouds.height == 0)
    {
        return;
    }
    map_ = createTexture(device_, {.width   = clouds.width,
                                   .height  = clouds.height,
                                   .format  = SDL_GPU_TEXTUREFORMAT_R8G8_UNORM,
                                   .pixels  = std::as_bytes(std::span(clouds.texels)),
                                   .mipmaps = true});
    litFor_.reset();
}

bool CloudPass::lightJumped(const gpu::HabitatUniforms& habitat,
                            const gpu::CloudUniforms&   clouds) const
{
    if (!litFor_)
    {
        return true;
    }
    const auto differ = [](const Vec4f& a, const Vec4f& b, float by) {
        return glm::any(glm::greaterThan(glm::abs(a - b), Vec4f(by)));
    };
    if (differ(Vec4f(habitat.cloud.x, habitat.cloud.y, 0.0F, 0.0F),
               Vec4f(litFor_->cloud.x, litFor_->cloud.y, 0.0F, 0.0F), 1.0F) ||
        std::abs(habitat.cloud.z - litFor_->cloud.z) > 0.04F ||
        differ(habitat.shape, litFor_->shape, 1.0F) ||
        std::abs(clouds.shower.z - litShower_) > 20.0F)
    {
        return true;
    }
    // The suns: points some kilometres off, or directions.
    const float moved = habitat.light.x > 0.5F && habitat.light.x < 1.5F ? 150.0F : 0.03F;
    for (std::size_t i = 0; i < habitat.beams.size(); ++i)
    {
        if (glm::distance(Vec3f(habitat.beams.at(i)), Vec3f(litFor_->beams.at(i))) > moved)
        {
            return true;
        }
    }
    return false;
}

void CloudPass::prepare(SDL_GPUCommandBuffer* commands, const gpu::FrameUniforms& frame,
                        const gpu::HabitatUniforms& habitat, const gpu::CloudUniforms& clouds)
{
    if (habitat.cloud.z <= 0.001F)
    {
        litFor_.reset();
        return;  // a clear sky: nothing reads the shade
    }
    SDL_PushGPUFragmentUniformData(commands, 0, &frame, sizeof(frame));
    SDL_PushGPUFragmentUniformData(commands, 1, &habitat, sizeof(habitat));
    const bool          all    = lightJumped(habitat, clouds);
    const std::uint32_t slices = all ? kLightSlices : kSlicesPerFrame;
    for (std::uint32_t k = 0; k < slices; ++k)
    {
        const gpu::CloudUniforms volume{
            .shower = clouds.shower,
            .slice =
                Vec4f((static_cast<float>(nextSlice_) + 0.5F) / static_cast<float>(kLightSlices),
                      1.0F / static_cast<float>(kLightAround),
                      1.0F / static_cast<float>(kLightAlong), 0.0F)};
        SDL_PushGPUFragmentUniformData(commands, 2, &volume, sizeof(volume));
        SDL_GPUColorTargetInfo slice = target(depth_.get(), true);
        slice.load_op                = SDL_GPU_LOADOP_DONT_CARE;
        slice.layer_or_depth_plane   = nextSlice_;
        SDL_GPURenderPass* pass      = SDL_BeginGPURenderPass(commands, &slice, 1, nullptr);
        const std::array<SDL_GPUTextureSamplerBinding, 2> inputs{{
            {.texture = map_.get(), .sampler = wrapping_.get()},
            {.texture = noise_.get(), .sampler = wrapping_.get()},
        }};
        SDL_BindGPUGraphicsPipeline(pass, light_.get());
        SDL_BindGPUFragmentSamplers(pass, 0, inputs.data(), static_cast<Uint32>(inputs.size()));
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        nextSlice_ = (nextSlice_ + 1) % kLightSlices;
    }
    if (all || nextSlice_ < kSlicesPerFrame)
    {
        litFor_    = habitat;
        litShower_ = clouds.shower.z;
    }

    const SDL_GPUColorTargetInfo shade = target(shade_.get());
    SDL_GPURenderPass*           pass  = SDL_BeginGPURenderPass(commands, &shade, 1, nullptr);
    const std::array<SDL_GPUTextureSamplerBinding, 2> inputs{{
        {.texture = map_.get(), .sampler = wrapping_.get()},
        {.texture = depth_.get(), .sampler = layered_.get()},
    }};
    SDL_BindGPUGraphicsPipeline(pass, shadeMap_.get());
    SDL_BindGPUFragmentSamplers(pass, 0, inputs.data(), static_cast<Uint32>(inputs.size()));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

void CloudPass::resize(std::uint32_t width, std::uint32_t height)
{
    const std::uint32_t w = std::max(1U, (width + 1) / 2);
    const std::uint32_t h = std::max(1U, (height + 1) / 2);
    if (w == width_ && h == height_ && clouds_.valid())
    {
        return;
    }
    distances_ = createTarget(device_, SDL_GPU_TEXTURETYPE_2D, kDistanceFormat, w, h);
    clouds_    = createTarget(device_, SDL_GPU_TEXTURETYPE_2D, color_, w, h);
    width_     = w;
    height_    = h;
}

void CloudPass::march(SDL_GPUCommandBuffer* commands, const HabitatFrame& view, std::uint32_t width,
                      std::uint32_t height)
{
    if (view.habitat->cloud.z <= 0.001F)
    {
        return;
    }
    resize(width, height);
    {
        const SDL_GPUColorTargetInfo distance = target(distances_.get());
        SDL_GPURenderPass*           pass = SDL_BeginGPURenderPass(commands, &distance, 1, nullptr);
        const SDL_GPUTextureSamplerBinding solid{.texture = view.solid, .sampler = nearest_.get()};
        SDL_BindGPUGraphicsPipeline(pass, distance_.get());
        SDL_BindGPUFragmentSamplers(pass, 0, &solid, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
    const SDL_GPUColorTargetInfo picture = target(clouds_.get());
    SDL_GPURenderPass*           pass    = SDL_BeginGPURenderPass(commands, &picture, 1, nullptr);
    const std::array<SDL_GPUTextureSamplerBinding, 5> inputs{{
        {.texture = map_.get(), .sampler = wrapping_.get()},
        {.texture = noise_.get(), .sampler = wrapping_.get()},
        {.texture = depth_.get(), .sampler = layered_.get()},
        {.texture = shade_.get(), .sampler = wrapping_.get()},
        {.texture = distances_.get(), .sampler = nearest_.get()},
    }};
    SDL_BindGPUGraphicsPipeline(pass, march_.get());
    SDL_BindGPUFragmentSamplers(pass, 0, inputs.data(), static_cast<Uint32>(inputs.size()));
    SDL_PushGPUFragmentUniformData(commands, 0, view.frame, sizeof(gpu::FrameUniforms));
    SDL_PushGPUFragmentUniformData(commands, 1, view.habitat, sizeof(gpu::HabitatUniforms));
    SDL_PushGPUFragmentUniformData(commands, 2, view.clouds, sizeof(gpu::CloudUniforms));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

void CloudPass::draw(SDL_GPURenderPass* pass, const HabitatFrame& view) const
{
    if (view.habitat->cloud.z <= 0.001F || !clouds_.valid())
    {
        return;
    }
    const std::array<SDL_GPUTextureSamplerBinding, 3> inputs{{
        {.texture = clouds_.get(), .sampler = nearest_.get()},
        {.texture = distances_.get(), .sampler = nearest_.get()},
        {.texture = view.solid, .sampler = nearest_.get()},
    }};
    SDL_BindGPUGraphicsPipeline(pass, composite_.get());
    SDL_BindGPUFragmentSamplers(pass, 0, inputs.data(), static_cast<Uint32>(inputs.size()));
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
}

}  // namespace StarshipSimulator
