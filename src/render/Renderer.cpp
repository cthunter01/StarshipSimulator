#include "StarshipSimulator/render/Renderer.h"

#include <imgui.h>
#include <imgui_impl_sdlgpu3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_surface.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/gpu_abi/shadow_cascades.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/buildings.h"
#include "StarshipSimulator/core/procgen/clouds.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/star_field.h"
#include "StarshipSimulator/core/utf8_path.h"
#include "StarshipSimulator/render/GpuDevice.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/GpuProps.h"
#include "StarshipSimulator/render/GpuSettlements.h"
#include "StarshipSimulator/render/GpuTrees.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShadowMap.h"
#include "StarshipSimulator/render/passes/CloudPass.h"
#include "StarshipSimulator/render/passes/EyePass.h"
#include "StarshipSimulator/render/passes/MarkerPass.h"
#include "StarshipSimulator/render/passes/TonemapPass.h"
#include "StarshipSimulator/render/passes/cover_passes.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"
#include "StarshipSimulator/render/passes/light_passes.h"
#include "StarshipSimulator/render/passes/sky_passes.h"
#include "StarshipSimulator/render/passes/town_passes.h"
#include "StarshipSimulator/render/pipeline.h"
#include "StarshipSimulator/render/texture.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

struct Renderer::Passes
{
    MilkyWayPass         milkyWay;
    StarPass             stars;
    PlanetPass           planets;
    BodyPass             bodies;
    HullPass             hull;
    LandscapePass        landscape;
    CoverPass            cover;
    CloudPass            clouds;
    BirdPass             birds;
    RainPass             rain;
    WaterPass            water;
    TreePass             trees;
    BuildingPass         buildings;
    TownLightPass        lampLight;
    PropPass             props;
    PeoplePass           people;
    TransitPass          transit;
    TerrainPass          terrain;
    MirrorPass           mirrors;
    GlassPass            glass;
    MarkerPass           markers;
    HillShadowPass       hillShadow;
    ShadowBoundsPass     shadowBounds;
    AmbientOcclusionPass occlusion;
    EyePass              eye;
    TonemapPass          tonemap;
    GpuGraphicsPipeline exposure;  // copies the scene into the long exposure, keeping the brightest
    GpuSampler          exposureSampler;
    GpuSampler          solidSampler;
};

namespace
{

constexpr std::uint32_t kBytesPerPixel = 4;

/// Plain linear filtering, clamped: for copying one full-screen image into another.
GpuSampler createClampSampler(SDL_GPUDevice* device)
{
    const SDL_GPUSamplerCreateInfo info{
        .min_filter     = SDL_GPU_FILTER_LINEAR,
        .mag_filter     = SDL_GPU_FILTER_LINEAR,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
    };
    GpuSampler sampler(device, SDL_CreateGPUSampler(device, &info));
    if (!sampler.valid())
    {
        throw std::runtime_error(std::format("Cannot create a sampler: {}", SDL_GetError()));
    }
    return sampler;
}

constexpr double kPropRange    = 400.0;   // m: props farther away are too small to see
constexpr double kCutM         = 60.0;    // farther than anything flies in a frame
constexpr double kTransitRange = 9000.0;  // each stretch of track knows how far off it shows

std::optional<SDL_PixelFormat> pixelFormatOf(SDL_GPUTextureFormat format)
{
    switch (format)
    {
        case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
        case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
            return SDL_PIXELFORMAT_BGRA32;
        case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
        case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB:
            return SDL_PIXELFORMAT_RGBA32;
        default:
            return std::nullopt;
    }
}

std::expected<std::filesystem::path, std::string> savePng(const std::filesystem::path& path,
                                                          SDL_PixelFormat format, void* pixels,
                                                          std::uint32_t width, std::uint32_t height)
{
    std::error_code error;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), error);
    }
    SDL_Surface* surface =
        SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), format, pixels,
                              static_cast<int>(width * kBytesPerPixel));
    if (surface == nullptr)
    {
        return std::unexpected(std::format("Cannot wrap the screenshot: {}", SDL_GetError()));
    }
    const bool saved = SDL_SavePNG(surface, utf8String(path).c_str());
    SDL_DestroySurface(surface);
    if (!saved)
    {
        return std::unexpected(std::format("Cannot save {}: {}", utf8String(path), SDL_GetError()));
    }
    return path;
}

}  // namespace

