#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"

namespace StarshipSimulator
{

/// Writes flat faces into a mesh for the drawn worlds' towns: points in some local frame, placed
/// into the mesh's frame by `place`. Each face is wound to be seen from the side a hint points to.
class TownMeshWriter
{
public:
    TownMeshWriter(CpuMesh& mesh, std::function<Vec3d(const Vec3d&)> place)
      : mesh_(&mesh), place_(std::move(place))
    {
    }

    /// A flat convex polygon of up to eight corners; repeated corners do no harm.
    void polygon(std::span<const Vec3d> points, std::span<const Vec2d> uvs, std::uint32_t material,
                 const Vec3d& facing);

    void quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d,
              const std::array<Vec2d, 4>& uvs, std::uint32_t material, const Vec3d& facing);
    /// A quad whose uv is metres: along a-b, and along a-d.
    void quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d,
              std::uint32_t material, const Vec3d& facing);
    void triangle(const Vec3d& a, const Vec3d& b, const Vec3d& c, std::uint32_t material,
                  const Vec3d& facing);

    /// Which faces of a box to leave out, a sum of these: they cannot be seen.
    static constexpr unsigned kNoBottom = 1;
    static constexpr unsigned kNoTop    = 2;
    static constexpr unsigned kNoEnds   = 4;  // at -x and +x

    /// A box with its edges along the local axes, uv in metres (planks run along its longest side
    /// when `material` has them).
    void box(const Vec3d& centre, const Vec3d& half, std::uint32_t material,
             unsigned without = kNoBottom);

    /// A square bar from a to b, `half` thick each way, its sides as upright as they can be.
    void bar(const Vec3d& a, const Vec3d& b, double halfWide, double halfHigh,
             std::uint32_t material, const Vec3d& up, bool ends = false);

    /// A shape turned about the local y axis through `base`: (radius, height) from the bottom up.
    void turned(const Vec3d& base, std::span<const Vec2d> profile, int sides,
                std::uint32_t material, double startAngle = 0.0);

private:
    CpuMesh*                           mesh_;
    std::function<Vec3d(const Vec3d&)> place_;
};

}  // namespace StarshipSimulator
