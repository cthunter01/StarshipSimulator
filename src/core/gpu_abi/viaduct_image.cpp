#include "StarshipSimulator/core/gpu_abi/viaduct_image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator::gpu
{

namespace
{

/// A viaduct farther off than this from the camera is not worth a reflection (m).
constexpr double kFarthestM = 700.0;
/// The run-on ends where the track has turned this far from the chord (a cosine).
constexpr double kStillForward = 0.65;

/// How far past an abutment the samples run: `way` is 1 beyond the last pier, -1 before the first.
double runOn(const TramLine& line, double abutmentM, double way, const Vec3d& chord)
{
    constexpr double kStepM = 1.0;
    double           out    = kViaductRunOnM;
    while (out + kStepM <= kViaductLongestRunOnM &&
           glm::dot(railFrameAt(line, abutmentM + (way * (out + kStepM))).ahead, chord) >
               kStillForward)
    {
        out += kStepM;
    }
    return out;
}

/// The point of the track that is `x` metres along the chord, found by halving: along a gentle
/// curve that only ever goes forward.
RailFrame trackAt(const TramLine& line, double low, double high, const Vec3d& origin,
                  const Vec3d& chord, double x, double& alongM)
{
    for (int i = 0; i < 40; ++i)
    {
        const double middle = 0.5 * (low + high);
        if (glm::dot(railFrameAt(line, middle).position - origin, chord) < x)
        {
            low = middle;
        }
        else
        {
            high = middle;
        }
    }
    alongM = 0.5 * (low + high);
    return railFrameAt(line, alongM);
}

}  // namespace

ViaductImage imageViaducts(const std::vector<TramLine>& lines)
{
    ViaductImage image;
    for (std::size_t l = 0; l < lines.size(); ++l)
    {
        const TramLine& line = lines[l];
        for (const RailBridge& bridge : line.bridges)
        {
            if (bridge.kind != BridgeKind::VIADUCT)
            {
                continue;
            }
            const double length = bridge.toM - bridge.fromM;
            const Vec3d  first  = railFrameAt(line, bridge.fromM).position;
            const Vec3d  last   = railFrameAt(line, bridge.toM).position;
            const Vec3d  origin = railFrameAt(line, 0.5 * (bridge.fromM + bridge.toM)).position;
            const Vec3d  x      = glm::normalize(last - first);
            const Vec3d  above  = HabitatGeometry::localUp(origin);
            const Vec3d  y      = glm::normalize(above - (x * glm::dot(above, x)));
            const Vec3d  z      = glm::cross(x, y);
            const double low    = bridge.fromM - runOn(line, bridge.fromM, -1.0, x);
            const double high   = bridge.toM + runOn(line, bridge.toM, 1.0, x);
            // As far as the track goes on forward to both sides.
            const double half  = std::min(glm::dot(railFrameAt(line, high).position - origin, x),
                                          glm::dot(origin - railFrameAt(line, low).position, x));
            const double train = 0.5 * (((line.carsPerTrain - 1) * kCarPitchM) + kCarBodyLengthM);

            image.rows.push_back({.line     = l,
                                  .fromM    = bridge.fromM,
                                  .lineM    = line.lengthM,
                                  .middle   = origin,
                                  .reachM   = 0.5 * length,
                                  .carCount = static_cast<std::size_t>(line.carsPerTrain)});
            std::array<Vec4f, kViaductWidth> row{};
            row.at(0)         = Vec4f(Vec4d(origin, half));
            row.at(1)         = Vec4f(Vec4d(x, length / bridge.spans));
            row.at(2)         = Vec4f(Vec4d(y, length));
            row.at(3)         = Vec4f(Vec4d(z, train));
            const double step = 2.0 * half / (kViaductSamples - 1);
            for (std::uint32_t i = 0; i < kViaductSamples; ++i)
            {
                double          alongM = 0.0;
                const RailFrame frame =
                    trackAt(line, low, high, origin, x, -half + (step * i), alongM);
                const Vec3d  at    = frame.position - origin;
                const double ahead = glm::dot(frame.ahead, x);
                row.at(kViaductHeader + i) =
                    Vec4f(Vec4d(glm::dot(at, z), glm::dot(at, y), alongM - bridge.fromM,
                                glm::dot(frame.ahead, z) / std::max(ahead, 0.1)));
                row.at(kViaductHeader + kViaductSamples + i).x =
                    static_cast<float>(glm::dot(frame.ahead, y) / std::max(ahead, 0.1));
            }
            image.texels.insert(image.texels.end(), row.begin(), row.end());
        }
    }
    return image;
}

ViaductView viaductFor(const ViaductImage& image, const Vec3d& camera, std::span<const Tram> trams)
{
    ViaductView       view;
    double            nearest = kFarthestM;
    const ViaductRow* chosen  = nullptr;
    for (std::size_t i = 0; i < image.rows.size(); ++i)
    {
        const double away = glm::distance(image.rows[i].middle, camera) - image.rows[i].reachM;
        if (away < nearest)
        {
            nearest  = away;
            chosen   = &image.rows[i];
            view.row = static_cast<float>(i);
        }
    }
    if (chosen == nullptr)
    {
        return view;
    }
    double closest = 1.0e6;
    for (const Tram& car : trams)
    {
        if (car.line != chosen->line || car.car != 0 || car.lift)
        {
            continue;
        }
        const double middle =
            car.alongM - (0.5 * (static_cast<double>(chosen->carCount) - 1.0) * kCarPitchM);
        // From the middle of the bridge, the shorter way round the line.
        const double into =
            std::remainder(middle - chosen->fromM - chosen->reachM, std::max(chosen->lineM, 1.0));
        if (std::abs(into) < std::abs(closest))
        {
            closest     = into;
            view.trainM = static_cast<float>(into + chosen->reachM);
        }
    }
    return view;
}

}  // namespace StarshipSimulator::gpu
