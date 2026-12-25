// A stand-in for the Vulkan loader that prints what an SDL program asks vkCreateDevice for, and
// passes everything on to the real loader. SDL loads whatever library SDL_VULKAN_LIBRARY names:
//
//   SDL_VULKAN_LIBRARY=.../libhardware_rays_trace.so StarshipSimulator ...
//
// It prints to the standard error stream, or into the file HARDWARE_RAYS_TRACE names.
//
// It is evidence for FINDINGS.md, not a way in: a program that took its VkDevice from here would be
// living on private handles.
#include <dlfcn.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <vulkan/vulkan.h>

namespace
{

PFN_vkGetInstanceProcAddr realGetInstanceProcAddr()
{
    static const auto s_function = [] {
        void* library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        return library == nullptr ? nullptr
                                  : reinterpret_cast<PFN_vkGetInstanceProcAddr>(
                                        dlsym(library, "vkGetInstanceProcAddr"));
    }();
    return s_function;
}

std::FILE* out()
{
    static std::FILE* const s_file = [] {
        const char* path = std::getenv("HARDWARE_RAYS_TRACE");
        std::FILE*  file = path == nullptr ? nullptr : std::fopen(path, "w");
        if (file != nullptr)
        {
            std::setvbuf(file, nullptr, _IOLBF, BUFSIZ);
        }
        return file == nullptr ? stderr : file;
    }();
    return s_file;
}

PFN_vkCreateInstance g_createInstance = nullptr;
PFN_vkCreateDevice   g_createDevice   = nullptr;

const char* structName(VkStructureType type)
{
    switch (type)
    {
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2:
            return "VkPhysicalDeviceFeatures2";
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES:
            return "VkPhysicalDeviceVulkan11Features";
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES:
            return "VkPhysicalDeviceVulkan12Features";
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES:
            return "VkPhysicalDeviceVulkan13Features";
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR:
            return "VkPhysicalDeviceAccelerationStructureFeaturesKHR";
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR:
            return "VkPhysicalDeviceRayQueryFeaturesKHR";
        default:
            return "another struct";
    }
}

VKAPI_ATTR VkResult VKAPI_CALL tracedCreateInstance(const VkInstanceCreateInfo*  info,
                                                    const VkAllocationCallbacks* allocator,
                                                    VkInstance*                  instance)
{
    const std::uint32_t version =
        info->pApplicationInfo != nullptr ? info->pApplicationInfo->apiVersion : VK_API_VERSION_1_0;
    std::fprintf(out(), "[trace] vkCreateInstance: Vulkan %u.%u\n", VK_API_VERSION_MAJOR(version),
                 VK_API_VERSION_MINOR(version));
    return g_createInstance(info, allocator, instance);
}

VKAPI_ATTR VkResult VKAPI_CALL tracedCreateDevice(VkPhysicalDevice             physical,
                                                  const VkDeviceCreateInfo*    info,
                                                  const VkAllocationCallbacks* allocator,
                                                  VkDevice*                    device)
{
    std::fprintf(out(), "[trace] vkCreateDevice: %u extensions\n", info->enabledExtensionCount);
    for (std::uint32_t i = 0; i < info->enabledExtensionCount; ++i)
    {
        std::fprintf(out(), "[trace]   extension %s\n", info->ppEnabledExtensionNames[i]);
    }
    if (info->pNext == nullptr)
    {
        std::fprintf(out(), "[trace]   no feature chain: only VkPhysicalDeviceFeatures\n");
    }
    for (const auto* next = static_cast<const VkBaseInStructure*>(info->pNext); next != nullptr;
         next             = next->pNext)
    {
        std::fprintf(out(), "[trace]   feature chain: %s\n", structName(next->sType));
        if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)
        {
            VkPhysicalDeviceVulkan12Features features;
            std::memcpy(&features, next, sizeof(features));
            std::fprintf(out(), "[trace]     bufferDeviceAddress = %u\n",
                         features.bufferDeviceAddress);
        }
    }
    return g_createDevice(physical, info, allocator, device);
}

}  // namespace

extern "C" __attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
vkGetInstanceProcAddr(VkInstance instance, const char* name)
{
    const PFN_vkGetInstanceProcAddr real = realGetInstanceProcAddr();
    if (real == nullptr)
    {
        return nullptr;
    }
    const PFN_vkVoidFunction function = real(instance, name);
    if (function != nullptr && std::strcmp(name, "vkCreateInstance") == 0)
    {
        g_createInstance = reinterpret_cast<PFN_vkCreateInstance>(function);
        return reinterpret_cast<PFN_vkVoidFunction>(tracedCreateInstance);
    }
    if (function != nullptr && std::strcmp(name, "vkCreateDevice") == 0)
    {
        g_createDevice = reinterpret_cast<PFN_vkCreateDevice>(function);
        return reinterpret_cast<PFN_vkVoidFunction>(tracedCreateDevice);
    }
    return function;
}
