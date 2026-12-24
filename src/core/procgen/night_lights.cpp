#include "StarshipSimulator/core/procgen/night_lights.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/settlements.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kLampHeightM = 3.55;
constexpr double kAtHome      = 0.27;  // of all windows, how many are ever lit
constexpr double kLampLight   = 1.0;
constexpr double kWindowLight = 0.34;

constexpr std::array<Vec3d, 4> kSides{Vec3d(0.0, 0.0, -1.0), Vec3d(1.0, 0.0, 0.0),
                                      Vec3d(0.0, 0.0, 1.0), Vec3d(-1.0, 0.0, 0.0)};

/// The light of one lamp or another: candle-yellow to a cooler white.
Vec3f warmth(double pick)
{
    const auto t = static_cast<float>(pick * pick);
    return glm::mix(Vec3f(1.0F, 0.55F, 0.22F), Vec3f(1.0F, 0.79F, 0.54F), t);
}

void addWindows(const Settlement& place, const Building& b, std::vector<NightLight>& out)
{
    SplitMix64  random(hashSeed(b.seed, 0x119457));
    const Vec3d base = place.plane.point(b.centre, b.floorHeight);
    const Quatd turn = floorOrientation(base, -b.angle, place.plane.alongDirection(b.centre));
    const bool  farm = b.use == BuildingUse::FARMHOUSE;
    int         lit  = 0;
    for (std::size_t side = 0; side < kSides.size(); ++side)
    {
        const Vec3d& n     = kSides.at(side);
        const Vec3d  along = glm::cross(Vec3d(0.0, 1.0, 0.0), n);
        const double half  = side % 2 == 0 ? b.halfSize.x : b.halfSize.y;
        const double away  = side % 2 == 0 ? b.halfSize.y : b.halfSize.x;
        const int    bays  = static_cast<int>(std::floor(((2.0 * half) - 0.9) / b.finish.bayM));
        for (int storey = 0; storey < b.storeys; ++storey)
        {
            for (int bay = 0; bay < bays; ++bay)
            {
                const double who    = random.uniform();
                const double when   = random.uniform();
                const double bright = random.uniform(0.3, 1.0);
                const double tone   = random.uniform();
                // Somebody is always in on a farm, or there is no telling it is there.
                const bool kept = farm && lit == 0 && storey == 0 && bay == bays - 1;
                if (who > kAtHome && !kept)
                {
                    continue;
                }
                ++lit;
                const double x = (bay - (0.5 * (bays - 1))) * b.finish.bayM;
                const double y = (storey * b.storeyHeightM) + 1.55;
                const Vec3d  p =
                    base + (turn * ((n * (away + 0.25)) + (along * x) + Vec3d(0.0, y, 0.0)));
                out.push_back({.place  = Vec4f(Vec3f(p), kWindowLight * bright),
                               .colour = Vec4f(warmth(tone), 0.86 * when),
                               .facing = Vec4f(Vec3f(turn * n), 0.5F)});
            }
        }
    }
    if (farm)
    {
        // The lamp over the yard.
        const double when = random.uniform(0.25, 0.5);
        const Vec3d  p =
            base + (turn * Vec3d(0.3 * b.halfSize.x, b.storeyHeightM, -b.halfSize.y - 0.5));
        out.push_back({.place  = Vec4f(Vec3f(p), 0.8 * kLampLight),
                       .colour = Vec4f(1.0F, 0.68F, 0.36F, when),
                       .facing = Vec4f(0.0F, 0.0F, 0.0F, 0.16F)});
    }
}

}  // namespace

std::vector<NightLight> nightLights(const Settlements& settlements)
{
    std::vector<NightLight> lights;
    for (std::size_t i = 0; i < settlements.furniture.size(); ++i)
    {
        const Furniture&  item  = settlements.furniture[i];
        const Settlement& place = settlements.places.at(item.settlement);
        if (item.kind != FurnitureKind::LAMP || !place.drawnWorld)
        {
            continue;
        }
        // A town's lamps come on together, all but a slow one here and there.
        SplitMix64   town(hashSeed(0x7A3F, item.settlement));
        SplitMix64   lamp(hashSeed(0x1A3F, i));
        const double hour  = town.uniform(0.18, 0.42);
        const double own   = lamp.uniform();
        const double tone  = lamp.uniform(0.2, 0.75);
        const Vec3d  where = place.plane.point(item.position, item.height + kLampHeightM);
        lights.push_back({.place  = Vec4f(Vec3f(where), kLampLight),
                          .colour = Vec4f(warmth(tone), hour + (0.12 * own * own * own)),
                          .facing = Vec4f(0.0F, 0.0F, 0.0F, 0.17F)});
    }
    for (const Building& b : settlements.buildings)
    {
        const bool lived = b.use == BuildingUse::HOUSE || b.use == BuildingUse::SHOP ||
                           b.use == BuildingUse::FARMHOUSE || b.use == BuildingUse::HALL;
        if (b.finish.detailed && lived)
        {
            addWindows(settlements.places.at(b.settlement), b, lights);
        }
    }
    return lights;
}

}  // namespace StarshipSimulator
