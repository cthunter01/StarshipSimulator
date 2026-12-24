#include "StarshipSimulator/core/procgen/MeshWriter.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator
{

std::uint32_t MeshWriter::add(const Vec3d& position, const Vec3d& normal, const Vec2d& uv,
                              std::uint32_t material)
{
    mesh_.vertices.push_back({.position = Vec3f(position - origin_),
                              .normal   = Vec3f(normal),
                              .uv       = Vec2f(uv),
                              .material = material});
    return static_cast<std::uint32_t>(mesh_.vertices.size() - 1);
}

void MeshWriter::smoothQuad(const std::array<Vec3d, 4>& corners,
                            const std::array<Vec3d, 4>& normals, const std::array<Vec2d, 4>& uv,
                            std::uint32_t material)
{
    const auto base = static_cast<std::uint32_t>(mesh_.vertices.size());
    for (std::size_t i = 0; i < 4; ++i)
    {
        add(corners.at(i), normals.at(i), uv.at(i), material);
    }
    // The diagonals cross the right way round whichever corner may be doubled up.
    const Vec3d face   = glm::cross(corners[2] - corners[0], corners[3] - corners[1]);
    const Vec3d wanted = normals[0] + normals[1] + normals[2] + normals[3];
    if (glm::dot(face, wanted) >= 0.0)
    {
        mesh_.indices.insert(mesh_.indices.end(),
                             {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    else
    {
        mesh_.indices.insert(mesh_.indices.end(),
                             {base, base + 2, base + 1, base, base + 3, base + 2});
    }
}

void MeshWriter::quad(const std::array<Vec3d, 4>& corners, const Vec3d& normal,
                      const std::array<Vec2d, 4>& uv, std::uint32_t material)
{
    smoothQuad(corners, {normal, normal, normal, normal}, uv, material);
}

void MeshWriter::triangle(const std::array<Vec3d, 3>& corners, const Vec3d& normal,
                          const std::array<Vec2d, 3>& uv, std::uint32_t material)
{
    const auto base = static_cast<std::uint32_t>(mesh_.vertices.size());
    for (std::size_t i = 0; i < 3; ++i)
    {
        add(corners.at(i), normal, uv.at(i), material);
    }
    const bool out =
        glm::dot(glm::cross(corners[1] - corners[0], corners[2] - corners[0]), normal) >= 0.0;
    mesh_.indices.insert(mesh_.indices.end(),
                         {base, base + (out ? 1U : 2U), base + (out ? 2U : 1U)});
}

void MeshWriter::box(const Vec3d& centre, const Vec3d& halfX, const Vec3d& halfY,
                     const Vec3d& halfZ, std::uint32_t material, double v0)
{
    const double x = glm::length(halfX);
    const double y = glm::length(halfY);
    const double z = glm::length(halfZ);
    for (const double way : {-1.0, 1.0})
    {
        const Vec3d outX = halfX * way;
        const Vec3d outY = halfY * way;
        const Vec3d outZ = halfZ * way;
        quad({centre + outX - halfZ - halfY, centre + outX + halfZ - halfY,
              centre + outX + halfZ + halfY, centre + outX - halfZ + halfY},
             outX / x, {Vec2d(-z, v0 - y), Vec2d(z, v0 - y), Vec2d(z, v0 + y), Vec2d(-z, v0 + y)},
             material);
        quad({centre + outZ - halfX - halfY, centre + outZ + halfX - halfY,
              centre + outZ + halfX + halfY, centre + outZ - halfX + halfY},
             outZ / z, {Vec2d(-x, v0 - y), Vec2d(x, v0 - y), Vec2d(x, v0 + y), Vec2d(-x, v0 + y)},
             material);
        quad({centre + outY - halfX - halfZ, centre + outY + halfX - halfZ,
              centre + outY + halfX + halfZ, centre + outY - halfX + halfZ},
             outY / y, {Vec2d(-x, -z), Vec2d(x, -z), Vec2d(x, z), Vec2d(-x, z)}, material);
    }
}

void MeshWriter::bar(const Vec3d& from, const Vec3d& to, const Vec3d& up, const Vec2d& half,
                     std::uint32_t material)
{
    const double length = glm::length(to - from);
    if (length < 1e-6)
    {
        return;
    }
    const Vec3d                ahead = (to - from) / length;
    const Vec3d                side  = glm::normalize(glm::cross(up, ahead));
    const Vec3d                over  = glm::cross(ahead, side);
    const std::array<Vec3d, 4> round{
        (side * half.x) + (over * half.y), (side * -half.x) + (over * half.y),
        (side * -half.x) - (over * half.y), (side * half.x) - (over * half.y)};
    const std::array<Vec3d, 4> normals{over, -side, -over, side};
    for (std::size_t i = 0; i < 4; ++i)
    {
        const Vec3d& a     = round.at(i);
        const Vec3d& b     = round.at((i + 1) % 4);
        const double width = glm::length(b - a);
        quad({from + a, to + a, to + b, from + b}, normals.at(i),
             {Vec2d(0.0, 0.0), Vec2d(length, 0.0), Vec2d(length, width), Vec2d(0.0, width)},
             material);
    }
}

void MeshWriter::sweep(std::span<const Station> path, std::span<const Strip> profile)
{
    if (path.size() < 2)
    {
        return;
    }
    for (const Strip& strip : profile)
    {
        const auto base = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (const Station& at : path)
        {
            const auto place = [&](const Vec2d& p) {
                return at.position + (at.side * p.x) + (at.up * p.y);
            };
            const auto turn = [&](const Vec2d& n) {
                return glm::normalize((at.side * n.x) + (at.up * n.y));
            };
            add(place(strip.a), turn(strip.normalA), Vec2d(at.along, strip.va + at.lift),
                strip.material);
            add(place(strip.b), turn(strip.normalB), Vec2d(at.along, strip.vb + at.lift),
                strip.material);
        }
        const Vec3d ahead = path[1].position - path[0].position;
        const Vec2d edge  = strip.b - strip.a;
        const Vec3d over  = (path[0].side * edge.x) + (path[0].up * edge.y);
        const Vec2d out   = strip.normalA + strip.normalB;
        const Vec3d wanted((path[0].side * out.x) + (path[0].up * out.y));
        const bool  right = glm::dot(glm::cross(ahead, over), wanted) >= 0.0;
        for (std::uint32_t i = 0; i + 1 < path.size(); ++i)
        {
            const std::uint32_t a = base + (2 * i);  // a, b here; a + 2, b + 2 at the next
            const std::uint32_t b = a + 1;
            if (right)
            {
                mesh_.indices.insert(mesh_.indices.end(), {a, a + 2, b + 2, a, b + 2, b});
            }
            else
            {
                mesh_.indices.insert(mesh_.indices.end(), {a, b + 2, a + 2, a, b, b + 2});
            }
        }
    }
}

void MeshWriter::wire(const Vec3d& from, const Vec3d& to, double radius, std::uint32_t material)
{
    const double length = glm::length(to - from);
    if (length < 1e-6)
    {
        return;
    }
    const Vec3d ahead = (to - from) / length;
    const auto  base  = static_cast<std::uint32_t>(mesh_.vertices.size());
    add(from, ahead, Vec2d(-1.0, radius), material);
    add(from, ahead, Vec2d(1.0, radius), material);
    add(to, ahead, Vec2d(1.0, radius), material);
    add(to, ahead, Vec2d(-1.0, radius), material);
    mesh_.indices.insert(mesh_.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

}  // namespace StarshipSimulator
