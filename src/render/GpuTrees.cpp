#include "StarshipSimulator/render/GpuTrees.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <iterator>
#include <numeric>
#include <span>
#include <stdexcept>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/leaf_atlas.h"
#include "StarshipSimulator/core/procgen/tree_kit.h"
#include "StarshipSimulator/core/procgen/tree_models.h"
#include "StarshipSimulator/core/procgen/trees.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/upload.h"

namespace StarshipSimulator
{

namespace
{

static_assert(kTreeSpeciesCount == gpu::TreeUniforms::kSpecies);

/// The near side of each ring of distances; the trees in a ring are drawn with the detail its near
/// side needs.
constexpr std::array<double, 6> kRingFromM{0.0, 45.0, 70.0, 110.0, 175.0, 270.0};
/// How far past the share a part has before it is gone (treePartKept in shaders/include/tree.glsl).
constexpr double kShareMargin = 1.35;
/// Lines per radian of the lens and picture that distances are measured by.
constexpr double kReferenceLines = 1158.0;
/// The shadow map shows a tree as if it stood this much farther off.
constexpr double kShadowCoarser = 1.5;
/// The most near trees at once, in view and casting shadows.
constexpr std::uint32_t kMaxNearTrees = 60000;
/// The tallest tree with its crown, for culling (m).
constexpr double kReachM = 36.0;

double distanceToBox(const Vec3d& p, const Vec3d& boxMin, const Vec3d& boxMax)
{
    return glm::length(glm::max(glm::max(boxMin - p, p - boxMax), Vec3d(0.0)));
}

double farthestInBox(const Vec3d& p, const Vec3d& boxMin, const Vec3d& boxMax)
{
    return glm::length(glm::max(glm::abs(boxMin - p), glm::abs(boxMax - p)));
}

std::size_t ringAt(double seenM)
{
    std::size_t ring = kRingFromM.size() - 1;
    while (ring > 0 && seenM < kRingFromM.at(ring))
    {
        --ring;
    }
    return ring;
}

std::uint32_t treesIn(const TreeTile& tile)
{
    return std::accumulate(tile.counts.begin(), tile.counts.end(), 0U);
}

std::size_t modelOf(const TreeInstance& tree)
{
    return (((tree.packed >> 20U) & 0xFU) * kTreeVariants) + treeVariant(tree.packed);
}

/// How far a model gets from the middle of its height, in heights, spread as wide as trees grow and
/// leaning in the wind: the middles of its cards and boughs, and the most they add to that.
Vec2d reachOf(const TreeModel& model)
{
    constexpr double kWind = 0.04;
    const Vec3d      widest(1.15, 1.0, 1.15);
    Vec2d            most(0.0);
    for (const TreeVertex& vertex : model.vertices)
    {
        const Vec3d anchor(vertex.anchor);
        const Vec3d out = Vec3d(vertex.position) - anchor;
        most.x          = std::max(most.x, glm::length((widest * anchor) - Vec3d(0.0, 0.5, 0.0)));
        most.y          = std::max(most.y, glm::length(widest * out));
    }
    return {most.x + kWind, most.y};
}

/// How much the cards left at a distance have grown (treeCardGrowth in shaders/include/tree.glsl).
double cardGrowth(double seenM)
{
    return std::pow(std::min(1.12 * treeCardShare(seenM), 1.0), -0.46);
}

/// Adds a tile's first `count` trees to runs of the canopy: neighbours follow one another in the
/// buffer and are drawn together.
void addTile(const TreeTile& tile, std::uint32_t count, std::vector<CanopyDraw>& draws)
{
    if (!draws.empty() && draws.back().firstInstance + draws.back().instanceCount == tile.first)
    {
        draws.back().instanceCount += count;
        return;
    }
    draws.push_back({.firstInstance = tile.first, .instanceCount = count});
}

std::uint32_t wholeTriangles(double share, std::uint32_t indices, std::uint32_t perPart)
{
    const std::uint32_t parts = indices / perPart;
    const auto          drawn = static_cast<std::uint32_t>(std::ceil(std::min(share, 1.0) * parts));
    return std::min(drawn, parts) * perPart;
}

GpuSampler createLeafSampler(SDL_GPUDevice* device, std::size_t mips)
{
    const SDL_GPUSamplerCreateInfo info{
        .min_filter        = SDL_GPU_FILTER_LINEAR,
        .mag_filter        = SDL_GPU_FILTER_LINEAR,
        .mipmap_mode       = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
        .address_mode_u    = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v    = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w    = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .max_anisotropy    = 4.0F,
        .max_lod           = static_cast<float>(mips - 1),
        .enable_anisotropy = true,
    };
    GpuSampler sampler(device, SDL_CreateGPUSampler(device, &info));
    if (!sampler.valid())
    {
        throw std::runtime_error(std::format("Cannot create a sampler: {}", SDL_GetError()));
    }
    return sampler;
}

/// Uploads the atlas with the mips it was made with (texture.h would make its own, and the leaves
/// would thin out with distance).
GpuTexture uploadLeaves(SDL_GPUDevice* device, const LeafAtlas& atlas)
{
    std::size_t bytes = 0;
    for (const std::vector<std::uint8_t>& mip : atlas.mips)
    {
        bytes += mip.size();
    }
    const SDL_GPUTextureCreateInfo info{
        .type                 = SDL_GPU_TEXTURETYPE_2D,
        .format               = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage                = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width                = atlas.size,
        .height               = atlas.size,
        .layer_count_or_depth = 1,
        .num_levels           = static_cast<Uint32>(atlas.mips.size()),
        .sample_count         = SDL_GPU_SAMPLECOUNT_1,
    };
    const SDL_GPUTransferBufferCreateInfo transferInfo{.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                       .size  = static_cast<Uint32>(bytes),
                                                       .props = 0};
    GpuTexture                            texture(device, SDL_CreateGPUTexture(device, &info));
    const GpuTransferBuffer transfer(device, SDL_CreateGPUTransferBuffer(device, &transferInfo));
    void*                   mapped = texture.valid() && transfer.valid()
                                         ? SDL_MapGPUTransferBuffer(device, transfer.get(), false)
                                         : nullptr;
    SDL_GPUCommandBuffer*   commands =
        mapped != nullptr ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
    if (commands == nullptr)
    {
        throw std::runtime_error(std::format("Cannot create the leaf atlas: {}", SDL_GetError()));
    }
    const std::span<std::byte> memory(static_cast<std::byte*>(mapped), bytes);
    SDL_GPUCopyPass*           copy   = SDL_BeginGPUCopyPass(commands);
    std::size_t                offset = 0;
    for (std::size_t level = 0; level < atlas.mips.size(); ++level)
    {
        const std::vector<std::uint8_t>& mip  = atlas.mips[level];
        const std::uint32_t              side = atlas.size >> level;
        std::memcpy(memory.subspan(offset).data(), mip.data(), mip.size());
        const SDL_GPUTextureTransferInfo source{.transfer_buffer = transfer.get(),
                                                .offset          = static_cast<Uint32>(offset),
                                                .pixels_per_row  = side,
                                                .rows_per_layer  = side};
        const SDL_GPUTextureRegion       destination{.texture   = texture.get(),
                                                     .mip_level = static_cast<Uint32>(level),
                                                     .w         = side,
                                                     .h         = side,
                                                     .d         = 1};
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
        offset += mip.size();
    }
    SDL_EndGPUCopyPass(copy);
    SDL_UnmapGPUTransferBuffer(device, transfer.get());
    if (!SDL_SubmitGPUCommandBuffer(commands))
    {
        throw std::runtime_error(std::format("Cannot submit an upload: {}", SDL_GetError()));
    }
    return texture;
}

}  // namespace

GpuTrees::GpuTrees(SDL_GPUDevice* device, const TreeLayer& layer) : layer_(layer)
{
    uploadModels(device);
    uploadCanopy(device);
    instances_ = DynamicBuffer(device, SDL_GPU_BUFFERUSAGE_VERTEX,
                               kMaxNearTrees * static_cast<std::uint32_t>(sizeof(TreeInstance)));
    memoryBytes_ += instances_.capacity();
}

void GpuTrees::uploadModels(SDL_GPUDevice* device)
{
    const TreeKit&             kit = treeKit();
    std::vector<TreeVertex>    vertices;
    std::vector<std::uint32_t> indices;
    for (std::size_t species = 0; species < kTreeSpeciesCount; ++species)
    {
        for (std::size_t variant = 0; variant < kTreeVariants; ++variant)
        {
            const TreeModel& model = kit.models.at(species).at(variant);
            ModelRange&      range = models_.at((species * kTreeVariants) + variant);
            range.vertexStart      = static_cast<std::int32_t>(vertices.size());
            range.firstWood        = static_cast<std::uint32_t>(indices.size());
            range.woodCount        = static_cast<std::uint32_t>(model.wood.size());
            range.stemCount        = static_cast<std::uint32_t>(model.stem);
            range.firstLeaf        = range.firstWood + range.woodCount;
            range.leafCount        = static_cast<std::uint32_t>(model.leaves.size());
            range.reach            = reachOf(model);
            vertices.insert(vertices.end(), model.vertices.begin(), model.vertices.end());
            indices.insert(indices.end(), model.wood.begin(), model.wood.end());
            indices.insert(indices.end(), model.leaves.begin(), model.leaves.end());
            crowns_.at(species) += Vec4f(Vec4d(model.crown.middle, model.crown.halfHeight,
                                               model.crown.radius, model.crown.taper) /
                                         static_cast<double>(kTreeVariants));
        }
    }
    vertices_ = createBufferWithData(device, SDL_GPU_BUFFERUSAGE_VERTEX,
                                     std::as_bytes(std::span(vertices)));
    indices_ =
        createBufferWithData(device, SDL_GPU_BUFFERUSAGE_INDEX, std::as_bytes(std::span(indices)));
    leaves_      = uploadLeaves(device, kit.leaves);
    leafSampler_ = createLeafSampler(device, kit.leaves.mips.size());
    memoryBytes_ +=
        (vertices.size() * sizeof(TreeVertex)) + (indices.size() * sizeof(std::uint32_t));
    for (const std::vector<std::uint8_t>& mip : kit.leaves.mips)
    {
        memoryBytes_ += mip.size();
    }
}

void GpuTrees::uploadCanopy(SDL_GPUDevice* device)
{
    if (layer_.instances.empty())
    {
        return;
    }
    // At these distances single precision in the habitat's own frame is plenty.
    std::vector<TreeInstance> placed = layer_.instances;
    for (const TreeTile& tile : layer_.tiles)
    {
        const auto trees = std::span(placed).subspan(tile.first, treesIn(tile));
        for (TreeInstance& tree : trees)
        {
            tree.position = Vec3f(tile.origin + Vec3d(tree.position));
        }
        // The first to be left out with distance come last, so that they need not be drawn at all.
        std::ranges::stable_sort(trees, {},
                                 [](const TreeInstance& t) { return treeRank(t.packed); });
    }
    ranks_.reserve(placed.size());
    for (const TreeInstance& tree : placed)
    {
        ranks_.push_back(treeRank(tree.packed));
    }
    canopyInstances_ =
        createBufferWithData(device, SDL_GPU_BUFFERUSAGE_VERTEX, std::as_bytes(std::span(placed)));
    memoryBytes_ += placed.size() * sizeof(TreeInstance);
}

/// How many of a tile's trees are left at a distance (seen metres).
std::uint32_t GpuTrees::keptIn(const TreeTile& tile, double seenM) const
{
    const auto ranks = std::span(ranks_).subspan(tile.first, treesIn(tile));
    const auto last =
        std::ranges::lower_bound(ranks, static_cast<float>(treesKept(seenM, kAllTreesToM)));
    return static_cast<std::uint32_t>(last - ranks.begin());
}

void GpuTrees::prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                       double linesPerRadian)
{
    seenPerM_ = kReferenceLines / std::max(linesPerRadian, 1.0);
    for (Models& ring : inView_)
    {
        for (std::vector<TreeInstance>& trees : ring)
        {
            trees.clear();
        }
    }
    upload_.clear();
    near_.clear();
    casters_.clear();
    castingTiles_.clear();
    canopy_.clear();
    const double nearEnd = kCanopyFromM / seenPerM_;
    const double farFrom = (kCanopyFromM - kCanopyBlendM) / seenPerM_;
    for (const TreeTile& tile : layer_.tiles)
    {
        const Vec3d  boxMin  = tile.origin + Vec3d(tile.boundsMin);
        const Vec3d  boxMax  = tile.origin + Vec3d(tile.boundsMax);
        const double nearest = distanceToBox(camera, boxMin, boxMax);
        if (nearest < kModelShadowsM)
        {
            gatherCasters(tile, camera);
        }
        if (!frustum.intersects(boxMin - camera, boxMax - camera))
        {
            continue;
        }
        if (farthestInBox(camera, boxMin, boxMax) > farFrom)
        {
            addTile(tile, keptIn(tile, nearest * seenPerM_), canopy_);
        }
        if (nearest > nearEnd)
        {
            continue;
        }
        const Vec3d origin = tile.origin - camera;
        for (const TreeInstance& tree :
             std::span(layer_.instances).subspan(tile.first, treesIn(tile)))
        {
            const Vec3d  foot     = origin + Vec3d(tree.position);
            const double distance = glm::length(foot);
            if (distance < nearEnd &&
                frustum.intersects(foot - Vec3d(kReachM), foot + Vec3d(kReachM)))
            {
                inView_.at(ringAt(distance * seenPerM_))
                    .at(modelOf(tree))
                    .push_back({.position = Vec3f(foot), .packed = tree.packed});
            }
        }
    }
    for (std::size_t r = 0; r < inView_.size(); ++r)
    {
        addDraws(inView_.at(r), kRingFromM.at(r), near_);
    }
    instances_.upload(copy, std::as_bytes(std::span(upload_)));
}

