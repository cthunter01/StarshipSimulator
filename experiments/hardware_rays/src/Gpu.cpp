#include "Gpu.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace hardware_rays
{

namespace
{

constexpr std::array<const char*, 3> kExtensions{VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                                                 VK_KHR_RAY_QUERY_EXTENSION_NAME,
                                                 VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
constexpr const char*                kValidationLayer = "VK_LAYER_KHRONOS_validation";

/// The features the test uses, in one chain that can be asked about or asked for.
struct Features
{
    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR structures{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
        .pNext = &rayQuery};
    VkPhysicalDeviceVulkan13Features vulkan13{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &structures};
    VkPhysicalDeviceVulkan12Features vulkan12{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &vulkan13};
    VkPhysicalDeviceFeatures2 all{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                                  .pNext = &vulkan12};

    Features()                           = default;
    ~Features()                          = default;
    Features(const Features&)            = delete;  // it points into itself
    Features& operator=(const Features&) = delete;
    Features(Features&&)                 = delete;
    Features& operator=(Features&&)      = delete;

    /// What is asked for, and its name for whoever's device lacks it.
    [[nodiscard]] std::array<std::pair<VkBool32*, const char*>, 6> needed()
    {
        return {{{&structures.accelerationStructure, "accelerationStructure"},
                 {&rayQuery.rayQuery, "rayQuery"},
                 {&vulkan12.bufferDeviceAddress, "bufferDeviceAddress"},
                 {&vulkan12.hostQueryReset, "hostQueryReset"},
                 {&vulkan13.dynamicRendering, "dynamicRendering"},
                 {&vulkan13.synchronization2, "synchronization2"}}};
    }
};

/// What a device lacks, or nothing.
std::string lacking(VkPhysicalDevice physical)
{
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical, &properties);
    if (properties.apiVersion < VK_API_VERSION_1_3)
    {
        return "Vulkan 1.3";
    }
    std::uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> offered(count);
    vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, offered.data());
    for (const std::string_view wanted : kExtensions)
    {
        if (std::ranges::none_of(offered, [&](const VkExtensionProperties& extension) {
                return wanted == extension.extensionName;
            }))
        {
            return std::string(wanted);
        }
    }
    Features features;
    vkGetPhysicalDeviceFeatures2(physical, &features.all);
    for (const auto& [value, name] : features.needed())
    {
        if (*value == VK_FALSE)
        {
            return name;
        }
    }
    return {};
}

}  // namespace

void check(VkResult result, const char* what)
{
    if (result != VK_SUCCESS)
    {
        throw std::runtime_error(std::string(what) + " failed (VkResult " +
                                 std::to_string(static_cast<int>(result)) + ")");
    }
}

Gpu::Gpu(bool validation)
{
    createInstance(validation);
    createDevice();
}

Gpu::~Gpu()
{
    if (device_ != VK_NULL_HANDLE)
    {
        vkDeviceWaitIdle(device_);
        for (const std::function<void()>& undo : std::views::reverse(undo_))
        {
            undo();
        }
        vkDestroyCommandPool(device_, pool_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    if (messenger_ != VK_NULL_HANDLE)
    {
        const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));
        destroy(instance_, messenger_, nullptr);
    }
    vkDestroyInstance(instance_, nullptr);
}

VkBool32 Gpu::complain(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                       VkDebugUtilsMessageTypeFlagsEXT /*types*/,
                       const VkDebugUtilsMessengerCallbackDataEXT* data, void* gpu)
{
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
    {
        ++static_cast<Gpu*>(gpu)->complaints_;
        std::fprintf(stderr, "validation: %s\n", data->pMessage);
    }
    return VK_FALSE;
}

void Gpu::createInstance(bool validation)
{
    const VkApplicationInfo app{.sType            = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                .pApplicationName = "StarshipSimulator hardware ray test",
                                .apiVersion       = VK_API_VERSION_1_3};
    const VkDebugUtilsMessengerCreateInfoEXT messenger{
        .sType           = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType     = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT,
        .pfnUserCallback = complain,
        .pUserData       = this};
    // The barriers are part of what is being shown to be right, so have them checked too.
    const VkValidationFeatureEnableEXT synchronization =
        VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    const VkValidationFeaturesEXT    checks{.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
                                            .pNext = &messenger,
                                            .enabledValidationFeatureCount = 1,
                                            .pEnabledValidationFeatures    = &synchronization};
    const std::array<const char*, 1> layers{kValidationLayer};
    const std::array<const char*, 1> extensions{VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
    const VkInstanceCreateInfo       info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                          .pNext = validation ? &checks : nullptr,
                                          .pApplicationInfo        = &app,
                                          .enabledLayerCount       = validation ? 1U : 0U,
                                          .ppEnabledLayerNames     = layers.data(),
                                          .enabledExtensionCount   = validation ? 1U : 0U,
                                          .ppEnabledExtensionNames = extensions.data()};
    const VkResult                   result = vkCreateInstance(&info, nullptr, &instance_);
    if (result == VK_ERROR_LAYER_NOT_PRESENT)
    {
        throw Unsupported{"the validation layer is not installed: run without --validation"};
    }
    check(result, "vkCreateInstance");
    if (validation)
    {
        const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
        check(create(instance_, &messenger, nullptr, &messenger_),
              "vkCreateDebugUtilsMessengerEXT");
    }
}

