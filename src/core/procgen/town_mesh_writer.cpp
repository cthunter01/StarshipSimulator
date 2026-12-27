#include "StarshipSimulator/core/procgen/town_mesh_writer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"

namespace StarshipSimulator
{

namespace
{
constexpr std::size_t kMostCorners = 8;
}  // namespace

void TownMeshWriter::polygon(std::span<const Vec3d> points, std::span<const Vec2d> uvs,
                             std::uint32_t material, const Vec3d& facing)
{
    // Placing can mirror (a plan's frame is left-handed), so wind the placed corners.
    std::array<Vec3d, kMostCorners> placed{};
    Vec3d                           normal(0.0);  // Newell's: unbothered by repeated corners
    const std::size_t               count = points.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        placed.at(i) = place_(points[i]);
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        normal += glm::cross(placed.at(i) - placed[0], placed.at((i + 1) % count) - placed[0]);
    }
    if (glm::length(normal) < 1e-9)
    {
        return;
    }
    const Vec3d towards = place_(points[0] + (facing * 0.01)) - placed[0];
    const bool  flip    = glm::dot(normal, towards) < 0.0;
    normal              = glm::normalize(flip ? -normal : normal);
    const auto base     = static_cast<std::uint32_t>(mesh_->vertices.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        mesh_->vertices.push_back({.position = Vec3f(placed.at(i)),
                                   .normal   = Vec3f(normal),
                                   .uv       = Vec2f(uvs[i]),
                                   .material = material});
    }
    for (std::uint32_t i = 1; i + 1 < count; ++i)
    {
        const Vec3d area = glm::cross(placed.at(i) - placed[0], placed.at(i + 1) - placed[0]);
        if (glm::length(area) < 1e-9)
        {
            continue;
        }
        mesh_->indices.push_back(base);
        mesh_->indices.push_back(base + (flip ? i + 1 : i));
        mesh_->indices.push_back(base + (flip ? i : i + 1));
    }
}

void TownMeshWriter::quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d,
                          const std::array<Vec2d, 4>& uvs, std::uint32_t material,
                          const Vec3d& facing)
{
    const std::array<Vec3d, 4> points{a, b, c, d};
    polygon(points, uvs, material, facing);
}

void TownMeshWriter::quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d,
                          std::uint32_t material, const Vec3d& facing)
{
    const double long0 = glm::distance(a, b);
    const double high0 = glm::distance(a, d);
    quad(a, b, c, d, {Vec2d(0.0), Vec2d(long0, 0.0), Vec2d(long0, high0), Vec2d(0.0, high0)},
         material, facing);
}

void TownMeshWriter::triangle(const Vec3d& a, const Vec3d& b, const Vec3d& c,
                              std::uint32_t material, const Vec3d& facing)
{
    const double               base = std::max(glm::distance(a, b), 1e-9);
    const Vec3d                dir  = (b - a) / base;
    const double               t    = glm::dot(c - a, dir);
    const double               high = glm::length((c - a) - (dir * t));
    const std::array<Vec3d, 3> points{a, b, c};
    const std::array<Vec2d, 3> uvs{Vec2d(0.0), Vec2d(base, 0.0), Vec2d(t, high)};
    polygon(points, uvs, material, facing);
}

void TownMeshWriter::box(const Vec3d& centre, const Vec3d& half, std::uint32_t material,
                         unsigned without)
{
    for (int axis = 0; axis < 3; ++axis)
    {
        for (const double sign : {-1.0, 1.0})
        {
            if ((axis == 1 && sign < 0.0 && (without & kNoBottom) != 0) ||
                (axis == 1 && sign > 0.0 && (without & kNoTop) != 0) ||
                (axis == 0 && (without & kNoEnds) != 0))
            {
                continue;
            }
            // uv.x across the shorter way, so that planks run along the box.
            const int a     = (axis + 1) % 3;
            const int b     = (axis + 2) % 3;
            const int uAxis = half[a] <= half[b] ? a : b;
            const int vAxis = uAxis == a ? b : a;
            Vec3d     n(0.0);
            Vec3d     du(0.0);
            Vec3d     dv(0.0);
            n[axis]        = sign;
            du[uAxis]      = half[uAxis];
            dv[vAxis]      = half[vAxis];
            const Vec3d c  = centre + (n * half);
            const auto  uv = [&](double su, double sv) {
                return Vec2d((su + 1.0) * half[uAxis], (sv + 1.0) * half[vAxis]);
            };
            quad(c - du - dv, c + du - dv, c + du + dv, c - du + dv,
                 {uv(-1.0, -1.0), uv(1.0, -1.0), uv(1.0, 1.0), uv(-1.0, 1.0)}, material, n);
        }
    }
}

void TownMeshWriter::bar(const Vec3d& a, const Vec3d& b, double halfWide, double halfHigh,
                         std::uint32_t material, const Vec3d& up, bool ends)
{
    const Vec3d along = glm::normalize(b - a);
    const Vec3d side  = glm::normalize(glm::cross(along, up));
    const Vec3d rise  = glm::cross(side, along);
    const Vec3d s     = side * halfWide;
    const Vec3d h     = rise * halfHigh;
    quad(a - s + h, a + s + h, b + s + h, b - s + h, material, h);
    quad(a - s - h, a + s - h, b + s - h, b - s - h, material, -h);
    quad(a + s - h, a + s + h, b + s + h, b + s - h, material, s);
    quad(a - s - h, a - s + h, b - s + h, b - s - h, material, -s);
    if (ends)
    {
        quad(a - s - h, a + s - h, a + s + h, a - s + h, material, -along);
        quad(b - s - h, b + s - h, b + s + h, b - s + h, material, along);
    }
}

void TownMeshWriter::turned(const Vec3d& base, std::span<const Vec2d> profile, int sides,
                            std::uint32_t material, double startAngle)
{
    const auto at = [&](const Vec2d& p, double angle) {
        return base + Vec3d(p.x * std::cos(angle), p.y, p.x * std::sin(angle));
    };
    double up = 0.0;
    for (std::size_t i = 0; i + 1 < profile.size(); ++i)
    {
        const Vec2d  p    = profile[i];
        const Vec2d  q    = profile[i + 1];
        const double step = glm::distance(p, q);
        for (int s = 0; s < sides; ++s)
        {
            const double a0  = startAngle + (2.0 * kPi * s / sides);
            const double a1  = startAngle + (2.0 * kPi * (s + 1) / sides);
            const double mid = 0.5 * (a0 + a1);
            const double w0  = (a1 - a0) * p.x;
            const double w1  = (a1 - a0) * q.x;
            const double off = s * 0.37;
            // Outward from the profile, which runs up the left of its shape.
            const Vec2d out = glm::normalize(Vec2d(q.y - p.y, p.x - q.x) + Vec2d(1e-9, 0.0));
            quad(at(p, a0), at(p, a1), at(q, a1), at(q, a0),
                 {Vec2d(off - (0.5 * w0), up), Vec2d(off + (0.5 * w0), up),
                  Vec2d(off + (0.5 * w1), up + step), Vec2d(off - (0.5 * w1), up + step)},
                 material, Vec3d(out.x * std::cos(mid), out.y, out.x * std::sin(mid)));
        }
        up += step;
    }
}

}  // namespace StarshipSimulator