void GpuTrees::gatherCasters(const TreeTile& tile, const Vec3d& camera)
{
    for (std::vector<TreeInstance>& trees : casting_)
    {
        trees.clear();
    }
    const Vec3d origin  = tile.origin - camera;
    double      nearest = kModelShadowsM;
    for (const TreeInstance& tree : std::span(layer_.instances).subspan(tile.first, treesIn(tile)))
    {
        const Vec3d  foot     = origin + Vec3d(tree.position);
        const double distance = glm::length(foot);
        if (distance < kModelShadowsM)
        {
            nearest = std::min(nearest, distance);
            casting_.at(modelOf(tree)).push_back({.position = Vec3f(foot), .packed = tree.packed});
        }
    }
    CastingTile gathered{.boundsMin = origin + Vec3d(tile.boundsMin),
                         .boundsMax = origin + Vec3d(tile.boundsMax),
                         .firstDraw = casters_.size()};
    addDraws(casting_, nearest * kShadowCoarser, casters_);
    gathered.endDraw = casters_.size();
    for (TreeDraw& draw : std::span(casters_).subspan(gathered.firstDraw))
    {
        const auto planted  = std::span(upload_).subspan(draw.firstInstance, draw.instanceCount);
        float      farthest = 0.0F;
        for (const TreeInstance& tree : planted)
        {
            farthest = std::max(farthest, glm::dot(tree.position, tree.position));
        }
        const Vec2d& reach = models_.at(modelOf(planted.front())).reach;
        draw.reach         = reach.x + (cardGrowth(std::sqrt(farthest) * kShadowCoarser) * reach.y);
    }
    if (gathered.endDraw > gathered.firstDraw)
    {
        castingTiles_.push_back(gathered);
    }
}

