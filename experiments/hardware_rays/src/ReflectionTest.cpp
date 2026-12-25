#include "ReflectionTest.h"

#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

#include "StarshipSimulator/core/math.h"

namespace hardware_rays
{

using namespace StarshipSimulator;

namespace
{

constexpr VkFormat      kColorFormat    = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat      kDistanceFormat = VK_FORMAT_R32_SFLOAT;
constexpr VkFormat      kDepthFormat    = VK_FORMAT_D32_SFLOAT;
constexpr VkFormat      kPictureFormat  = VK_FORMAT_R8G8B8A8_UNORM;
constexpr std::uint32_t kShadowSize     = 4096;
constexpr double        kShadowReachM   = 95.0;  // the shadow map covers this far round the centre
constexpr std::uint32_t kTimes          = 5;
constexpr std::uint32_t kMostRays       = 40000;
constexpr std::uint32_t kRayStride      = 11;
constexpr std::size_t   kCheckHeader    = 32;
constexpr VkDeviceSize  kHabitatAt      = 256;  // in a frame's uniform buffer
constexpr VkDeviceSize  kTestAt         = 768;

// Bindings of set 0, as scene.glsl and the others declare them.
enum Binding : std::uint32_t
{
    WORLD          = 0,
    SCENE_COLOR    = 1,
    SCENE_DISTANCE = 2,
    SHADOW_MAP     = 3,
    RESULT         = 4,
    VERTICES       = 5,
    INDICES        = 6,
    INSTANCES      = 7,
    CHECKS         = 8,
    PICTURE        = 9,
    BINDINGS       = 10
};

constexpr std::array<VkDescriptorType, BINDINGS> kBindingTypes{
    VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};

/// Hands an image from one use to the next. What was in it is kept unless `from` is UNDEFINED.
struct Use
{
    VkImageLayout         layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 stage  = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2        access = VK_ACCESS_2_NONE;
};
constexpr VkPipelineStageFlags2 kDepthStages =
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
constexpr VkAccessFlags2 kDepthAccess =
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
constexpr Use kColorTarget{VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
constexpr Use kDepthTarget{VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, kDepthStages, kDepthAccess};
constexpr Use kSampled{
    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
constexpr Use kStorage{VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                       VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr Use kCopied{VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                      VK_ACCESS_2_TRANSFER_READ_BIT};

/// The same use, with whatever it left in the image forgotten.
constexpr Use forgotten(Use use)
{
    use.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return use;
}

VkImageMemoryBarrier2 handOver(const Image& image, const Use& from, const Use& to)
{
    return {.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask        = from.stage,
            .srcAccessMask       = from.access,
            .dstStageMask        = to.stage,
            .dstAccessMask       = to.access,
            .oldLayout           = from.layout,
            .newLayout           = to.layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image               = image.handle,
            .subresourceRange    = {image.aspect, 0, 1, 0, 1}};
}

void transition(VkCommandBuffer commands, std::initializer_list<VkImageMemoryBarrier2> images)
{
    const VkDependencyInfo info{
        .sType                   = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = static_cast<std::uint32_t>(images.size()),
        .pImageMemoryBarriers    = images.begin()};
    vkCmdPipelineBarrier2(commands, &info);
}

VkPipelineShaderStageCreateInfo stage(VkShaderStageFlagBits which, VkShaderModule shader,
                                      const VkSpecializationInfo* constants = nullptr)
{
    return {.sType               = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage               = which,
            .module              = shader,
            .pName               = "main",
            .pSpecializationInfo = constants};
}

}  // namespace

/// Must match the block Test in shaders/scene.glsl.
struct ReflectionTest::TestUniforms
{
    Mat4f shadowFromHabitat{1.0F};
    Vec4f water{0.0F};
    Vec4f options{0.0F};
};

const char* reflectionName(Reflection reflection)
{
    switch (reflection)
    {
        case Reflection::PICTURE:
            return "off (screen space)";
        case Reflection::RAYS:
            return "on (ray queries)";
        case Reflection::BOTH:
            return "screen space, then rays";
    }
    return "?";
}

ReflectionTest::ReflectionTest(Gpu& gpu, const RiverScene& scene, RayWorld& world, VkExtent2D size,
                               const std::filesystem::path& shaders, double localHour,
                               float exposure, float windVariance, std::uint32_t samples)
  : gpu_(&gpu),
    scene_(&scene),
    world_(&world),
    size_(size),
    localHour_(localHour),
    exposure_(exposure),
    windVariance_(windVariance),
    samples_(samples)
{
    createTargets(size);
    createLayouts();
    createFrames();
    createPipelines(shaders);
}

void ReflectionTest::createTargets(VkExtent2D size)
{
    constexpr VkImageUsageFlags kDrawn =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    color_    = gpu_->createImage(kColorFormat, size, kDrawn);
    distance_ = gpu_->createImage(kDistanceFormat, size, kDrawn);
    depth_    = gpu_->createImage(kDepthFormat, size, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                  VK_IMAGE_ASPECT_DEPTH_BIT);
    shadow_ =
        gpu_->createImage(kDepthFormat, {kShadowSize, kShadowSize},
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_DEPTH_BIT);
    result_   = gpu_->createImage(kColorFormat, size, VK_IMAGE_USAGE_STORAGE_BIT);
    picture_  = gpu_->createImage(kPictureFormat, size,
                                  VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    checks_   = gpu_->createBuffer(kCheckHeader + (kMostRays * sizeof(RaySample)),
                                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    readBack_ = gpu_->createBuffer(VkDeviceSize{size.width} * size.height * 4,
                                   VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
}

void ReflectionTest::createLayouts()
{
    constexpr VkShaderStageFlags kStages =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    std::vector<VkDescriptorSetLayoutBinding> resources;
    for (std::uint32_t b = 0; b < BINDINGS; ++b)
    {
        resources.push_back({.binding         = b,
                             .descriptorType  = kBindingTypes.at(b),
                             .descriptorCount = 1,
                             .stageFlags      = kStages});
    }
    std::vector<VkDescriptorSetLayoutBinding> uniforms;
    for (std::uint32_t b = 0; b < 3; ++b)
    {
        uniforms.push_back({.binding         = b,
                            .descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                            .descriptorCount = 1,
                            .stageFlags      = kStages});
    }
    for (std::size_t set = 0; set < 2; ++set)
    {
        const std::vector<VkDescriptorSetLayoutBinding>& bindings = set == 0 ? resources : uniforms;
        const VkDescriptorSetLayoutCreateInfo            info{
            .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(bindings.size()),
            .pBindings    = bindings.data()};
        check(vkCreateDescriptorSetLayout(gpu_->device(), &info, nullptr, &layouts_.at(set)),
              "vkCreateDescriptorSetLayout");
    }
    const VkPipelineLayoutCreateInfo layout{
        .sType          = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = static_cast<std::uint32_t>(layouts_.size()),
        .pSetLayouts    = layouts_.data()};
    check(vkCreatePipelineLayout(gpu_->device(), &layout, nullptr, &pipelineLayout_),
          "vkCreatePipelineLayout");

    VkSamplerCreateInfo sampler{.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    check(vkCreateSampler(gpu_->device(), &sampler, nullptr, &nearest_), "vkCreateSampler");
    sampler.magFilter     = VK_FILTER_LINEAR;
    sampler.minFilter     = VK_FILTER_LINEAR;
    sampler.compareEnable = VK_TRUE;
    sampler.compareOp     = VK_COMPARE_OP_LESS_OR_EQUAL;
    check(vkCreateSampler(gpu_->device(), &sampler, nullptr, &compared_), "vkCreateSampler");
    gpu_->onExit([this] {
        for (VkDescriptorSetLayout set : layouts_)
        {
            vkDestroyDescriptorSetLayout(gpu_->device(), set, nullptr);
        }
        vkDestroyPipelineLayout(gpu_->device(), pipelineLayout_, nullptr);
        vkDestroySampler(gpu_->device(), nearest_, nullptr);
        vkDestroySampler(gpu_->device(), compared_, nullptr);
    });
}

void ReflectionTest::createFrames()
{
    VkDevice                                  device = gpu_->device();
    const auto                                each   = static_cast<std::uint32_t>(frames_.size());
    const std::array<VkDescriptorPoolSize, 5> sizes{
        {{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, each},
         {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * each},
         {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * each},
         {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * each},
         {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3 * each}}};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets       = 2 * each,
        .poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
        .pPoolSizes    = sizes.data()};
    VkDescriptorPool descriptors = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptors),
          "vkCreateDescriptorPool");
    gpu_->onExit([device, descriptors] { vkDestroyDescriptorPool(device, descriptors, nullptr); });

    for (std::size_t f = 0; f < frames_.size(); ++f)
    {
        Frame&                        frame = frames_.at(f);
        const VkCommandPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                           .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                                           .queueFamilyIndex = gpu_->queueFamily()};
        check(vkCreateCommandPool(device, &pool, nullptr, &frame.pool), "vkCreateCommandPool");
        const VkCommandBufferAllocateInfo commands{
            .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool        = frame.pool,
            .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1};
        check(vkAllocateCommandBuffers(device, &commands, &frame.commands),
              "vkAllocateCommandBuffers");
        const VkFenceCreateInfo fence{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(device, &fence, nullptr, &frame.done), "vkCreateFence");
        const VkQueryPoolCreateInfo times{.sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                          .queryType  = VK_QUERY_TYPE_TIMESTAMP,
                                          .queryCount = kTimes};
        check(vkCreateQueryPool(device, &times, nullptr, &frame.times), "vkCreateQueryPool");
        frame.uniforms = gpu_->createBuffer(1024, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);

        const VkDescriptorSetAllocateInfo sets{
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool     = descriptors,
            .descriptorSetCount = static_cast<std::uint32_t>(layouts_.size()),
            .pSetLayouts        = layouts_.data()};
        check(vkAllocateDescriptorSets(device, &sets, frame.sets.data()),
              "vkAllocateDescriptorSets");

        const std::array<VkDescriptorImageInfo, 5> images{
            {{nearest_, color_.view, kSampled.layout},
             {nearest_, distance_.view, kSampled.layout},
             {compared_, shadow_.view, kSampled.layout},
             {VK_NULL_HANDLE, result_.view, VK_IMAGE_LAYOUT_GENERAL},
             {VK_NULL_HANDLE, picture_.view, VK_IMAGE_LAYOUT_GENERAL}}};
        const std::array<VkDescriptorBufferInfo, 4> buffers{
            {{world_->vertices(), 0, VK_WHOLE_SIZE},
             {world_->indices(), 0, VK_WHOLE_SIZE},
             {world_->instances(f), 0, VK_WHOLE_SIZE},
             {checks_.handle, 0, VK_WHOLE_SIZE}}};
        const std::array<VkDescriptorBufferInfo, 3> uniforms{
            {{frame.uniforms.handle, 0, sizeof(gpu::FrameUniforms)},
             {frame.uniforms.handle, kHabitatAt, sizeof(gpu::HabitatUniforms)},
             {frame.uniforms.handle, kTestAt, sizeof(TestUniforms)}}};
        static_assert(kHabitatAt + sizeof(gpu::HabitatUniforms) <= kTestAt);
        const VkWriteDescriptorSetAccelerationStructureKHR structure{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .accelerationStructureCount = 1,
            .pAccelerationStructures    = &world_->top()};

        std::vector<VkWriteDescriptorSet> writes;
        const auto write = [&](std::size_t set, std::uint32_t binding, VkDescriptorType type) {
            writes.push_back({.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                              .dstSet          = frame.sets.at(set),
                              .dstBinding      = binding,
                              .descriptorCount = 1,
                              .descriptorType  = type});
            return &writes.back();
        };
        writes.reserve(BINDINGS + uniforms.size());
        write(0, WORLD, kBindingTypes[WORLD])->pNext = &structure;
        const std::array<std::uint32_t, 5> imageAt{SCENE_COLOR, SCENE_DISTANCE, SHADOW_MAP, RESULT,
                                                   PICTURE};
        const std::array<std::uint32_t, 4> bufferAt{VERTICES, INDICES, INSTANCES, CHECKS};
        for (std::size_t i = 0; i < images.size(); ++i)
        {
            write(0, imageAt.at(i), kBindingTypes.at(imageAt.at(i)))->pImageInfo = &images.at(i);
        }
        for (std::size_t i = 0; i < buffers.size(); ++i)
        {
            write(0, bufferAt.at(i), kBindingTypes.at(bufferAt.at(i)))->pBufferInfo =
                &buffers.at(i);
        }
        for (std::size_t i = 0; i < uniforms.size(); ++i)
        {
            write(1, static_cast<std::uint32_t>(i), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
                ->pBufferInfo = &uniforms.at(i);
        }
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
                               nullptr);
        gpu_->onExit([device, pool_ = frame.pool, done = frame.done, queries = frame.times] {
            vkDestroyCommandPool(device, pool_, nullptr);
            vkDestroyFence(device, done, nullptr);
            vkDestroyQueryPool(device, queries, nullptr);
        });
    }
}

VkPipeline ReflectionTest::computePipeline(const std::filesystem::path& shader,
                                           const VkSpecializationInfo*  constants)
{
    const VkComputePipelineCreateInfo info{
        .sType  = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage  = stage(VK_SHADER_STAGE_COMPUTE_BIT, gpu_->loadShader(shader), constants),
        .layout = pipelineLayout_};
    VkPipeline pipeline = VK_NULL_HANDLE;
    check(vkCreateComputePipelines(gpu_->device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
          "vkCreateComputePipelines");
    gpu_->onExit(
        [device = gpu_->device(), pipeline] { vkDestroyPipeline(device, pipeline, nullptr); });
    return pipeline;
}

VkPipeline ReflectionTest::drawingPipeline(VkShaderModule vertex, VkShaderModule fragment)
{
    const bool shades = fragment == VK_NULL_HANDLE;  // draws the shadow map
    const std::array<VkPipelineShaderStageCreateInfo, 2> stages{
        stage(VK_SHADER_STAGE_VERTEX_BIT, vertex), stage(VK_SHADER_STAGE_FRAGMENT_BIT, fragment)};
    const VkVertexInputBindingDescription binding{
        .binding = 0, .stride = sizeof(Vertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription, 4> attributes{
        {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
         {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
         {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
         {3, 0, VK_FORMAT_R32_UINT, offsetof(Vertex, material)}}};
    const VkPipelineVertexInputStateCreateInfo vertexInput{
        .sType                         = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions    = &binding,
        .vertexAttributeDescriptionCount = shades ? 1U : 4U,
        .pVertexAttributeDescriptions    = attributes.data()};
    const VkPipelineInputAssemblyStateCreateInfo assembly{
        .sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    const VkPipelineViewportStateCreateInfo viewport{
        .sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount  = 1};
    const VkPipelineRasterizationStateCreateInfo rasterization{
        .sType                   = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode             = VK_POLYGON_MODE_FILL,
        .cullMode                = VK_CULL_MODE_NONE,  // a ray does not mind either
        .depthBiasEnable         = shades ? VK_TRUE : VK_FALSE,
        .depthBiasConstantFactor = 1.5F,
        .depthBiasSlopeFactor    = 2.0F,
        .lineWidth               = 1.0F};
    const VkPipelineMultisampleStateCreateInfo multisample{
        .sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    const VkPipelineDepthStencilStateCreateInfo depth{
        .sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable  = VK_TRUE,
        .depthWriteEnable = VK_TRUE,
        .depthCompareOp   = shades ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_GREATER};  // reversed
    const VkPipelineColorBlendAttachmentState opaque{
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
    const std::array<VkPipelineColorBlendAttachmentState, 2> targets{opaque, opaque};
    const VkPipelineColorBlendStateCreateInfo                blend{
        .sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = shades ? 0U : 2U,
        .pAttachments    = targets.data()};
    const std::array<VkDynamicState, 2>    dynamic{VK_DYNAMIC_STATE_VIEWPORT,
                                                   VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo dynamicState{
        .sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = static_cast<std::uint32_t>(dynamic.size()),
        .pDynamicStates    = dynamic.data()};
    const std::array<VkFormat, 2>       formats{kColorFormat, kDistanceFormat};
    const VkPipelineRenderingCreateInfo rendering{
        .sType                   = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount    = shades ? 0U : 2U,
        .pColorAttachmentFormats = formats.data(),
        .depthAttachmentFormat   = kDepthFormat};
    const VkGraphicsPipelineCreateInfo info{
        .sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext               = &rendering,
        .stageCount          = shades ? 1U : 2U,
        .pStages             = stages.data(),
        .pVertexInputState   = &vertexInput,
        .pInputAssemblyState = &assembly,
        .pViewportState      = &viewport,
        .pRasterizationState = &rasterization,
        .pMultisampleState   = &multisample,
        .pDepthStencilState  = &depth,
        .pColorBlendState    = &blend,
        .pDynamicState       = &dynamicState,
        .layout              = pipelineLayout_};
    VkPipeline pipeline = VK_NULL_HANDLE;
    check(vkCreateGraphicsPipelines(gpu_->device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
          "vkCreateGraphicsPipelines");
    gpu_->onExit(
        [device = gpu_->device(), pipeline] { vkDestroyPipeline(device, pipeline, nullptr); });
    return pipeline;
}

void ReflectionTest::createPipelines(const std::filesystem::path& shaders)
{
    scenePipeline_ = drawingPipeline(gpu_->loadShader(shaders / "scene.vert.spv"),
                                     gpu_->loadShader(shaders / "scene.frag.spv"));
    shadowPipeline_ =
        drawingPipeline(gpu_->loadShader(shaders / "shadow.vert.spv"), VK_NULL_HANDLE);
    for (const Reflection reflection : kReflections)
    {
        // A pipeline each, so that neither side of the comparison carries the other's code.
        const std::array<std::uint32_t, 2> values{static_cast<std::uint32_t>(reflection), samples_};
        const std::array<VkSpecializationMapEntry, 2> entries{
            {{.constantID = 0, .offset = 0, .size = sizeof(values[0])},
             {.constantID = 1, .offset = sizeof(values[0]), .size = sizeof(values[1])}}};
        const VkSpecializationInfo constants{.mapEntryCount = 2,
                                             .pMapEntries   = entries.data(),
                                             .dataSize      = sizeof(values),
                                             .pData         = values.data()};
        reflections_.at(values[0]) = computePipeline(shaders / "reflect.comp.spv", &constants);
    }
    display_ = computePipeline(shaders / "display.comp.spv");
    check_   = computePipeline(shaders / "check.comp.spv");
}

void ReflectionTest::fillUniforms(Frame& frame, const FrameSettings& settings) const
{
    const Camera             camera = scene_->cameraAt(settings.view);
    const gpu::FrameUniforms uniforms =
        gpu::makeFrameUniforms(camera, size_.width, size_.height, settings.seconds, localHour_);
    const gpu::HabitatUniforms habitat = scene_->habitatUniforms(localHour_);

    // The shadow map is for the strongest beam, whose light comes from a point beyond the glass or
    // from a direction.
    const auto   strongest = std::ranges::max_element(habitat.beams, {}, &Vec4f::w);
    const Vec3d  centre    = scene_->centre();
    const Vec3d  beam(static_cast<double>(strongest->x), static_cast<double>(strongest->y),
                      static_cast<double>(strongest->z));
    const Vec3d  sun      = habitat.light.x > 0.5F ? beam : centre + (beam * 2000.0);
    const double distance = glm::distance(sun, centre);
    const Mat4d  view     = glm::lookAt(sun, centre, HabitatGeometry::localUp(centre));
    const Mat4d  lens     = glm::perspective(2.0 * std::atan(kShadowReachM / distance), 1.0,
                                             std::max(distance - 160.0, 10.0), distance + 160.0);

    TestUniforms test;
    test.shadowFromHabitat = Mat4f(lens * view);
    test.water = Vec4f(static_cast<float>(scene_->waterRadiusM()), habitat.shape.y, habitat.shape.z,
                       windVariance_);
    test.options = Vec4f(exposure_, static_cast<float>(strongest - habitat.beams.begin()),
                         static_cast<float>(camera.verticalFovRadians / size_.height),
                         static_cast<float>(kRayStride));

    auto* bytes = static_cast<std::byte*>(frame.uniforms.mapped);
    std::memcpy(bytes, &uniforms, sizeof(uniforms));
    std::memcpy(bytes + kHabitatAt, &habitat, sizeof(habitat));
    std::memcpy(bytes + kTestAt, &test, sizeof(test));
}

void ReflectionTest::drawScene(VkCommandBuffer                   commands,
                               const std::vector<SceneInstance>& instances) const
{
    const VkBuffer     vertices = world_->vertices();
    const VkDeviceSize start    = 0;
    vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &start);
    vkCmdBindIndexBuffer(commands, world_->indices(), 0, VK_INDEX_TYPE_UINT32);
    trianglesDrawn_ = 0;
    for (std::uint32_t i = 0; i < instances.size(); ++i)
    {
        const MeshRange& range = world_->ranges()[instances[i].mesh];
        vkCmdDrawIndexed(commands, range.indexCount, 1, range.firstIndex,
                         static_cast<std::int32_t>(range.firstVertex), i);
        trianglesDrawn_ += static_cast<int>(range.indexCount / 3);
    }
}

std::size_t ReflectionTest::record(const FrameSettings& settings, bool checked, bool readBack)
{
    const std::size_t number = next_;
    next_                    = (next_ + 1) % frames_.size();
    Frame& frame             = frames_.at(number);
    finish(frame);
    fillUniforms(frame, settings);
    const std::vector<SceneInstance> instances = scene_->instancesAt(settings.seconds);

    VkCommandBuffer commands = frame.commands;
    check(vkResetCommandPool(gpu_->device(), frame.pool, 0), "vkResetCommandPool");
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
    vkResetQueryPool(gpu_->device(), frame.times, 0, kTimes);
    const auto stamp = [&](std::uint32_t query) {
        vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, frame.times, query);
    };
    for (const VkPipelineBindPoint point :
         {VK_PIPELINE_BIND_POINT_GRAPHICS, VK_PIPELINE_BIND_POINT_COMPUTE})
    {
        vkCmdBindDescriptorSets(commands, point, pipelineLayout_, 0,
                                static_cast<std::uint32_t>(frame.sets.size()), frame.sets.data(), 0,
                                nullptr);
    }

    stamp(0);
    world_->placeInstances(commands, number, instances, settings.afresh || first_,
                           settings.stale && !first_);
    first_ = false;
    stamp(1);

    // The shadow map, then the scene.
    transition(commands, {handOver(shadow_, forgotten(kSampled), kDepthTarget)});
    VkRenderingAttachmentInfo shadow{.sType       = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                     .imageView   = shadow_.view,
                                     .imageLayout = kDepthTarget.layout,
                                     .loadOp      = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                     .storeOp     = VK_ATTACHMENT_STORE_OP_STORE};
    shadow.clearValue.depthStencil.depth = 1.0F;
    VkRenderingInfo  pass{.sType            = VK_STRUCTURE_TYPE_RENDERING_INFO,
                          .renderArea       = {{0, 0}, shadow_.extent},
                          .layerCount       = 1,
                          .pDepthAttachment = &shadow};
    const VkViewport shadowView{
        0.0F, 0.0F, static_cast<float>(kShadowSize), static_cast<float>(kShadowSize), 0.0F, 1.0F};
    vkCmdBeginRendering(commands, &pass);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipeline_);
    vkCmdSetViewport(commands, 0, 1, &shadowView);
    vkCmdSetScissor(commands, 0, 1, &pass.renderArea);
    drawScene(commands, instances);
    vkCmdEndRendering(commands);

    transition(commands, {handOver(shadow_, kDepthTarget, kSampled),
                          handOver(color_, forgotten(kSampled), kColorTarget),
                          handOver(distance_, forgotten(kSampled), kColorTarget),
                          handOver(depth_, forgotten(kDepthTarget), kDepthTarget)});
    std::array<VkRenderingAttachmentInfo, 2> colors{};
    for (VkRenderingAttachmentInfo& color : colors)
    {
        color = {.sType       = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                 .imageLayout = kColorTarget.layout,
                 .loadOp      = VK_ATTACHMENT_LOAD_OP_CLEAR,
                 .storeOp     = VK_ATTACHMENT_STORE_OP_STORE};
    }
    colors[0].imageView                   = color_.view;
    colors[1].imageView                   = distance_.view;
    colors[1].clearValue.color.float32[0] = 1.0e9F;  // nothing there
    VkRenderingAttachmentInfo depth{.sType       = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                    .imageView   = depth_.view,
                                    .imageLayout = kDepthTarget.layout,
                                    .loadOp      = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                    .storeOp     = VK_ATTACHMENT_STORE_OP_DONT_CARE};
    pass = {.sType                = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea           = {{0, 0}, size_},
            .layerCount           = 1,
            .colorAttachmentCount = static_cast<std::uint32_t>(colors.size()),
            .pColorAttachments    = colors.data(),
            .pDepthAttachment     = &depth};
    // Upside down, as SDL_GPU does it: the simulator's matrices have +y up the screen.
    const auto       width  = static_cast<float>(size_.width);
    const auto       height = static_cast<float>(size_.height);
    const VkViewport view{0.0F, height, width, -height, 0.0F, 1.0F};
    vkCmdBeginRendering(commands, &pass);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, scenePipeline_);
    vkCmdSetViewport(commands, 0, 1, &view);
    vkCmdSetScissor(commands, 0, 1, &pass.renderArea);
    drawScene(commands, instances);
    vkCmdEndRendering(commands);
    transition(commands, {handOver(color_, kColorTarget, kSampled),
                          handOver(distance_, kColorTarget, kSampled),
                          handOver(result_, forgotten(kStorage), kStorage)});
    stamp(2);

    const std::uint32_t across = (size_.width + 7) / 8;
    const std::uint32_t down   = (size_.height + 7) / 8;
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                      reflections_.at(static_cast<std::size_t>(settings.reflection)));
    vkCmdDispatch(commands, across, down, 1);
    transition(commands, {handOver(result_, kStorage, kStorage),
                          handOver(picture_, forgotten(kStorage), kStorage)});
    stamp(3);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, display_);
    vkCmdDispatch(commands, across, down, 1);
    stamp(4);

    if (checked)
    {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, check_);
        vkCmdDispatch(commands, across, down, 1);
    }
    if (readBack)
    {
        transition(commands, {handOver(picture_, kStorage, kCopied)});
        const VkBufferImageCopy copy{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                     .imageExtent      = {size_.width, size_.height, 1}};
        vkCmdCopyImageToBuffer(commands, picture_.handle, kCopied.layout, readBack_.handle, 1,
                               &copy);
    }
    if (checked || readBack)
    {
        const VkMemoryBarrier2 toHost{
            .sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
            .srcStageMask  = VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            .dstStageMask  = VK_PIPELINE_STAGE_2_HOST_BIT,
            .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT};
        const VkDependencyInfo info{.sType              = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .memoryBarrierCount = 1,
                                    .pMemoryBarriers    = &toHost};
        vkCmdPipelineBarrier2(commands, &info);
    }
    check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
    return number;
}

void ReflectionTest::submit(Frame& frame)
{
    const VkCommandBufferSubmitInfo commands{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                                             .commandBuffer = frame.commands};
    const VkSubmitInfo2             info{.sType                  = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                                         .commandBufferInfoCount = 1,
                                         .pCommandBufferInfos    = &commands};
    check(vkQueueSubmit2(gpu_->queue(), 1, &info, frame.done), "vkQueueSubmit2");
    frame.waiting = true;
}

void ReflectionTest::finish(Frame& frame)
{
    if (!frame.waiting)
    {
        return;
    }
    VkDevice device = gpu_->device();
    check(
        vkWaitForFences(device, 1, &frame.done, VK_TRUE, std::numeric_limits<std::uint64_t>::max()),
        "vkWaitForFences");
    check(vkResetFences(device, 1, &frame.done), "vkResetFences");
    frame.waiting = false;
    std::array<std::uint64_t, kTimes> ticks{};
    check(
        vkGetQueryPoolResults(device, frame.times, 0, kTimes, sizeof(ticks), ticks.data(),
                              sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
        "vkGetQueryPoolResults");
    const auto between = [&](std::size_t from, std::size_t to) {
        return static_cast<double>(ticks.at(to) - ticks.at(from)) * gpu_->nanosecondsPerTick() *
               1.0e-6;
    };
    times_.push_back({.instances  = between(0, 1),
                      .drawing    = between(1, 2),
                      .reflection = between(2, 3),
                      .whole      = between(0, 4)});
}

void ReflectionTest::submitFrame(const FrameSettings& settings)
{
    submit(frames_.at(record(settings, false, false)));
}

std::vector<FrameTimes> ReflectionTest::takeTimes()
{
    for (std::size_t f = 0; f < frames_.size(); ++f)
    {
        finish(frames_.at((next_ + f) % frames_.size()));  // the older one first
    }
    return std::exchange(times_, {});
}

void ReflectionTest::savePicture(const FrameSettings& settings, const std::filesystem::path& path)
{
    Frame& frame = frames_.at(record(settings, false, true));
    submit(frame);
    finish(frame);
    if (stbi_write_png(path.string().c_str(), static_cast<int>(size_.width),
                       static_cast<int>(size_.height), 4, readBack_.mapped,
                       static_cast<int>(size_.width * 4)) == 0)
    {
        throw std::runtime_error("could not write " + path.string());
    }
}

CheckResult ReflectionTest::checkRays(const FrameSettings& settings)
{
    std::array<std::uint32_t, kCheckHeader / 4> header{};
    header[5] = kMostRays;
    std::memcpy(checks_.mapped, header.data(), kCheckHeader);
    Frame& frame = frames_.at(record(settings, true, false));
    submit(frame);
    finish(frame);
    std::memcpy(header.data(), checks_.mapped, kCheckHeader);

    CheckResult result{.compared = header[0],
                       .agree    = header[1],
                       .onlyOne  = header[2],
                       .edges    = header[3],
                       .rays     = {}};
    result.rays.resize(std::min(header[4], kMostRays));
    std::memcpy(result.rays.data(), static_cast<const std::byte*>(checks_.mapped) + kCheckHeader,
                result.rays.size() * sizeof(RaySample));
    return result;
}

}  // namespace hardware_rays