Renderer::Renderer(GpuDevice& device, std::filesystem::path shaderDirectory,
                   std::vector<GpuStar> stars)
  : device_(&device),
    stars_(std::move(stars)),
    shaders_(device.get(), std::move(shaderDirectory)),
    targets_(device.get(), chooseSceneFormats(device.get(), SDL_GPU_SAMPLECOUNT_4)),
    skyTextures_(device.get()),
    shadowMap_(device.get(), gpu::ShadowSettings{}.resolution),
    noSettlements_(std::make_unique<GpuSettlements>(device.get(), std::span<const SettlementMesh>(),
                                                    Settlements{})),
    passes_(createPasses())
{
}

Renderer::~Renderer()
{
    SDL_WaitForGPUIdle(device_->get());
}

std::unique_ptr<Renderer::Passes> Renderer::createPasses() const
{
    SDL_GPUDevice*      device  = device_->get();
    const SceneFormats& formats = targets_.formats();
    return std::make_unique<Passes>(Passes{
        .milkyWay     = MilkyWayPass(device, shaders_, formats),
        .stars        = StarPass(device, shaders_, formats, stars_),
        .planets      = PlanetPass(device, shaders_, formats),
        .bodies       = BodyPass(device, shaders_, formats),
        .hull         = HullPass(device, shaders_, formats),
        .landscape    = LandscapePass(device, shaders_, formats),
        .cover        = CoverPass(device, shaders_, formats),
        .clouds       = CloudPass(device, shaders_, formats),
        .birds        = BirdPass(device, shaders_, formats),
        .rain         = RainPass(device, shaders_, formats),
        .water        = WaterPass(device, shaders_, formats),
        .trees        = TreePass(device, shaders_, formats),
        .buildings    = BuildingPass(device, shaders_, formats),
        .lampLight    = TownLightPass(device, shaders_, formats),
        .props        = PropPass(device, shaders_, formats),
        .people       = PeoplePass(device, shaders_, formats),
        .transit      = TransitPass(device, shaders_, formats),
        .terrain      = TerrainPass(device, shaders_, formats),
        .mirrors      = MirrorPass(device, shaders_, formats),
        .glass        = GlassPass(device, shaders_, formats),
        .markers      = MarkerPass(device, shaders_, formats),
        .hillShadow   = HillShadowPass(device, shaders_),
        .shadowBounds = ShadowBoundsPass(device, shaders_),
        .occlusion    = AmbientOcclusionPass(device, shaders_, formats),
        .eye          = EyePass(device, shaders_),
        .tonemap      = TonemapPass(device, shaders_, device_->swapchainFormat()),
        .exposure =
            [&] {
                const GpuShader     vertex   = shaders_.load("fullscreen.vert");
                const GpuShader     fragment = shaders_.load("accumulate.frag");
                PipelineDescription description;
                description.vertexShader   = vertex.get();
                description.fragmentShader = fragment.get();
                description.blend          = BlendMode::LIGHTEN;
                description.colorFormat    = formats.color;
                return createPipeline(device, description, "long exposure");
            }(),
        .exposureSampler = createClampSampler(device),
        .solidSampler    = createClampSampler(device),
    });
}

std::expected<void, std::string> Renderer::reloadShaders()
{
    try
    {
        auto passes = createPasses();
        passes->clouds.setMap(clouds_);
        SDL_WaitForGPUIdle(device_->get());
        passes_ = std::move(passes);
        return {};
    }
    catch (const std::exception& e)
    {
        return std::unexpected(std::string(e.what()));
    }
}

void Renderer::setStars(std::vector<GpuStar> stars)
{
    stars_         = std::move(stars);
    passes_->stars = StarPass(device_->get(), shaders_, targets_.formats(), stars_);
}

void Renderer::setSkyImages(const SkyImages& images)
{
    if (images.milkyWay)
    {
        skyTextures_.setMilkyWay(*images.milkyWay);
    }
    if (images.earthDay && images.earthNight)
    {
        skyTextures_.setEarth(*images.earthDay, *images.earthNight);
    }
    if (images.moon)
    {
        skyTextures_.setMoon(*images.moon);
    }
}

void Renderer::setHull(const CpuMesh& hull)
{
    hull_ = uploadMesh(device_->get(), hull);
}

void Renderer::setCloudMap(const CloudMap& clouds)
{
    clouds_ = clouds;
    passes_->clouds.setMap(clouds_);
}