void GpuTrees::addDraws(const Models& trees, double seenM, std::vector<TreeDraw>& draws)
{
    std::array<TreeDraw, kModels> leaves;
    std::size_t                   kinds = 0;
    for (std::size_t m = 0; m < kModels; ++m)
    {
        const std::vector<TreeInstance>& planted = trees.at(m);
        if (planted.empty() || upload_.size() + planted.size() > kMaxNearTrees)
        {
            continue;
        }
        const ModelRange& range = models_.at(m);
        TreeDraw          draw{
            .firstInstance = static_cast<std::uint32_t>(upload_.size()),
            .instanceCount = static_cast<std::uint32_t>(planted.size()),
            .firstIndex    = range.firstWood,
            .indexCount =
                std::max(range.stemCount,
                         wholeTriangles(kShareMargin * treeWoodShare(seenM), range.woodCount, 3)),
            .vertexOffset = range.vertexStart,
        };
        draws.push_back(draw);
        draw.leaves     = true;
        draw.firstIndex = range.firstLeaf;
        draw.indexCount = wholeTriangles(kShareMargin * treeCardShare(seenM), range.leafCount, 6);
        leaves.at(kinds++) = draw;
        upload_.insert(upload_.end(), planted.begin(), planted.end());
    }
    draws.insert(draws.end(), leaves.begin(),
                 std::next(leaves.begin(), static_cast<std::ptrdiff_t>(kinds)));
}

