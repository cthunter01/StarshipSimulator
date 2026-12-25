#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/tree_models.h"
#include "StarshipSimulator/core/procgen/trees.h"
#include "StarshipSimulator/render/DynamicBuffer.h"
#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

/// One instanced draw of trees: the front part of one model's boughs or leaves, for every tree of
/// that model in one ring of distances.
struct TreeDraw
{
    std::uint32_t firstInstance = 0;
    std::uint32_t instanceCount = 0;
    std::uint32_t firstIndex    = 0;
    std::uint32_t indexCount    = 0;
    std::int32_t  vertexOffset  = 0;
    bool          leaves        = false;
    // Of those that cast shadows: how far any part of its trees gets from the middle of their
    // height, in heights.
    double reach = 0.0;
};

/// A run of distant trees (GpuTrees::canopy), each a single square.
struct CanopyDraw
{
    std::uint32_t firstInstance = 0;
    std::uint32_t instanceCount = 0;
};

/// What casts shadows in one shadow map: near trees as their models, those farther off than
/// `canopyFromM` (true metres from the camera) as squares facing the light.
struct TreeCasters
{
    std::vector<TreeDraw>   models;
    std::vector<CanopyDraw> canopy;
    double                  canopyFromM = 0.0;
};

/// All the habitat's trees on the GPU. Those near enough to have branches are picked out one by one
/// every frame, each with as much of its model as its distance needs; beyond, every tree is one
/// square of the canopy, drawn from a buffer that never changes.
///
/// Distances here are as seen through a 50 degree lens on a 1080-line picture, so a longer lens or
/// a bigger picture gets the detail it can show.
class GpuTrees
{
public:
    static constexpr double kCanopyFromM   = 380.0;   // the canopy has taken over
    static constexpr double kCanopyBlendM  = 90.0;    // over this distance
    static constexpr double kAllTreesToM   = 3200.0;  // farther off, fewer stand for all of them
    static constexpr double kModelShadowsM = 320.0;   // farther off, squares cast (true metres)

    GpuTrees(SDL_GPUDevice* device, const TreeLayer& layer);

    /// Picks out the near trees for a camera (habitat frame) and its camera-relative frustum, and
    /// uploads them; call in a copy pass before the passes that draw them. `linesPerRadian` is the
    /// picture's height over twice the tangent of half its field of view.
    void prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                 double linesPerRadian);

    /// This frame's near trees, nearest ring first, boughs before leaves.
    [[nodiscard]] std::span<const TreeDraw> near() const { return near_; }
    /// This frame's distant trees.
    [[nodiscard]] std::span<const CanopyDraw> canopy() const { return canopy_; }
    /// Every tree a light sees in one of its shadow maps, in the camera's view or not: `light` is
    /// that map's camera-relative frustum, and the camera is the one prepare() was given. With
    /// `detailEnd` 0 none are models, for a map that is kept while the camera moves on.
    [[nodiscard]] TreeCasters selectCasters(const Vec3d& camera, const Frustum& light,
                                            double detailEnd) const;
    /// The shaders' settings for a picture with this many samples to a pixel.
    [[nodiscard]] gpu::TreeUniforms uniforms(int samples) const;
    /// And for a shadow map with these casters.
    [[nodiscard]] gpu::TreeUniforms shadowUniforms(const TreeCasters& casters) const;

    [[nodiscard]] SDL_GPUBuffer*  vertices() const { return vertices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*  indices() const { return indices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*  instances() const { return instances_.get(); }
    [[nodiscard]] SDL_GPUBuffer*  canopyInstances() const { return canopyInstances_.get(); }
    [[nodiscard]] SDL_GPUTexture* leaves() const { return leaves_.get(); }
    [[nodiscard]] SDL_GPUSampler* leafSampler() const { return leafSampler_.get(); }
    [[nodiscard]] std::size_t     treeCount() const { return layer_.instances.size(); }
    /// GPU memory used by the trees, in bytes (approximate).
    [[nodiscard]] std::size_t memoryBytes() const { return memoryBytes_; }

private:
    struct ModelRange
    {
        std::uint32_t firstWood   = 0;
        std::uint32_t woodCount   = 0;
        std::uint32_t stemCount   = 0;  // of the wood: always drawn
        std::uint32_t firstLeaf   = 0;
        std::uint32_t leafCount   = 0;
        std::int32_t  vertexStart = 0;
        Vec2d         reach{0.0};  // reachOf the model
    };
    static constexpr std::size_t kModels = kTreeSpeciesCount * kTreeVariants;
    static constexpr std::size_t kRings  = 6;
    using Models                         = std::array<std::vector<TreeInstance>, kModels>;
    using Rings                          = std::array<Models, kRings>;
    /// The near trees of one tile, whichever way the camera looks: what may cast shadows.
    struct CastingTile
    {
        Vec3d       boundsMin{0.0};  // relative to the camera
        Vec3d       boundsMax{0.0};
        std::size_t firstDraw = 0;  // in casters_
        std::size_t endDraw   = 0;
    };

    void                        uploadModels(SDL_GPUDevice* device);
    void                        uploadCanopy(SDL_GPUDevice* device);
    [[nodiscard]] std::uint32_t keptIn(const TreeTile& tile, double seenM) const;
    /// Adds the draws for some trees no nearer than `seenM` to `draws`, boughs first, and their
    /// instances to upload_.
    void addDraws(const Models& trees, double seenM, std::vector<TreeDraw>& draws);
    /// Gathers a tile's trees near enough to cast shadows with their models.
    void gatherCasters(const TreeTile& tile, const Vec3d& camera);
    void addCasting(const TreeDraw& draw, const Vec3d& camera, const Frustum& light,
                    std::vector<TreeDraw>& draws) const;

    TreeLayer                            layer_;
    std::array<ModelRange, kModels>      models_{};
    std::array<Vec4f, kTreeSpeciesCount> crowns_{};
    GpuBuffer                            vertices_;
    GpuBuffer                            indices_;
    GpuBuffer                            canopyInstances_;
    GpuTexture                           leaves_;
    GpuSampler                           leafSampler_;
    DynamicBuffer                        instances_;
    std::size_t                          memoryBytes_ = 0;
    double                               seenPerM_    = 1.0;
    Rings                                inView_;
    Models                               casting_;
    std::vector<TreeInstance>            upload_;
    std::vector<TreeDraw>                near_;
    std::vector<TreeDraw>                casters_;
    std::vector<CastingTile>             castingTiles_;
    std::vector<CanopyDraw>              canopy_;
    std::vector<float>                   ranks_;  // of the canopy's trees, ascending in a tile
};

}  // namespace StarshipSimulator