FrameResult Renderer::renderFrame(const SceneView& view, const FrameOptions& options)
{
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_->get());
    if (commands == nullptr)
    {
        throw std::runtime_error(
            std::format("Cannot acquire a command buffer: {}", SDL_GetError()));
    }
    SDL_GPUTexture* swapchain = nullptr;
    std::uint32_t   width     = 0;
    std::uint32_t   height    = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, device_->window(), &swapchain, &width,
                                               &height))
    {
        SDL_CancelGPUCommandBuffer(commands);
        throw std::runtime_error(std::format("Cannot acquire the swapchain: {}", SDL_GetError()));
    }

    FrameResult result{.width = width, .height = height};
    if (swapchain == nullptr || width == 0 || height == 0)
    {
        // Minimized or occluded: nothing to draw, but the command buffer must still be submitted.
        SDL_SubmitGPUCommandBuffer(commands);
        return result;
    }

    // A photograph can be rendered larger than the window and scaled down, which is the cheapest
    // anti-aliasing there is. The HUD is drawn at window size, so it never goes in an enlarged one.
    std::uint32_t scale = 1;
    if (options.stack != nullptr || (options.screenshot && !options.screenshotIncludesUi))
    {
        scale = std::clamp(options.captureScale, 1U, 4U);
    }
    const bool          fixedSize  = options.sceneWidth > 0 && options.sceneHeight > 0;
    const std::uint32_t baseWidth  = fixedSize ? options.sceneWidth : width;
    const std::uint32_t baseHeight = fixedSize ? options.sceneHeight : height;
    // Enlarged for a photograph, or drawn smaller than the window to spare a slower machine.
    const double share =
        scale > 1 ? 1.0 : std::clamp(static_cast<double>(view.quality.pictureShare), 0.25, 1.0);
    const auto sized = [&](std::uint32_t whole) {
        return std::max(1U, static_cast<std::uint32_t>(std::lround(whole * scale * share)));
    };
    std::uint32_t sceneWidth  = sized(baseWidth);
    std::uint32_t sceneHeight = sized(baseHeight);
    try
    {
        targets_.resize(sceneWidth, sceneHeight);
    }
    catch (const std::exception&)
    {
        scale       = 1;  // no room for the big one: take the picture at its plain size
        sceneWidth  = baseWidth;
        sceneHeight = baseHeight;
        targets_.resize(sceneWidth, sceneHeight);
    }
    if (options.ui != nullptr)
    {
        ImGui_ImplSDLGPU3_PrepareDrawData(options.ui, commands);  // copy pass: before render passes
    }
    if (options.stack != nullptr && options.stack->count() == 0)
    {
        // The far shadows are kept from frame to frame, with the trees swaying as they did when
        // they were drawn: a picture has them as they are at its own moment.
        keptShadows_.reset();
    }
    drawScene(commands, view, sceneWidth, sceneHeight, result);
    SDL_GPUTexture* shown = accumulate(commands, options, sceneWidth, sceneHeight);
    // A view more than a few strides from the last one is a new place: no adapting to be watched.
    const bool cut = glm::distance(view.camera.position, lastEye_) > kCutM;
    lastEye_       = view.camera.position;
    passes_->eye.adapt(commands, shown, view.eye, cut);
    drawDisplay(commands, swapchain, view, options.ui, shown);
    result.presented = true;

    if (options.screenshot || options.stack != nullptr)
    {
        auto taken = captureAndSubmit(commands, view, options, sceneWidth, sceneHeight, shown);
        if (options.screenshot || !taken)
        {
            result.screenshot = std::move(taken);
        }
    }
    else if (!SDL_SubmitGPUCommandBuffer(commands))
    {
        throw std::runtime_error(std::format("Cannot submit the frame: {}", SDL_GetError()));
    }
    return result;
}

