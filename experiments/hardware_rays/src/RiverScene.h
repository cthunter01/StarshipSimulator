#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/scenario/scenario.h"

// The habitat's own geometry, taken out of the core library for the ray tracing test: the graded
// ground, the railway with its viaduct, the towns' walls and roofs, and the trains, which move.
// Trees, reeds, grass and people are left out.
namespace hardware_rays
{

/// Surfaces of the test's own, after transit_material's: must match shaders/paint.glsl.
inline constexpr std::uint32_t kGroundMaterial = 100;
inline constexpr std::uint32_t kHouseMaterial  = 101;

/// A mesh and the point its vertices are measured from.
struct SceneMesh
{
    std::string                name;
    StarshipSimulator::Vec3d   origin{0.0};
    StarshipSimulator::CpuMesh mesh;
};

/// A mesh standing somewhere: how it is turned and where, in the habitat frame.
struct SceneInstance
{
    std::uint32_t            mesh = 0;
    StarshipSimulator::Mat3d turn{1.0};
    StarshipSimulator::Vec3d position{0.0};
    std::uint32_t            tint = 0;  // as GpuTransit's: a car's lamps and its number
};

/// Where to look from: a bookmark's numbers (scenario.h).
struct SceneView
{
    double alongM     = 0.0;
    double acrossM    = 0.0;
    double aboveM     = 1.7;
    double headingDeg = 0.0;
    double pitchDeg   = 0.0;
    double fovDeg     = 50.0;
    double visitS     = 0.0;
};

class RiverScene
{
public:
    /// Generates the habitat as the simulator does, and meshes what lies round `centre` finely and
    /// the rest of the ground coarsely.
    RiverScene(const StarshipSimulator::Scenario& scenario, const SceneView& centre);

    [[nodiscard]] const std::vector<SceneMesh>& meshes() const { return meshes_; }

    /// Everything there is at a moment, always as many and in the same order: what stands still,
    /// and then the trains' cars and their bogies.
    [[nodiscard]] std::vector<SceneInstance> instancesAt(double seconds) const;

    [[nodiscard]] StarshipSimulator::Camera               cameraAt(const SceneView& view) const;
    [[nodiscard]] StarshipSimulator::gpu::HabitatUniforms habitatUniforms(double localHour) const;
    /// How far the lake's surface is from the axis: it is a cylinder.
    [[nodiscard]] double waterRadiusM() const;
    /// The point the fine part of the ground lies round.
    [[nodiscard]] StarshipSimulator::Vec3d centre() const { return centre_; }

private:
    [[nodiscard]] StarshipSimulator::CpuMesh groundMesh(bool fine) const;
    void                                     addRailway();
    void addTowns(const StarshipSimulator::Settlements& settlements);

    StarshipSimulator::Scenario                               scenario_;
    std::shared_ptr<const StarshipSimulator::HabitatGeometry> geometry_;
    StarshipSimulator::TerrainGrid                            grid_;
    std::vector<StarshipSimulator::TramLine>                  lines_;
    StarshipSimulator::Vec3d                                  centre_{0.0};
    double                                                    centreColumn_ = 0.0;
    std::vector<SceneMesh>                                    meshes_;
    std::uint32_t                                             standing_   = 0;  // meshes that stay
    std::uint32_t                                             drivingCar_ = 0;
    std::uint32_t                                             coach_      = 0;
    std::uint32_t                                             bogie_      = 0;
};

}  // namespace hardware_rays
