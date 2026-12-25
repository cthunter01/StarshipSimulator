#include "RayWorld.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace hardware_rays
{

using namespace StarshipSimulator;

namespace
{

constexpr VkBuildAccelerationStructureFlagsKHR kMeshFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
constexpr VkBuildAccelerationStructureFlagsKHR kTopFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
    VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;

/// Makes what one stage wrote to memory seen by another.
void barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from, VkAccessFlags2 wrote,
             VkPipelineStageFlags2 to, VkAccessFlags2 reads)
{
    const VkMemoryBarrier2 memory{.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                  .srcStageMask  = from,
                                  .srcAccessMask = wrote,
                                  .dstStageMask  = to,
                                  .dstAccessMask = reads};
    const VkDependencyInfo info{.sType              = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                .memoryBarrierCount = 1,
                                .pMemoryBarriers    = &memory};
    vkCmdPipelineBarrier2(commands, &info);
}

constexpr VkPipelineStageFlags2 kBuilds = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
constexpr VkAccessFlags2        kReadStructure  = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
constexpr VkAccessFlags2        kWriteStructure = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;

}  // namespace

RayWorld::RayWorld(Gpu& gpu, const RiverScene& scene) : gpu_(&gpu)
{
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    for (const SceneMesh& mesh : scene.meshes())
    {
        ranges_.push_back({.firstIndex  = static_cast<std::uint32_t>(indices.size()),
                           .indexCount  = static_cast<std::uint32_t>(mesh.mesh.indices.size()),
                           .firstVertex = static_cast<std::uint32_t>(vertices.size()),
                           .vertexCount = static_cast<std::uint32_t>(mesh.mesh.vertices.size())});
        vertices.insert(vertices.end(), mesh.mesh.vertices.begin(), mesh.mesh.vertices.end());
        indices.insert(indices.end(), mesh.mesh.indices.begin(), mesh.mesh.indices.end());
    }
    triangles_ = static_cast<std::uint32_t>(indices.size() / 3);

    constexpr VkBufferUsageFlags kShared =
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    vertices_ = gpu.uploadBuffer(std::as_bytes(std::span(vertices)),
                                 kShared | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    indices_  = gpu.uploadBuffer(std::as_bytes(std::span(indices)),
                                 kShared | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);

    // A structure for each mesh, all built in one go from one scratch buffer.
    VkDeviceSize scratch = 0;
    for (const MeshRange& range : ranges_)
    {
        VkAccelerationStructureGeometryKHR geometry{
            .sType        = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
            .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
            .flags        = VK_GEOMETRY_OPAQUE_BIT_KHR};
        geometry.geometry.triangles = {
            .sType         = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
            .vertexFormat  = VK_FORMAT_R32G32B32_SFLOAT,
            .vertexData    = {.deviceAddress =
                                  vertices_.address + (range.firstVertex * sizeof(Vertex))},
            .vertexStride  = sizeof(Vertex),
            .maxVertex     = range.vertexCount - 1,
            .indexType     = VK_INDEX_TYPE_UINT32,
            .indexData     = {.deviceAddress =
                                  indices_.address + (range.firstIndex * sizeof(std::uint32_t))},
            .transformData = {}};
        const VkAccelerationStructureBuildGeometryInfoKHR build{
            .sType         = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
            .type          = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
            .flags         = kMeshFlags,
            .geometryCount = 1,
            .pGeometries   = &geometry};
        const std::uint32_t                      count = range.indexCount / 3;
        VkAccelerationStructureBuildSizesInfoKHR sizes{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        gpu.accelerationStructureSizes(
            gpu.device(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, &count, &sizes);
        meshes_.push_back(createStructure(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                                          sizes.accelerationStructureSize));
        meshBytes_ += sizes.accelerationStructureSize;
        geometries_.push_back(geometry);
        scratchAt_.push_back(scratch);
        const VkDeviceSize step = gpu.scratchAlignment();
        scratch += (sizes.buildScratchSize + step - 1) / step * step;
    }
    constexpr VkBufferUsageFlags kScratch =
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    // One step more than it needs, to start on a multiple of what the device asks for.
    meshScratch_ = gpu.createBuffer(scratch + gpu.scratchAlignment(), kScratch, false);

    // And one over all their instances.
    instanceCount_ = static_cast<std::uint32_t>(scene.instancesAt(0.0).size());
    for (std::size_t frame = 0; frame < kFramesInFlight; ++frame)
    {
        instanceData_.at(frame) = gpu.createBuffer(
            instanceCount_ * sizeof(VkAccelerationStructureInstanceKHR),
            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
            true);
        places_.at(frame) = gpu.createBuffer(instanceCount_ * sizeof(Place),
                                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
    instanceGeometry_ = {.sType        = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
                         .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
                         .flags        = VK_GEOMETRY_OPAQUE_BIT_KHR};
    instanceGeometry_.geometry.instances = {
        .sType           = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
        .arrayOfPointers = VK_FALSE,
        .data            = {.deviceAddress = instanceData_[0].address}};
    const VkAccelerationStructureBuildGeometryInfoKHR build = topBuild();
    VkAccelerationStructureBuildSizesInfoKHR          sizes{
        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    gpu.accelerationStructureSizes(gpu.device(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                   &build, &instanceCount_, &sizes);
    top_        = createStructure(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
                                  sizes.accelerationStructureSize);
    topScratch_ = gpu.createBuffer(
        std::max(sizes.buildScratchSize, sizes.updateScratchSize) + gpu.scratchAlignment(),
        kScratch, false);
}

RayWorld::Structure RayWorld::createStructure(VkAccelerationStructureTypeKHR type,
                                              VkDeviceSize                   size)
{
    Structure structure;
    structure.buffer = gpu_->createBuffer(size,
                                          VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                                              VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                          false);
    const VkAccelerationStructureCreateInfoKHR info{
        .sType  = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
        .buffer = structure.buffer.handle,
        .size   = size,
        .type   = type};
    check(gpu_->createAccelerationStructure(gpu_->device(), &info, nullptr, &structure.handle),
          "vkCreateAccelerationStructureKHR");
    const VkAccelerationStructureDeviceAddressInfoKHR where{
        .sType                 = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
        .accelerationStructure = structure.handle};
    structure.address = gpu_->accelerationStructureAddress(gpu_->device(), &where);
    gpu_->onExit([gpu = gpu_, handle = structure.handle] {
        gpu->destroyAccelerationStructure(gpu->device(), handle, nullptr);
    });
    return structure;
}

void RayWorld::buildMeshes(VkCommandBuffer commands) const
{
    const VkDeviceSize    step  = gpu_->scratchAlignment();
    const VkDeviceAddress start = (meshScratch_.address + step - 1) / step * step;
    std::vector<VkAccelerationStructureBuildGeometryInfoKHR>     builds;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR>        counts(meshes_.size());
    std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> ranges;
    for (std::size_t m = 0; m < meshes_.size(); ++m)
    {
        builds.push_back({.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
                          .type  = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                          .flags = kMeshFlags,
                          .mode  = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
                          .dstAccelerationStructure = meshes_[m].handle,
                          .geometryCount            = 1,
                          .pGeometries              = &geometries_[m],
                          .scratchData              = {.deviceAddress = start + scratchAt_[m]}});
        counts[m] = {.primitiveCount = ranges_[m].indexCount / 3};
        ranges.push_back(&counts[m]);
    }
    barrier(commands, kBuilds, kWriteStructure, kBuilds, kReadStructure | kWriteStructure);
    gpu_->buildAccelerationStructures(commands, static_cast<std::uint32_t>(builds.size()),
                                      builds.data(), ranges.data());
    barrier(commands, kBuilds, kWriteStructure, kBuilds, kReadStructure);
}

VkAccelerationStructureBuildGeometryInfoKHR RayWorld::topBuild() const
{
    return {.sType         = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
            .type          = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
            .flags         = kTopFlags,
            .geometryCount = 1,
            .pGeometries   = &instanceGeometry_};
}

void RayWorld::placeInstances(VkCommandBuffer commands, std::size_t frame,
                              std::span<const SceneInstance> instances, bool afresh, bool stale)
{
    if (instances.size() != instanceCount_)
    {
        throw std::logic_error("the number of instances changed");
    }
    std::vector<VkAccelerationStructureInstanceKHR> data;
    std::vector<Place>                              places;
    for (const SceneInstance& instance : instances)
    {
        const Mat3f turn(instance.turn);
        const Vec3f at(instance.position);
        const auto  number = static_cast<std::uint32_t>(data.size());

        VkAccelerationStructureInstanceKHR entry{};
        Place                              place;
        for (int row = 0; row < 3; ++row)
        {
            for (int column = 0; column < 3; ++column)
            {
                entry.transform.matrix[row][column]                          = turn[column][row];
                place.model.at(static_cast<std::size_t>((column * 4) + row)) = turn[column][row];
            }
            entry.transform.matrix[row][3]                     = at[row];
            place.model.at(static_cast<std::size_t>(12 + row)) = at[row];
        }
        place.model[15] = 1.0F;
        place.mesh      = {ranges_[instance.mesh].firstIndex, ranges_[instance.mesh].firstVertex,
                           instance.tint, instance.mesh};
        entry.instanceCustomIndex            = number & 0xFFFFFFU;
        entry.mask                           = 0xFF;
        entry.accelerationStructureReference = meshes_[instance.mesh].address;
        data.push_back(entry);
        places.push_back(place);
    }
    // Written before the commands that read them are submitted, which makes them visible.
    std::memcpy(instanceData_.at(frame).mapped, data.data(), data.size() * sizeof(data[0]));
    std::memcpy(places_.at(frame).mapped, places.data(), places.size() * sizeof(places[0]));

    if (stale)
    {
        return;
    }

    instanceGeometry_.geometry.instances.data.deviceAddress = instanceData_.at(frame).address;
    const VkDeviceSize                          step        = gpu_->scratchAlignment();
    VkAccelerationStructureBuildGeometryInfoKHR build       = topBuild();
    build.mode                      = afresh ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR
                                             : VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
    build.srcAccelerationStructure  = afresh ? VK_NULL_HANDLE : top_.handle;
    build.dstAccelerationStructure  = top_.handle;
    build.scratchData.deviceAddress = (topScratch_.address + step - 1) / step * step;
    const VkAccelerationStructureBuildRangeInfoKHR  count{.primitiveCount = instanceCount_};
    const VkAccelerationStructureBuildRangeInfoKHR* counts = &count;

    // The last frame's rays have to be done with the structure before it changes under them, and
    // its build done with the scratch memory; then this frame's rays wait for the build.
    barrier(commands, kBuilds | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, kWriteStructure, kBuilds,
            kReadStructure | kWriteStructure);
    gpu_->buildAccelerationStructures(commands, 1, &build, &counts);
    barrier(commands, kBuilds, kWriteStructure, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            kReadStructure);
}

}  // namespace hardware_rays
