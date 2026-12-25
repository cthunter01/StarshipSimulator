// How far do SDL_GPU's own options get us toward hardware rays? This asks for them the supported
// way, SDL_GPUVulkanOptions, and then tries the first thing that needs them: a compute pipeline
// whose shader makes a ray query. Run it with the trace library to see what SDL passes on:
//
//   SDL_VULKAN_LIBRARY=.../libhardware_rays_trace.so hardware_rays_sdl_probe ray_query_probe.spv
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_version.h>
#include <SDL3/SDL_video.h>
#include <vulkan/vulkan.h>

namespace
{

std::vector<Uint8> readFile(const char* path)
{
    std::ifstream           file(path, std::ios::binary);
    const std::vector<char> text{std::istreambuf_iterator<char>(file), {}};
    return {text.begin(), text.end()};
}

SDL_GPUDevice* createDevice(SDL_GPUVulkanOptions* options)
{
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, true);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_OPTIONS_POINTER, options);
    SDL_GPUDevice* device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return device;
}

}  // namespace

int main(int argc, char** argv)
{
    // The answers and the validation layer's messages in the order they happen.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2)
    {
        std::printf("usage: hardware_rays_sdl_probe ray_query_probe.spv\n");
        return 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::printf("SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    const int version = SDL_GetVersion();
    std::printf("SDL %d.%d.%d\n", SDL_VERSIONNUM_MAJOR(version), SDL_VERSIONNUM_MINOR(version),
                SDL_VERSIONNUM_MICRO(version));

    // Everything a ray query needs, in the feature list SDL says it reads.
    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{};
    rayQuery.sType    = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    rayQuery.rayQuery = VK_TRUE;
    VkPhysicalDeviceAccelerationStructureFeaturesKHR structures{};
    structures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    structures.pNext = &rayQuery;
    structures.accelerationStructure = VK_TRUE;
    VkPhysicalDeviceVulkan12Features vulkan12{};
    vulkan12.sType               = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    vulkan12.pNext               = &structures;
    vulkan12.bufferDeviceAddress = VK_TRUE;

    std::array<const char*, 3> extensions{VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                                          VK_KHR_RAY_QUERY_EXTENSION_NAME,
                                          VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};

    SDL_GPUVulkanOptions options{};
    options.vulkan_api_version     = VK_API_VERSION_1_3;
    options.feature_list           = &vulkan12;
    options.device_extension_count = static_cast<Uint32>(extensions.size());
    options.device_extension_names = extensions.data();

    SDL_GPUDevice* device = createDevice(&options);
    std::printf("1. a device with the ray extensions asked for: %s\n",
                device != nullptr ? "created" : SDL_GetError());
    if (device == nullptr)
    {
        SDL_Quit();
        return 1;
    }

    // An acceleration structure is built from buffers with a device address, in a buffer of its
    // own usage. SDL's usage flags are these six, and it refuses to guess at others.
    const SDL_GPUBufferCreateInfo storage{.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                                                   SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE,
                                          .size  = 65536,
                                          .props = 0};
    SDL_GPUBuffer*                buffer = SDL_CreateGPUBuffer(device, &storage);
    std::printf("2. a storage buffer: %s (its VkBuffer, usage and address are not to be had)\n",
                buffer != nullptr ? "created" : SDL_GetError());

    // The pipeline. The structure is declared as the storage buffer SDL will lay its slot out for.
    const std::vector<Uint8>               code = readFile(argv[1]);
    const SDL_GPUComputePipelineCreateInfo info{.code_size    = code.size(),
                                                .code         = code.data(),
                                                .entrypoint   = "main",
                                                .format       = SDL_GPU_SHADERFORMAT_SPIRV,
                                                .num_samplers = 0,
                                                .num_readonly_storage_textures  = 0,
                                                .num_readonly_storage_buffers   = 1,
                                                .num_readwrite_storage_textures = 0,
                                                .num_readwrite_storage_buffers  = 1,
                                                .num_uniform_buffers            = 0,
                                                .threadcount_x                  = 1,
                                                .threadcount_y                  = 1,
                                                .threadcount_z                  = 1,
                                                .props                          = 0};
    std::printf(
        "3. a compute pipeline with a ray query in it (validation speaks below, if at "
        "all):\n");
    SDL_GPUComputePipeline* pipeline = SDL_CreateGPUComputePipeline(device, &info);
    std::printf("   %s\n", pipeline != nullptr ? "the driver returned a pipeline, valid or not"
                                               : SDL_GetError());

    SDL_ReleaseGPUComputePipeline(device, pipeline);
    SDL_ReleaseGPUBuffer(device, buffer);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    return 0;
}