void Renderer::drawScene(SDL_GPUCommandBuffer* commands, const SceneView& view, std::uint32_t width,
                         std::uint32_t height, FrameResult& result)
{
    const gpu::FrameUniforms frame =
        gpu::makeFrameUniforms(view.camera, width, height, view.animationSeconds, view.localHour,
                               view.quality.level, view.gustDriftM);
    const Mat4d viewProjection = cameraRelativeViewProjection(
        view.camera, static_cast<double>(width) / static_cast<double>(height));
    const Frustum frustum(viewProjection);
    uploadPerFrameData(commands, view, frustum, height);
    passes_->clouds.prepare(commands, frame, view.habitat, view.clouds);
    const gpu::ShadowUniforms shadow = drawShadows(commands, view, frame);
    const HabitatFrame        habitatFrame{.frame          = &frame,
                                           .habitat        = &view.habitat,
                                           .viewProjection = viewProjection,
                                           .camera         = view.camera.position,
                                           .frustum        = &frustum,
                                           .clouds         = &view.clouds,
                                           .shadow         = &shadow,
                                           .shadowMap      = shadowMap_.texture(),
                                           .shadowSampler  = shadowMap_.sampler(),
                                           .cloudMap       = passes_->clouds.shade(),
                                           .cloudSampler   = passes_->clouds.shadeSampler(),
                                           .solid          = targets_.solid(),
                                           .solidSampler   = passes_->solidSampler.get(),
                                           .windMS         = view.coverTuning.windMS,
                                           .trams          = view.trams};
    if (view.landscape != nullptr && view.cover != nullptr)
    {
        passes_->cover.place(commands, *view.cover, *view.landscape,
                             view.settlements != nullptr ? *view.settlements : *noSettlements_,
                             habitatFrame);
    }

    const bool                   msaa = targets_.multisampled();
    const SDL_GPUColorTargetInfo color{
        .texture               = targets_.color(),
        .clear_color           = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = kSkyDistanceM},
        .load_op               = SDL_GPU_LOADOP_CLEAR,
        .store_op              = msaa ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_STORE,
        .resolve_texture       = msaa ? targets_.solid() : nullptr,
        .cycle                 = true,
        .cycle_resolve_texture = msaa,
    };
    const SDL_GPUDepthStencilTargetInfo depth{
        .texture          = targets_.depth(),
        .clear_depth      = 0.0F,  // reverse-Z: 0 is infinitely far
        .load_op          = SDL_GPU_LOADOP_CLEAR,
        .store_op         = SDL_GPU_STOREOP_STORE,
        .stencil_load_op  = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
        .cycle            = true,
    };
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);

    // Outside, from far to near: the sky at infinity, then the partner cylinder.
    passes_->milkyWay.draw(commands, pass, frame, view.sky, skyTextures_);
    passes_->stars.draw(commands, pass, frame, view.sky);
    passes_->planets.draw(commands, pass, frame, view.sky, view.planets);
    for (const BodyDraw& body : view.bodies)
    {
        const bool earth = body.textures == BodyTextures::EARTH;
        passes_->bodies.draw(commands, pass, frame, body.uniforms,
                             earth ? skyTextures_.earthDay() : skyTextures_.moon(),
                             earth ? skyTextures_.earthNight() : skyTextures_.black(),
                             skyTextures_.sampler());
    }
    DrawStats partner;
    if (view.partner && view.world != nullptr)
    {
        partner = passes_->hull.draw(commands, pass, hull_, habitatFrame, *view.partner);
        passes_->mirrors.draw(commands, pass, habitatFrame, *view.partner);
    }

    // Inside: the land, our mirrors seen through the windows, markers, water, the window
    // glass, then the clouds, the birds and the rain in front of it all.
    if (view.world != nullptr)
    {
        const DrawStats terrain = drawLand(commands, pass, view, habitatFrame);
        passes_->mirrors.draw(commands, pass, habitatFrame, Mat4d(1.0));
        passes_->markers.draw(commands, pass, viewProjection, view.camera.position, view.markers);
        pass = beginSeeThrough(commands, pass, view, habitatFrame);
        if (view.landscape != nullptr)
        {
            passes_->water.draw(commands, pass, *view.landscape, habitatFrame);
        }
        const DrawStats glass = passes_->glass.draw(commands, pass, *view.world, habitatFrame);
        if (view.transit != nullptr)
        {
            passes_->transit.drawWires(commands, pass, *view.transit, habitatFrame);
        }
        // The clouds and the rain are inside the glass, in front of everything they cover.
        passes_->clouds.draw(pass, habitatFrame);
        // Birds keep below the clouds and are drawn only as far as they can be seen. After the
        // water, or its reflections would smear each of them down the lake.
        if (view.birds != nullptr)
        {
            passes_->birds.draw(commands, pass, *view.birds, habitatFrame);
        }
        passes_->rain.draw(commands, pass, habitatFrame);
        result.chunksDrawn    = terrain.chunks + glass.chunks + partner.chunks;
        result.trianglesDrawn = terrain.triangles + glass.triangles + partner.triangles;
    }
    else
    {
        passes_->markers.draw(commands, pass, viewProjection, view.camera.position, view.markers);
        pass = beginSeeThrough(commands, pass, view, habitatFrame);
    }
    SDL_EndGPURenderPass(pass);
}