void Gpu::createDevice()
{
    std::uint32_t count = 0;
    check(vkEnumeratePhysicalDevices(instance_, &count, nullptr), "vkEnumeratePhysicalDevices");
    std::vector<VkPhysicalDevice> devices(count);
    check(vkEnumeratePhysicalDevices(instance_, &count, devices.data()),
          "vkEnumeratePhysicalDevices");
    std::string why = "no Vulkan device";
    for (VkPhysicalDevice candidate : devices)
    {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(candidate, &properties);
        const std::string missing = lacking(candidate);
        if (missing.empty())
        {
            physical_           = candidate;
            name_               = properties.deviceName;
            nanosecondsPerTick_ = static_cast<double>(properties.limits.timestampPeriod);
            break;
        }
        why = std::string(properties.deviceName) + " has no " + missing;
    }
    if (physical_ == VK_NULL_HANDLE)
    {
        throw Unsupported{why};
    }

    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
                                           .pNext = &limits};
    vkGetPhysicalDeviceProperties2(physical_, &properties);
    scratchAlignment_ = limits.minAccelerationStructureScratchOffsetAlignment;

    std::uint32_t families = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &families, nullptr);
    std::vector<VkQueueFamilyProperties> queues(families);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &families, queues.data());
    constexpr VkQueueFlags kBoth = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    const auto             found = std::ranges::find_if(queues, [](const auto& family) {
        return (family.queueFlags & kBoth) == kBoth && family.timestampValidBits > 0;
    });
    if (found == queues.end())
    {
        throw Unsupported{name_ + " has no queue that draws, computes and keeps time"};
    }
    queueFamily_ = static_cast<std::uint32_t>(std::distance(queues.begin(), found));

    // Only what is used, and only now that it is known to be there.
    Features features;
    for (const auto& [value, name] : features.needed())
    {
        *value = VK_TRUE;
    }
    const float                   priority = 1.0F;
    const VkDeviceQueueCreateInfo queue{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                        .queueFamilyIndex = queueFamily_,
                                        .queueCount       = 1,
                                        .pQueuePriorities = &priority};
    const VkDeviceCreateInfo      info{
        .sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext                   = &features.all,
        .queueCreateInfoCount    = 1,
        .pQueueCreateInfos       = &queue,
        .enabledExtensionCount   = static_cast<std::uint32_t>(kExtensions.size()),
        .ppEnabledExtensionNames = kExtensions.data()};
    check(vkCreateDevice(physical_, &info, nullptr, &device_), "vkCreateDevice");
    vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);

    const VkCommandPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                       .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                                       .queueFamilyIndex = queueFamily_};
    check(vkCreateCommandPool(device_, &pool, nullptr, &pool_), "vkCreateCommandPool");

    const auto load = [this](auto& function, const char* symbol) {
        function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(
            vkGetDeviceProcAddr(device_, symbol));
    };
    load(createAccelerationStructure, "vkCreateAccelerationStructureKHR");
    load(destroyAccelerationStructure, "vkDestroyAccelerationStructureKHR");
    load(accelerationStructureSizes, "vkGetAccelerationStructureBuildSizesKHR");
    load(accelerationStructureAddress, "vkGetAccelerationStructureDeviceAddressKHR");
    load(buildAccelerationStructures, "vkCmdBuildAccelerationStructuresKHR");
}

VkDeviceMemory Gpu::allocate(const VkMemoryRequirements& needs, VkMemoryPropertyFlags flags,
                             bool address)
{
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical_, &memory);
    for (std::uint32_t type = 0; type < memory.memoryTypeCount; ++type)
    {
        const bool allowed = (needs.memoryTypeBits & (1U << type)) != 0;
        if (!allowed || (memory.memoryTypes[type].propertyFlags & flags) != flags)
        {
            continue;
        }
        const VkMemoryAllocateFlagsInfo withAddress{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
            .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
        const VkMemoryAllocateInfo info{.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                        .pNext           = address ? &withAddress : nullptr,
                                        .allocationSize  = needs.size,
                                        .memoryTypeIndex = type};
        VkDeviceMemory             result = VK_NULL_HANDLE;
        check(vkAllocateMemory(device_, &info, nullptr, &result), "vkAllocateMemory");
        allocated_ += needs.size;
        return result;
    }
    throw std::runtime_error("no suitable kind of memory");
}