/// Adds the runs of a draw's trees whose shadows may fall in the light's view. A tile is far wider
/// than the maps used close by.
void GpuTrees::addCasting(const TreeDraw& draw, const Vec3d& camera, const Frustum& light,
                          std::vector<TreeDraw>& draws) const
{
    const auto    trees = std::span(upload_).subspan(draw.firstInstance, draw.instanceCount);
    std::uint32_t run   = 0;  // how many in a row, up to this one
    for (std::uint32_t i = 0; i <= draw.instanceCount; ++i)
    {
        bool casts = false;
        if (i < draw.instanceCount)
        {
            const Vec3d  foot(trees[i].position);
            const double height = static_cast<double>(trees[i].packed & 0xFFFU) * 0.1;
            const Vec3d  middle = foot + (0.5 * height * HabitatGeometry::localUp(camera + foot));
            const Vec3d  half(draw.reach * height);
            casts = light.intersects(middle - half, middle + half);
        }
        if (casts)
        {
            ++run;
        }
        else if (run > 0)
        {
            TreeDraw part      = draw;
            part.firstInstance = draw.firstInstance + i - run;
            part.instanceCount = run;
            draws.push_back(part);
            run = 0;
        }
    }
}

TreeCasters GpuTrees::selectCasters(const Vec3d& camera, const Frustum& light,
                                    double detailEnd) const
{
    TreeCasters casters;
    casters.canopyFromM = detailEnd > 0.0 ? kModelShadowsM : 0.0;
    if (detailEnd > 0.0)
    {
        for (const CastingTile& tile : castingTiles_)
        {
            if (light.intersects(tile.boundsMin, tile.boundsMax))
            {
                for (const TreeDraw& draw :
                     std::span(casters_).subspan(tile.firstDraw, tile.endDraw - tile.firstDraw))
                {
                    addCasting(draw, camera, light, casters.models);
                }
            }
        }
    }
    for (const TreeTile& tile : layer_.tiles)
    {
        const Vec3d boxMin = tile.origin + Vec3d(tile.boundsMin);
        const Vec3d boxMax = tile.origin + Vec3d(tile.boundsMax);
        if (light.intersects(boxMin - camera, boxMax - camera) &&
            farthestInBox(camera, boxMin, boxMax) > casters.canopyFromM)
        {
            addTile(tile, treesIn(tile), casters.canopy);
        }
    }
    return casters;
}

gpu::TreeUniforms GpuTrees::uniforms(int samples) const
{
    gpu::TreeUniforms uniforms;
    uniforms.view   = Vec4f(Vec4d(seenPerM_, samples, 1.0, 0.0));
    uniforms.canopy = Vec4f(Vec4d(kCanopyFromM, kCanopyBlendM, 0.0, kAllTreesToM));
    uniforms.crowns = crowns_;
    return uniforms;
}

gpu::TreeUniforms GpuTrees::shadowUniforms(const TreeCasters& casters) const
{
    gpu::TreeUniforms uniforms = this->uniforms(1);
    // Shadows are cast for all round, whatever lens the camera has.
    uniforms.view     = Vec4f(Vec4d(1.0, 1.0, 1.0, 1.0));
    uniforms.canopy.z = static_cast<float>(casters.canopyFromM);
    return uniforms;
}

}  // namespace StarshipSimulator