/// Ends the pass that drew everything solid and starts the one for what can be seen through, on the
/// same targets, with the solid picture now readable (RenderTargets::solid). In a habitat the
/// clouds are worked out in between, as far as the solid picture lets one see.
SDL_GPURenderPass* Renderer::beginSeeThrough(SDL_GPUCommandBuffer* commands,
                                             SDL_GPURenderPass* solidPass, const SceneView& view,
                                             const HabitatFrame& habitatFrame)
{
    SDL_EndGPURenderPass(solidPass);
    const bool msaa = targets_.multisampled();
    if (!msaa)
    {
        SDL_GPUCopyPass*             copy = SDL_BeginGPUCopyPass(commands);
        const SDL_GPUTextureLocation from{.texture = targets_.color()};
        const SDL_GPUTextureLocation to{.texture = targets_.solid()};
        SDL_CopyGPUTextureToTexture(copy, &from, &to, targets_.width(), targets_.height(), 1, true);
        SDL_EndGPUCopyPass(copy);
    }
    const bool inHabitat = view.world != nullptr;
    if (inHabitat)
    {
        passes_->clouds.march(commands, habitatFrame, targets_.width(), targets_.height());
    }
    const float strength  = view.quality.ambientOcclusion;
    const bool  occlusion = inHabitat && strength > 0.0F &&
                            passes_->occlusion.prepare(commands, habitatFrame, targets_.width(),
                                                       targets_.height(), strength);
    const SDL_GPUColorTargetInfo color{
        .texture               = targets_.color(),
        .load_op               = SDL_GPU_LOADOP_LOAD,
        .store_op              = msaa ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE,
        .resolve_texture       = msaa ? targets_.resolved() : nullptr,
        .cycle_resolve_texture = msaa,
    };
    const SDL_GPUDepthStencilTargetInfo depth{
        .texture          = targets_.depth(),
        .load_op          = SDL_GPU_LOADOP_LOAD,
        .store_op         = SDL_GPU_STOREOP_DONT_CARE,
        .stencil_load_op  = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
    };
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
    if (occlusion)
    {
        passes_->occlusion.apply(commands, pass, habitatFrame);
    }
    return pass;
}

DrawStats Renderer::drawLand(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                             const SceneView& view, const HabitatFrame& habitatFrame)
{
    DrawStats  stats = passes_->terrain.draw(commands, pass, *view.world, habitatFrame);
    const auto add   = [&](const DrawStats& more) {
        stats.chunks += more.chunks;
        stats.triangles += more.triangles;
    };
    const GpuSettlements& settlements =
        view.settlements != nullptr ? *view.settlements : *noSettlements_;
    if (view.landscape != nullptr)
    {
        // What stands on the ground goes before it: the ground costs the most to shade, and this
        // way it is only shaded where it shows.
        if (view.cover != nullptr)
        {
            add(passes_->cover.draw(commands, pass, *view.cover, habitatFrame));
        }
        add(passes_->buildings.draw(commands, pass, settlements, *view.landscape, habitatFrame));
        if (view.props != nullptr)
        {
            add(passes_->props.draw(commands, pass, *view.props, *view.landscape, habitatFrame));
        }
        if (view.people != nullptr)
        {
            add(passes_->people.draw(commands, pass, *view.people, *view.landscape, habitatFrame));
        }
        if (view.transit != nullptr)
        {
            add(passes_->transit.draw(commands, pass, *view.transit, *view.landscape,
                                      habitatFrame));
        }
        if (view.trees != nullptr)
        {
            add(passes_->trees.draw(commands, pass, *view.trees, *view.landscape, habitatFrame));
        }
        add(passes_->landscape.draw(commands, pass, *view.landscape, settlements, habitatFrame));
        if (view.cover != nullptr)
        {
            add(passes_->cover.drawStones(commands, pass, *view.cover, habitatFrame));
        }
    }
    passes_->lampLight.draw(commands, pass, settlements, habitatFrame);
    return stats;
}

