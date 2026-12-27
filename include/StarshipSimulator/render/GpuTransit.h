#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/Frustum.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/track_details.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/quality_level.h"
#include "StarshipSimulator/render/DynamicBuffer.h"
#include "StarshipSimulator/render/GpuHandle.h"

namespace StarshipSimulator
{

/// One track chunk or tram as the GPU draws it (32 bytes); must match shaders/transit.vert.
struct TransitInstance
{
    Vec3f position{0.0F};  // relative to the camera
    // A car: its livery, lamps and number; wires: how far they show (m); track:
    // TrackChunk::repeats; a sleeper: its number, above the lowest eight bits. In those, for the
    // loose stones and the fastenings round it: how far they show (m).
    std::uint32_t tint = 0;
    Vec4f         rotation{0.0F, 0.0F, 0.0F, 1.0F};  // quaternion (x, y, z, w)
};
static_assert(sizeof(TransitInstance) == 32);

/// A car of a train near the camera, for the track under it to stand in its shade (32 bytes); must
/// match shaders/transit.frag. The first entry of the list holds their number in `count`.
struct TransitShade
{
    Vec3f position{0.0F};  // on the rail head under its middle, relative to the camera
    float count = 0.0F;
    Vec3f forward{0.0F};
    float halfLengthM = 0.0F;
};
static_assert(sizeof(TransitShade) == 32);

/// One instanced draw: a stretch of track, or all the trams.
struct TransitDraw
{
    std::uint32_t firstInstance = 0;
    std::uint32_t instanceCount = 0;
    std::uint32_t firstIndex    = 0;
    std::uint32_t indexCount    = 0;
    std::int32_t  vertexOffset  = 0;
};

/// The tramway: the track's chunks and the meshes of the cars that run on it, uploaded once, with
/// the chunks in view and the trams on the line picked out fresh every frame. A drawn railway's
/// track comes at several levels of detail, its wires apart from the rest, and its trains in
/// several meshes to a car.
class GpuTransit
{
public:
    GpuTransit(SDL_GPUDevice* device, const std::vector<TrackChunk>& track);

    /// Picks the track in view and places the trams; call in a copy pass before drawing. `quality`:
    /// how far off its small parts still show (trackReach).
    void prepare(SDL_GPUCopyPass* copy, const Vec3d& camera, const Frustum& frustum,
                 std::span<const Tram> trams, double range, QualityLevel quality);

    /// What is in view and solid.
    [[nodiscard]] std::span<const TransitDraw> draws() const { return draws_; }
    /// What can throw a shadow near the camera, in view or not.
    [[nodiscard]] std::span<const TransitDraw> shadowDraws() const { return shadowDraws_; }
    /// The overhead wires in view, to blend over everything behind them.
    [[nodiscard]] std::span<const TransitDraw> wireDraws() const { return wireDraws_; }
    [[nodiscard]] SDL_GPUBuffer*               vertices() const { return vertices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*               indices() const { return indices_.get(); }
    [[nodiscard]] SDL_GPUBuffer*               instances() const { return instances_.get(); }
    /// Of cars near the camera (TransitShade), for the fragment shader.
    [[nodiscard]] SDL_GPUBuffer* shades() const { return shades_.get(); }
    /// The crushed stone's relief; a single pixel where no railway is drawn.
    [[nodiscard]] SDL_GPUTexture* stones() const { return stones_.get(); }
    [[nodiscard]] SDL_GPUSampler* stoneSampler() const { return stoneSampler_.get(); }
    [[nodiscard]] std::size_t     chunkCount() const { return chunks_.size(); }

private:
    struct Chunk
    {
        Vec3d         origin{0.0};
        Vec3d         centre{0.0};  // of its bounding sphere, in the habitat frame
        double        radius       = 0.0;
        double        nearM        = 0.0;
        double        farM         = 0.0;
        bool          wires        = false;
        bool          scatter      = false;
        std::uint32_t firstIndex   = 0;
        std::uint32_t indexCount   = 0;
        std::int32_t  vertexOffset = 0;
        std::uint32_t repeats      = 0;  // TrackChunk::repeats

        std::vector<TrackSpot> sleepers;  // relative to the origin
    };

    struct NearSleeper
    {
        TransitInstance instance;
        double          distance = 0.0;
        std::uint32_t   lies     = 0;  // as TrackSpot::lies
        bool            inView   = false;
    };

    /// Adds one draw of a mesh for `count` instances already staged from `first` on.
    static void draw(std::vector<TransitDraw>& into, const Chunk& mesh, std::uint32_t first,
                     std::uint32_t count = 1);
    void        addTrack(const Vec3d& camera, const Frustum& frustum, double range);
    /// The cars of one kind that all look alike: one instanced draw of their mesh.
    void addCars(CarKind kind, const Chunk& mesh, std::span<const Tram> trams, const Vec3d& camera,
                 double range);
    void findNearSleepers(const Vec3d& camera, const Frustum& frustum, double range);
    /// The sleepers of the chunks near the camera, with the loose stones and the fastenings round
    /// the nearest.
    void addSleepers(const Vec3d& camera, const Frustum& frustum, double range);
    void addTrainCar(const Tram& car, const Vec3d& camera, const Frustum& frustum);
    /// Its doors, shut or on their way: `first` is the car's own instance.
    void addDoors(const Tram& car, const TransitInstance& body, std::uint32_t first, bool inView,
                  bool shades);

    TrackReach         reach_;  // this frame's
    GpuBuffer          vertices_;
    GpuBuffer          indices_;
    std::vector<Chunk> chunks_;
    Chunk              tram_;
    Chunk              lift_;
    Chunk              drivingCar_;
    Chunk              coach_;
    Chunk              bogie_;
    Chunk              farBogie_;
    Chunk              farCar_;
    Chunk              insideDriving_;
    Chunk              insideCoach_;
    // The leaves of the doors, of a coach and of a driving car: all of them shut, and those that
    // slide together (left side: back, forward; right side: back, forward).
    std::array<Chunk, 2>                doorsShut_;
    std::array<std::array<Chunk, 4>, 2> doorLeaves_;
    Chunk                               sleeper_;
    Chunk                               farSleeper_;
    Chunk                               fastenings_;
    Chunk                               railJoint_;
    std::vector<Chunk>                  cribStones_;
    std::vector<Chunk>                  shoulderStones_;
    GpuTexture                          stones_;
    GpuSampler                          stoneSampler_;
    DynamicBuffer                       instances_;
    DynamicBuffer                       shades_;
    std::vector<TransitShade>           nearCars_;
    std::vector<NearSleeper>            nearSleepers_;
    std::vector<TransitInstance>        staging_;
    std::vector<TransitDraw>            draws_;
    std::vector<TransitDraw>            shadowDraws_;
    std::vector<TransitDraw>            wireDraws_;
};

}  // namespace StarshipSimulator
