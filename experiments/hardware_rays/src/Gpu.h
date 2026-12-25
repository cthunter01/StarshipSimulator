#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>

// A Vulkan 1.3 device with ray queries, without a window, and the few things this test needs made
// on it. Nothing here is shared with the simulator's renderer, which has a device of its own from
// SDL.
namespace hardware_rays
{

/// Throws std::runtime_error naming the call if it failed.
void check(VkResult result, const char* what);

struct Buffer
{
    VkBuffer        handle  = VK_NULL_HANDLE;
    VkDeviceMemory  memory  = VK_NULL_HANDLE;
    VkDeviceSize    size    = 0;
    VkDeviceAddress address = 0;        // where the buffer was made to have one
    void*           mapped  = nullptr;  // where the host can see it
};

struct Image
{
    VkImage            handle = VK_NULL_HANDLE;
    VkDeviceMemory     memory = VK_NULL_HANDLE;
    VkImageView        view   = VK_NULL_HANDLE;
    VkFormat           format = VK_FORMAT_UNDEFINED;
    VkExtent2D         extent{};
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
};

/// Nothing on this machine can do it: a message for the user, not a fault.
struct Unsupported
{
    std::string why;
};

class Gpu
{
public:
    /// Picks the first device that has everything the test needs, checking each feature before it
    /// asks for it; throws Unsupported if there is none. `validation` turns on the validation
    /// layer with its synchronisation checks.
    explicit Gpu(bool validation);
    ~Gpu();
    Gpu(const Gpu&)            = delete;
    Gpu& operator=(const Gpu&) = delete;
    Gpu(Gpu&&)                 = delete;
    Gpu& operator=(Gpu&&)      = delete;

    [[nodiscard]] VkDevice           device() const { return device_; }
    [[nodiscard]] VkQueue            queue() const { return queue_; }
    [[nodiscard]] std::uint32_t      queueFamily() const { return queueFamily_; }
    [[nodiscard]] const std::string& name() const { return name_; }
    [[nodiscard]] double             nanosecondsPerTick() const { return nanosecondsPerTick_; }
    [[nodiscard]] VkDeviceSize       scratchAlignment() const { return scratchAlignment_; }
    [[nodiscard]] VkDeviceSize       allocatedBytes() const { return allocated_; }
    /// What the validation layer has said so far: its errors and warnings.
    [[nodiscard]] int complaints() const { return complaints_; }

    /// Everything made here lives until the device goes.
    [[nodiscard]] Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                      bool hostVisible);
    [[nodiscard]] Buffer uploadBuffer(std::span<const std::byte> data, VkBufferUsageFlags usage);
    [[nodiscard]] Image  createImage(VkFormat format, VkExtent2D extent, VkImageUsageFlags usage,
                                     VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT);
    [[nodiscard]] VkShaderModule loadShader(const std::filesystem::path& path);
    void                         onExit(std::function<void()> undo);

    /// Records commands, runs them and waits for them.
    void run(const std::function<void(VkCommandBuffer)>& record);

    // The ray tracing extension's calls, which the loader does not export.
    PFN_vkCreateAccelerationStructureKHR           createAccelerationStructure  = nullptr;
    PFN_vkDestroyAccelerationStructureKHR          destroyAccelerationStructure = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR    accelerationStructureSizes   = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR accelerationStructureAddress = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR        buildAccelerationStructures  = nullptr;

private:
    [[nodiscard]] VkDeviceMemory allocate(const VkMemoryRequirements& needs,
                                          VkMemoryPropertyFlags flags, bool address);
    void                         createInstance(bool validation);
    void                         createDevice();

    static VKAPI_ATTR VkBool32 VKAPI_CALL complain(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                   VkDebugUtilsMessageTypeFlagsEXT        types,
                                                   const VkDebugUtilsMessengerCallbackDataEXT* data,
                                                   void*                                       gpu);

    VkInstance                         instance_    = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT           messenger_   = VK_NULL_HANDLE;
    VkPhysicalDevice                   physical_    = VK_NULL_HANDLE;
    VkDevice                           device_      = VK_NULL_HANDLE;
    VkQueue                            queue_       = VK_NULL_HANDLE;
    VkCommandPool                      pool_        = VK_NULL_HANDLE;
    std::uint32_t                      queueFamily_ = 0;
    std::string                        name_;
    double                             nanosecondsPerTick_ = 1.0;
    VkDeviceSize                       scratchAlignment_   = 256;
    VkDeviceSize                       allocated_          = 0;
    int                                complaints_         = 0;
    std::vector<std::function<void()>> undo_;
};

}  // namespace hardware_rays