/// Everything that changes every frame: which terrain patches are in view, and where the props,
/// the birds, the people and the trams are now. All of it in one copy pass before the drawing.
void Renderer::uploadPerFrameData(SDL_GPUCommandBuffer* commands, const SceneView& view,
                                  const Frustum& frustum, std::uint32_t height)
{
    if (view.landscape == nullptr && view.props == nullptr && view.birds == nullptr &&
        view.people == nullptr && view.transit == nullptr && view.trees == nullptr)
    {
        return;
    }
    const double pixelsPerRadian = 0.5 * height / std::tan(0.5 * view.camera.verticalFovRadians);
    SDL_GPUCopyPass* copy        = SDL_BeginGPUCopyPass(commands);
    if (view.landscape != nullptr)
    {
        view.landscape->prepare(copy, view.camera.position, frustum);
        if (view.cover != nullptr)
        {
            CoverSettings tuning = view.coverTuning;
            tuning.level         = view.quality.level;
            view.cover->prepare(copy, view.camera.position, frustum, tuning);
        }
    }
    if (view.trees != nullptr)
    {
        view.trees->prepare(copy, view.camera.position, frustum, pixelsPerRadian);
    }
    if (view.props != nullptr)
    {
        view.props->prepare(copy, view.camera.position, view.propPoses, kPropRange);
    }
    if (view.birds != nullptr)
    {
        view.birds->prepare(copy, view.camera.position, view.birdPoses);
    }
    if (view.people != nullptr)
    {
        view.people->prepare(copy, view.camera.position, view.peoplePoses, pixelsPerRadian);
    }
    if (view.transit != nullptr)
    {
        view.transit->prepare(copy, view.camera.position, frustum, view.trams, kTransitRange,
                              view.quality.level);
    }
    SDL_EndGPUCopyPass(copy);
}