Buffer Gpu::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible)
{
    Buffer buffer;
    buffer.size = size;
    const VkBufferCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage};
    check(vkCreateBuffer(device_, &info, nullptr, &buffer.handle), "vkCreateBuffer");
    VkMemoryRequirements needs{};
    vkGetBufferMemoryRequirements(device_, buffer.handle, &needs);
    const bool addressed = (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0;
    buffer.memory        = allocate(
        needs,
        hostVisible ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                    : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        addressed);
    check(vkBindBufferMemory(device_, buffer.handle, buffer.memory, 0), "vkBindBufferMemory");
    if (hostVisible)
    {
        check(vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped),
              "vkMapMemory");
    }
    if (addressed)
    {
        const VkBufferDeviceAddressInfo where{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                                              .buffer = buffer.handle};
        buffer.address = vkGetBufferDeviceAddress(device_, &where);
    }
    onExit([this, buffer] {
        vkDestroyBuffer(device_, buffer.handle, nullptr);
        vkFreeMemory(device_, buffer.memory, nullptr);
    });
    return buffer;
}

Buffer Gpu::uploadBuffer(std::span<const std::byte> data, VkBufferUsageFlags usage)
{
    const Buffer staging = createBuffer(data.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::memcpy(staging.mapped, data.data(), data.size());
    const Buffer buffer =
        createBuffer(data.size(), usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
    run([&](VkCommandBuffer commands) {
        const VkBufferCopy all{.srcOffset = 0, .dstOffset = 0, .size = data.size()};
        vkCmdCopyBuffer(commands, staging.handle, buffer.handle, 1, &all);
    });
    return buffer;
}

Image Gpu::createImage(VkFormat format, VkExtent2D extent, VkImageUsageFlags usage,
                       VkImageAspectFlags aspect)
{
    Image                   image{.format = format, .extent = extent, .aspect = aspect};
    const VkImageCreateInfo info{.sType       = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                                 .imageType   = VK_IMAGE_TYPE_2D,
                                 .format      = format,
                                 .extent      = {extent.width, extent.height, 1},
                                 .mipLevels   = 1,
                                 .arrayLayers = 1,
                                 .samples     = VK_SAMPLE_COUNT_1_BIT,
                                 .tiling      = VK_IMAGE_TILING_OPTIMAL,
                                 .usage       = usage};
    check(vkCreateImage(device_, &info, nullptr, &image.handle), "vkCreateImage");
    VkMemoryRequirements needs{};
    vkGetImageMemoryRequirements(device_, image.handle, &needs);
    image.memory = allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false);
    check(vkBindImageMemory(device_, image.handle, image.memory, 0), "vkBindImageMemory");
    const VkImageViewCreateInfo view{.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                     .image            = image.handle,
                                     .viewType         = VK_IMAGE_VIEW_TYPE_2D,
                                     .format           = format,
                                     .subresourceRange = {aspect, 0, 1, 0, 1}};
    check(vkCreateImageView(device_, &view, nullptr, &image.view), "vkCreateImageView");
    onExit([this, image] {
        vkDestroyImageView(device_, image.view, nullptr);
        vkDestroyImage(device_, image.handle, nullptr);
        vkFreeMemory(device_, image.memory, nullptr);
    });
    return image;
}

VkShaderModule Gpu::loadShader(const std::filesystem::path& path)
{
    std::ifstream           file(path, std::ios::binary);
    const std::vector<char> bytes{std::istreambuf_iterator<char>(file), {}};
    if (bytes.empty() || bytes.size() % 4 != 0)
    {
        throw std::runtime_error("no shader at " + path.string());
    }
    std::vector<std::uint32_t> words(bytes.size() / 4);
    std::memcpy(words.data(), bytes.data(), bytes.size());
    const VkShaderModuleCreateInfo info{.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                        .codeSize = bytes.size(),
                                        .pCode    = words.data()};
    VkShaderModule                 shader = VK_NULL_HANDLE;
    check(vkCreateShaderModule(device_, &info, nullptr, &shader), "vkCreateShaderModule");
    onExit([this, shader] { vkDestroyShaderModule(device_, shader, nullptr); });
    return shader;
}

void Gpu::onExit(std::function<void()> undo)
{
    undo_.push_back(std::move(undo));
}

void Gpu::run(const std::function<void(VkCommandBuffer)>& record)
{
    const VkCommandBufferAllocateInfo info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                           .commandPool        = pool_,
                                           .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                           .commandBufferCount = 1};
    VkCommandBuffer                   commands = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(device_, &info, &commands), "vkAllocateCommandBuffers");
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
    record(commands);
    check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
    const VkCommandBufferSubmitInfo buffer{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                                           .commandBuffer = commands};
    const VkSubmitInfo2             submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                                           .commandBufferInfoCount = 1,
                                           .pCommandBufferInfos    = &buffer};
    check(vkQueueSubmit2(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2");
    check(vkQueueWaitIdle(queue_), "vkQueueWaitIdle");
    vkFreeCommandBuffers(device_, pool_, 1, &commands);
}

}  // namespace hardware_rays
