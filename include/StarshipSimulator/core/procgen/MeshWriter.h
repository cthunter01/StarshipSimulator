#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <utility>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"

namespace StarshipSimulator
{

/// Builds a mesh out of flat faces, boxes and swept profiles given in the habitat frame (or any
/// other), keeping its vertices relative to an origin so they stay precise. Faces are wound to show
/// on the side their normal points to, whichever way round their corners are given, and their uv is
/// in metres.
class MeshWriter
{
public:
    explicit MeshWriter(const Vec3d& origin) : origin_(origin) { }

    /// Four corners in order round the face.
    void quad(const std::array<Vec3d, 4>& corners, const Vec3d& normal,
              const std::array<Vec2d, 4>& uv, std::uint32_t material);
    /// The same with a normal to each corner, for surfaces that curve.
    void smoothQuad(const std::array<Vec3d, 4>& corners, const std::array<Vec3d, 4>& normals,
                    const std::array<Vec2d, 4>& uv, std::uint32_t material);
    void triangle(const std::array<Vec3d, 3>& corners, const Vec3d& normal,
                  const std::array<Vec2d, 3>& uv, std::uint32_t material);

    /// A box by its middle and its three half extents, which must be square to one another. The uv
    /// of its upright faces has v along `halfY`; `v0` is added to it, measured from the middle.
    void box(const Vec3d& centre, const Vec3d& halfX, const Vec3d& halfY, const Vec3d& halfZ,
             std::uint32_t material, double v0 = 0.0);
    /// A bar from one point to another, `half` thick to each side of its middle line across and
    /// deep; `up` says which way deep is. No ends.
    void bar(const Vec3d& from, const Vec3d& to, const Vec3d& up, const Vec2d& half,
             std::uint32_t material);

    /// One edge of a swept profile, from a to b; the face shows on the side of `normalA`, which
    /// blends into `normalB` if the profile is round there.
    struct Strip
    {
        Vec2d         a{0.0};
        Vec2d         b{0.0};
        Vec2d         normalA{0.0, 1.0};
        Vec2d         normalB{0.0, 1.0};
        double        va       = 0.0;
        double        vb       = 1.0;
        std::uint32_t material = 0;
    };
    /// A place on the path a profile is swept along: x to `side`, y to `up`.
    struct Station
    {
        Vec3d  position{0.0};
        Vec3d  side{1.0, 0.0, 0.0};
        Vec3d  up{0.0, 1.0, 0.0};
        double along = 0.0;  // u
        double lift  = 0.0;  // added to v
    };
    void sweep(std::span<const Station> path, std::span<const Strip> profile);

    /// A thin line for the wire pass: its corners all lie on the line, and the vertex shader widens
    /// it to face the eye. `radius` goes in uv.y.
    void wire(const Vec3d& from, const Vec3d& to, double radius, std::uint32_t material);

    [[nodiscard]] const CpuMesh& mesh() const { return mesh_; }
    [[nodiscard]] CpuMesh        take() { return std::move(mesh_); }

private:
    std::uint32_t add(const Vec3d& position, const Vec3d& normal, const Vec2d& uv,
                      std::uint32_t material);

    Vec3d   origin_;
    CpuMesh mesh_;
};

}  // namespace StarshipSimulator
