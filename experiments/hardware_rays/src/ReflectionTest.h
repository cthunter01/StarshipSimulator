#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>

#include "Gpu.h"
#include "RayWorld.h"
#include "RiverScene.h"

namespace hardware_rays
{

/// Where the lake looks for what it mirrors: must match REFLECTION in shaders/reflect.comp.
enum class Reflection : std::uint32_t
{
    PICTURE = 0,  // off: the conventional way, marching through what is on the screen
    RAYS    = 1,  // on: a ray query for every pixel of water
    BOTH    = 2,  // the screen first, and a ray where it has no answer
};
inline constexpr std::array<Reflection, 3> kReflections{Reflection::PICTURE, Reflection::RAYS,
                                                        Reflection::BOTH};
[[nodiscard]] const char*                  reflectionName(Reflection reflection);

/// How long the GPU took over the parts of a frame (ms).
struct FrameTimes
{
    double instances  = 0.0;  // the top-level structure
    double drawing    = 0.0;  // the shadow map and the scene
    double reflection = 0.0;  // the lake: the pass the comparison is about
    double whole      = 0.0;
};

struct FrameSettings
{
    SceneView  view;
    double     seconds    = 0.0;  // where the trains are
    Reflection reflection = Reflection::RAYS;
    bool       afresh     = false;  // builds the top-level structure anew instead of adjusting it
    bool stale = false;  // a fault on purpose: draws the trains where they are, but leaves them
                         // where they were in the top-level structure
};

/// One of the lake's mirrored rays, and what the GPU says it hit.
struct RaySample
{
    StarshipSimulator::Vec3f from{0.0F};
    float                    distance = -1.0F;  // negative: nothing
    StarshipSimulator::Vec3f way{0.0F};
    float                    spare    = 0.0F;
    std::uint32_t            instance = 0;
    std::uint32_t            triangle = 0;
    std::uint32_t            pad0     = 0;
    std::uint32_t            pad1     = 0;
};
static_assert(sizeof(RaySample) == 48);

struct CheckResult
{
    std::uint32_t          compared = 0;  // see shaders/check.comp
    std::uint32_t          agree    = 0;
    std::uint32_t          onlyOne  = 0;
    std::uint32_t          edges    = 0;
    std::vector<RaySample> rays;
};

/// Draws the river scene with the rasteriser and its lake with one of the reflections.
class ReflectionTest
{
public:
    /// `samples`: mirrored rays to a pixel, whichever way they are followed.
    ReflectionTest(Gpu& gpu, const RiverScene& scene, RayWorld& world, VkExtent2D size,
                   const std::filesystem::path& shaders, double localHour, float exposure,
                   float windVariance, std::uint32_t samples);

    /// Records and submits a frame, waiting only for the one that used its buffers before.
    void submitFrame(const FrameSettings& settings);
    /// The times of every frame since the last call, once the GPU has finished them.
    [[nodiscard]] std::vector<FrameTimes> takeTimes();

    /// Draws one frame, waits for it and writes the picture down as a PNG.
    void savePicture(const FrameSettings& settings, const std::filesystem::path& path);
    /// Draws one frame and has the GPU check its rays (shaders/check.comp).
    [[nodiscard]] CheckResult checkRays(const FrameSettings& settings);

    [[nodiscard]] int trianglesDrawn() const { return trianglesDrawn_; }

private:
    struct Frame
    {
        VkCommandPool                  pool     = VK_NULL_HANDLE;
        VkCommandBuffer                commands = VK_NULL_HANDLE;
        VkFence                        done     = VK_NULL_HANDLE;
        VkQueryPool                    times    = VK_NULL_HANDLE;
        Buffer                         uniforms;
        std::array<VkDescriptorSet, 2> sets{};
        bool                           waiting = false;
    };
    struct TestUniforms;

    void                     createTargets(VkExtent2D size);
    void                     createLayouts();
    void                     createFrames();
    void                     createPipelines(const std::filesystem::path& shaders);
    [[nodiscard]] VkPipeline computePipeline(const std::filesystem::path& shader,
                                             const VkSpecializationInfo*  constants = nullptr);
    [[nodiscard]] VkPipeline drawingPipeline(VkShaderModule vertex, VkShaderModule fragment);

    void                      fillUniforms(Frame& frame, const FrameSettings& settings) const;
    [[nodiscard]] std::size_t record(const FrameSettings& settings, bool checked, bool readBack);
    void drawScene(VkCommandBuffer commands, const std::vector<SceneInstance>& instances) const;
    void submit(Frame& frame);
    void finish(Frame& frame);

    Gpu*              gpu_   = nullptr;
    const RiverScene* scene_ = nullptr;
    RayWorld*         world_ = nullptr;
    VkExtent2D        size_{};
    double            localHour_    = 9.0;
    float             exposure_     = 1.0F;
    float             windVariance_ = 0.0F;
    std::uint32_t     samples_      = 1;

    Image  color_;
    Image  distance_;
    Image  depth_;
    Image  shadow_;
    Image  result_;
    Image  picture_;
    Buffer checks_;
    Buffer readBack_;

    std::array<VkDescriptorSetLayout, 2> layouts_{};
    VkPipelineLayout                     pipelineLayout_ = VK_NULL_HANDLE;
    VkSampler                            nearest_        = VK_NULL_HANDLE;
    VkSampler                            compared_       = VK_NULL_HANDLE;
    VkPipeline                           scenePipeline_  = VK_NULL_HANDLE;
    VkPipeline                           shadowPipeline_ = VK_NULL_HANDLE;
    std::array<VkPipeline, 3>            reflections_{};
    VkPipeline                           display_ = VK_NULL_HANDLE;
    VkPipeline                           check_   = VK_NULL_HANDLE;

    std::array<Frame, kFramesInFlight> frames_;
    std::size_t                        next_  = 0;
    bool                               first_ = true;  // nothing to adjust yet
    std::vector<FrameTimes>            times_;
    mutable int                        trianglesDrawn_ = 0;
};

}  // namespace hardware_rays