SDL_GPUTexture* Renderer::accumulate(SDL_GPUCommandBuffer* commands, const FrameOptions& options,
                                     std::uint32_t width, std::uint32_t height)
{
    if (!options.trails)
    {
        trailsClear_ = true;
        return targets_.resolved();
    }
    SDL_GPUDevice* device = device_->get();
    if (!trails_.valid() || trailsWidth_ != width || trailsHeight_ != height)
    {
        const SDL_GPUTextureCreateInfo info{
            .type   = SDL_GPU_TEXTURETYPE_2D,
            .format = targets_.formats().color,
            .usage  = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width  = width,
            .height = height,
            .layer_count_or_depth = 1,
            .num_levels           = 1,
            .sample_count         = SDL_GPU_SAMPLECOUNT_1,
        };
        trails_ = GpuTexture(device, SDL_CreateGPUTexture(device, &info));
        if (!trails_.valid())
        {
            return targets_.resolved();  // no room for an exposure: show the plain frame
        }
        trailsWidth_  = width;
        trailsHeight_ = height;
        trailsClear_  = true;
    }
    // Start the exposure again, or add this frame to the one already being held.
    const bool                   restart = trailsClear_ || options.trailsReset;
    const SDL_GPUColorTargetInfo target{
        .texture     = trails_.get(),
        .clear_color = {.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F},
        .load_op     = restart ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
        .store_op    = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass*                 pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr);
    const SDL_GPUTextureSamplerBinding scene{.texture = targets_.resolved(),
                                             .sampler = passes_->exposureSampler.get()};
    SDL_BindGPUGraphicsPipeline(pass, passes_->exposure.get());
    SDL_BindGPUFragmentSamplers(pass, 0, &scene, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    trailsClear_ = false;
    return trails_.get();
}

gpu::ShadowUniforms Renderer::drawShadows(SDL_GPUCommandBuffer* commands, const SceneView& view,
                                          const gpu::FrameUniforms& frame)
{
    const gpu::ShadowSettings& settings = view.quality.shadows;
    if (settings.resolution != shadowMap_.resolution())
    {
        shadowMap_.resize(settings.resolution);
        keptShadows_.reset();
        keptHills_.reset();
    }
    if (!view.shadowLight || view.geometry == nullptr)
    {
        keptShadows_.reset();  // by the next light, what stood there may be gone
        keptHills_.reset();
        return {};  // no light, no shadows: the shaders will not look at the maps
    }
    const gpu::ShadowLight&  light  = *view.shadowLight;
    const Vec3d&             camera = view.camera.position;
    const gpu::ShadowWindows windows =
        gpu::fitShadowWindows(light,
                              {.position     = camera,
                               .forward      = view.camera.orientation * Vec3d(0.0, 0.0, -1.0),
                               .aboveGroundM = view.eyeAboveGroundM},
                              settings);

    // The farthest cascade holds only what never moves. It is drawn when the light has moved on, or
    // when its window has taken one of its long steps.
    const KeptShadows wanted{.trees       = view.trees,
                             .settlements = view.settlements,
                             .landscape   = view.landscape,
                             .light       = light,
                             .window      = windows.back()};
    if (view.landscape != nullptr)
    {
        drawHills(commands, *view.landscape, view.habitat, light.window);
    }
    const std::size_t drawn = gpu::kShadowCascades - (keptShadows_ == wanted ? 1 : 0);
    for (std::size_t i = 0; i < drawn; ++i)
    {
        const Mat4d        matrix = gpu::shadowViewProjection(light, windows.at(i), camera);
        gpu::FrameUniforms seen   = frame;
        seen.viewProjection       = Mat4f(matrix);
        SDL_GPURenderPass* pass   = shadowMap_.begin(commands, static_cast<std::uint32_t>(i));
        drawCasters(commands, pass, view, seen, Frustum(matrix), i);
        SDL_EndGPURenderPass(pass);
    }
    passes_->shadowBounds.draw(commands, shadowMap_, static_cast<std::uint32_t>(drawn));
    keptShadows_ = wanted;
    return gpu::makeShadowUniforms(light, windows, settings, *view.geometry, camera);
}

/// The maps of the hills' shade: how high one has to stand to see over them to the light that
/// casts, and how far off they can be in its way, or in either's where there are two suns. Each is
/// drawn again when the light has moved on, and no two of them in one frame if that can wait.
void Renderer::drawHills(SDL_GPUCommandBuffer* commands, const GpuLandscape& landscape,
                         const gpu::HabitatUniforms& habitat, int casting)
{
    if (!keptHills_ || keptHills_->landscape != &landscape)
    {
        keptHills_ = KeptHills{.landscape = &landscape, .shade = {}, .reach = {}};
    }
    const auto stepsBehind = [&](const KeptHills::Drawn& drawn, int beam) {
        return drawn.beam == beam ? gpu::beamsTurned(drawn.light, habitat) / gpu::kHillShadeStep
                                  : std::numeric_limits<double>::infinity();
    };
    bool busy = false;
    if (stepsBehind(keptHills_->shade, casting) > 1.0)
    {
        SDL_GPURenderPass* pass = shadowMap_.begin(commands, ShadowMap::kHillLayer);
        passes_->hillShadow.draw(commands, pass, landscape, habitat, casting);
        SDL_EndGPURenderPass(pass);
        keptHills_->shade = {.beam = casting, .light = habitat};
        busy              = true;
    }
    // habitat.light.x: 0 for beams through windows, else light.y says how many there are.
    const Vec4f& kind = habitat.light;
    const bool   two  = static_cast<int>(kind.x > 0.5F ? kind.y : habitat.strips.y) == 2;
    for (std::size_t i = 0; i < (two ? 2 : 1); ++i)
    {
        const int    beam   = two ? static_cast<int>(i) : casting;
        const double behind = stepsBehind(keptHills_->reach.at(i), beam);
        if (behind > gpu::kHillReachMost || (behind > gpu::kHillReachSpare && !busy))
        {
            SDL_GPURenderPass* pass =
                shadowMap_.beginHillReach(commands, static_cast<std::uint32_t>(i));
            passes_->hillShadow.drawReach(commands, pass, landscape, habitat, beam,
                                          shadowMap_.hillReachAcross());
            SDL_EndGPURenderPass(pass);
            keptHills_->reach.at(i) = {.beam = beam, .light = habitat};
            busy                    = true;
        }
    }
}

/// Everything that throws a shadow in one cascade. Props and people only do so close by, and the
/// farthest cascade leaves out what moves.
void Renderer::drawCasters(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                           const SceneView& view, const gpu::FrameUniforms& light,
                           const Frustum& lightFrustum, std::size_t cascade)
{
    const bool   close  = cascade < 2;
    const bool   moving = cascade + 1 < gpu::kShadowCascades;
    const Vec3d& camera = view.camera.position;
    if (view.trees != nullptr)
    {
        const double detailEnd = moving ? GpuTrees::kModelShadowsM : 0.0;
        passes_->trees.drawShadow(commands, pass, *view.trees,
                                  view.trees->selectCasters(camera, lightFrustum, detailEnd),
                                  light);
    }
    if (view.settlements != nullptr)
    {
        passes_->buildings.drawShadow(commands, pass, *view.settlements,
                                      Mat4d(light.viewProjection), lightFrustum, camera,
                                      std::numeric_limits<double>::max());
    }
    if (view.props != nullptr && close)
    {
        passes_->props.drawShadow(commands, pass, *view.props, light);
    }
    if (view.people != nullptr && close)
    {
        passes_->people.drawShadow(commands, pass, *view.people, light, view.habitat);
    }
    if (view.transit != nullptr && moving)
    {
        passes_->transit.drawShadow(commands, pass, *view.transit, light);
    }
}

void Renderer::drawDisplay(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target,
                           const SceneView& view, ImDrawData* ui, SDL_GPUTexture* source)
{
    const SDL_GPUColorTargetInfo color{
        .texture  = target,
        .load_op  = SDL_GPU_LOADOP_DONT_CARE,  // the tonemap pass covers every pixel
        .store_op = SDL_GPU_STOREOP_STORE,
    };
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, nullptr);
    passes_->tonemap.draw(commands, pass, source, passes_->eye.stops(), view.exposure, view.grade);
    if (ui != nullptr)
    {
        ImGui_ImplSDLGPU3_RenderDrawData(ui, commands, pass);
    }
    SDL_EndGPURenderPass(pass);
}

