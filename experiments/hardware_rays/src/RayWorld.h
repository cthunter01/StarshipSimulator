#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <vulkan/vulkan.h>

#include "Gpu.h"
#include "RiverScene.h"

namespace hardware_rays
{

/// Frames recorded while the GPU still works on the one before.
inline constexpr std::size_t kFramesInFlight = 2;

/// Where a mesh lies in the shared vertex and index buffers.
struct MeshRange
{
    std::uint32_t firstIndex  = 0;
    std::uint32_t indexCount  = 0;
    std::uint32_t firstVertex = 0;
    std::uint32_t vertexCount = 0;
};

/// The scene for a ray query: a bottom-level acceleration structure for every mesh, built once from
/// the very buffers the rasteriser draws, and over them a top-level structure of the instances,
/// which follows the trains from frame to frame.
class RayWorld
{
public:
    RayWorld(Gpu& gpu, const RiverScene& scene);

    /// Builds every mesh's structure. Once is enough; more often only to time it. Waits for
    /// earlier builds to finish, and leaves the structures ready to be built into the top one.
    void buildMeshes(VkCommandBuffer commands) const;

    /// Takes the instances where they are now: into this frame's buffers, and then into the
    /// top-level structure, afresh or by adjusting what the last frame left in it. The number and
    /// order of the instances never change, which is what makes adjusting it allowed. `stale`
    /// leaves the structure as it was, for seeing the checks notice.
    void placeInstances(VkCommandBuffer commands, std::size_t frame,
                        std::span<const SceneInstance> instances, bool afresh, bool stale = false);

    [[nodiscard]] const std::vector<MeshRange>&     ranges() const { return ranges_; }
    [[nodiscard]] VkBuffer                          vertices() const { return vertices_.handle; }
    [[nodiscard]] VkBuffer                          indices() const { return indices_.handle; }
    [[nodiscard]] const VkAccelerationStructureKHR& top() const { return top_.handle; }
    [[nodiscard]] VkBuffer instances(std::size_t frame) const { return places_.at(frame).handle; }

    [[nodiscard]] VkDeviceSize  meshBytes() const { return meshBytes_; }
    [[nodiscard]] VkDeviceSize  topBytes() const { return top_.buffer.size; }
    [[nodiscard]] std::uint32_t triangles() const { return triangles_; }

private:
    struct Structure
    {
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        Buffer                     buffer;
        VkDeviceAddress            address = 0;
    };

    /// As the shaders have it (scene.glsl).
    struct Place
    {
        std::array<float, 16>        model{};
        std::array<std::uint32_t, 4> mesh{};
    };

    [[nodiscard]] Structure createStructure(VkAccelerationStructureTypeKHR type, VkDeviceSize size);
    [[nodiscard]] VkAccelerationStructureBuildGeometryInfoKHR topBuild() const;

    Gpu*                                            gpu_ = nullptr;
    Buffer                                          vertices_;
    Buffer                                          indices_;
    std::vector<MeshRange>                          ranges_;
    std::vector<Structure>                          meshes_;
    std::vector<VkAccelerationStructureGeometryKHR> geometries_;
    std::vector<VkDeviceSize>                       scratchAt_;
    Buffer                                          meshScratch_;
    VkAccelerationStructureGeometryKHR              instanceGeometry_{};
    std::uint32_t                                   instanceCount_ = 0;
    Structure                                       top_;
    Buffer                                          topScratch_;
    std::array<Buffer, kFramesInFlight>             instanceData_;
    std::array<Buffer, kFramesInFlight>             places_;
    VkDeviceSize                                    meshBytes_ = 0;
    std::uint32_t                                   triangles_ = 0;
};

}  // namespace hardware_rays