std::expected<std::filesystem::path, std::string> Renderer::captureAndSubmit(
    SDL_GPUCommandBuffer* commands, const SceneView& view, const FrameOptions& options,
    std::uint32_t width, std::uint32_t height, SDL_GPUTexture* source)
{
    SDL_GPUDevice*                 device      = device_->get();
    const SDL_GPUTextureFormat     format      = device_->swapchainFormat();
    const auto                     pixelFormat = pixelFormatOf(format);
    const std::uint32_t            byteCount   = width * height * kBytesPerPixel;
    const SDL_GPUTextureCreateInfo textureInfo{
        .type                 = SDL_GPU_TEXTURETYPE_2D,
        .format               = format,
        .usage                = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width                = width,
        .height               = height,
        .layer_count_or_depth = 1,
        .num_levels           = 1,
        .sample_count         = SDL_GPU_SAMPLECOUNT_1,
        .props                = 0,
    };
    const SDL_GPUTransferBufferCreateInfo transferInfo{
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = byteCount, .props = 0};
    const GpuTexture        capture(device, SDL_CreateGPUTexture(device, &textureInfo));
    const GpuTransferBuffer download(device, SDL_CreateGPUTransferBuffer(device, &transferInfo));
    if (!pixelFormat || !capture.valid() || !download.valid())
    {
        SDL_SubmitGPUCommandBuffer(commands);
        return std::unexpected(pixelFormat ? std::format("Cannot capture: {}", SDL_GetError())
                                           : std::string("Cannot capture this swapchain format"));
    }

    // Draw the frame again into a texture we can read back (never blit the swapchain).
    const bool withUi = options.screenshotIncludesUi && options.stack == nullptr;
    drawDisplay(commands, capture.get(), view, withUi ? options.ui : nullptr, source);
    SDL_GPUCopyPass*           copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTextureRegion region{.texture = capture.get(), .w = width, .h = height, .d = 1};
    const SDL_GPUTextureTransferInfo destination{.transfer_buffer = download.get(), .offset = 0};
    SDL_DownloadFromGPUTexture(copy, &region, &destination);
    SDL_EndGPUCopyPass(copy);

    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    if (fence == nullptr)
    {
        return std::unexpected(std::format("Cannot submit the capture: {}", SDL_GetError()));
    }
    SDL_WaitForGPUFences(device, true, &fence, 1);
    SDL_ReleaseGPUFence(device, fence);

    void* pixels = SDL_MapGPUTransferBuffer(device, download.get(), false);
    if (pixels == nullptr)
    {
        return std::unexpected(std::format("Cannot read the capture: {}", SDL_GetError()));
    }
    const std::filesystem::path path = options.screenshot.value_or(std::filesystem::path());
    if (options.stack == nullptr)
    {
        auto saved = savePng(path, *pixelFormat, pixels, width, height);
        SDL_UnmapGPUTransferBuffer(device, download.get());
        return saved;
    }
    options.stack->add(std::span(static_cast<const std::uint8_t*>(pixels), byteCount), width,
                       height);
    SDL_UnmapGPUTransferBuffer(device, download.get());
    if (!options.screenshot)
    {
        return path;  // one more laid on, and nothing to save yet
    }
    std::vector<std::uint8_t> picture = options.stack->developed();
    return savePng(path, *pixelFormat, picture.data(), options.stack->width(),
                   options.stack->height());
}

}  // namespace StarshipSimulator
