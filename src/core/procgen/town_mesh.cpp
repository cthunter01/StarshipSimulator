#include "StarshipSimulator/core/procgen/town_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/buildings.h"
#include "StarshipSimulator/core/procgen/facade_record.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/town_mesh_writer.h"

namespace StarshipSimulator
{

namespace
{

using town_material::masonry;
using town_material::paint;
using town_material::Pattern;
using town_material::Stonework;

constexpr Vec3d  kUp(0.0, 1.0, 0.0);
constexpr Vec3d  kPlanUp(0.0, 0.0, 1.0);  // for what is written in plan coordinates (x, y, height)
constexpr double kCellM      = 64.0;      // the near meshes come in squares of the plan this size
constexpr double kRoofLiftM  = 0.16;      // tiles and battens over the wall's top
constexpr double kRoofThickM = 0.22;
constexpr unsigned kAllFaces = 0;

constexpr Vec3f kIron(0.028F, 0.030F, 0.030F);
constexpr Vec3f kZinc(0.17F, 0.18F, 0.19F);
constexpr Vec3f kOldWood(0.105F, 0.090F, 0.072F);
constexpr Vec3f kWallStone(0.215F, 0.200F, 0.172F);
constexpr Vec3f kDressedStone(0.300F, 0.282F, 0.245F);
constexpr Vec3f kLeaf(0.034F, 0.062F, 0.020F);
constexpr Vec3f kVine(0.058F, 0.092F, 0.026F);
constexpr Vec3f kSoil(0.060F, 0.040F, 0.026F);
constexpr Vec3f kGeranium(0.34F, 0.030F, 0.028F);

constexpr std::array<Vec3f, 5> kBoatPaints{
    {Vec3f(0.50F, 0.49F, 0.45F), Vec3f(0.050F, 0.10F, 0.17F), Vec3f(0.045F, 0.11F, 0.075F),
     Vec3f(0.17F, 0.085F, 0.038F), Vec3f(0.22F, 0.040F, 0.030F)}};
constexpr std::array<Vec3f, 7> kCloths{{Vec3f(0.62F, 0.62F, 0.60F), Vec3f(0.58F, 0.57F, 0.53F),
                                        Vec3f(0.16F, 0.24F, 0.36F), Vec3f(0.38F, 0.11F, 0.10F),
                                        Vec3f(0.46F, 0.40F, 0.24F), Vec3f(0.24F, 0.33F, 0.27F),
                                        Vec3f(0.60F, 0.60F, 0.60F)}};

template <std::size_t N>
Vec3f pick(const std::array<Vec3f, N>& from, SplitMix64& random)
{
    return from.at(random.next() % N);
}

/// Local x and z along a footprint's axes, y up, the origin on the ground floor.
struct Frame
{
    Vec3d base{0.0};
    Quatd orientation{1.0, 0.0, 0.0, 0.0};

    [[nodiscard]] Vec3d toHabitat(const Vec3d& local) const { return base + (orientation * local); }
};

Frame frameOf(const Settlement& place, const Vec2d& centre, double height, double angle)
{
    const Vec3d base = place.plane.point(centre, height);
    return {.base        = base,
            .orientation = floorOrientation(base, -angle, place.plane.alongDirection(centre))};
}

Vec2d quarterTurn(const Vec2d& v)
{
    return {-v.y, v.x};
}

/// The three levels of detail something is written into.
struct Levels
{
    TownMeshWriter             fine;  // only near by
    TownMeshWriter             mid;   // from near to far
    TownMeshWriter             far;   // instead of mid, from farther still
    std::vector<FacadeRecord>* midFacades = nullptr;
    std::vector<FacadeRecord>* farFacades = nullptr;
};

// ---- Buildings ----------------------------------------------------------------------------------

/// The outward direction of each side, as Building::frontSide counts them.
constexpr std::array<Vec3d, 4> kSides{Vec3d(0.0, 0.0, -1.0), Vec3d(1.0, 0.0, 0.0),
                                      Vec3d(0.0, 0.0, 1.0), Vec3d(-1.0, 0.0, 0.0)};

class HouseWriter
{
public:
    HouseWriter(Levels& levels, const Building& b, unsigned blindSides)
      : levels_(&levels),
        b_(&b),
        f_(&b.finish),
        blind_(blindSides),
        random_(hashSeed(b.seed, 0x40F5)),
        wall_(b.wallHeight()),
        pitch_(std::tan(degreesToRadians(b.roofPitchDeg))),
        long_(b.finish.ridgeAcross ? b.halfSize.y : b.halfSize.x),
        wide_(b.finish.ridgeAcross ? b.halfSize.x : b.halfSize.y),
        tiles_(town_material::roof(StarshipSimulator::roofColour(b.roofColour), b.finish.cover,
                                   static_cast<std::uint32_t>(b.seed),
                                   (wide_ + b.finish.eaveM) * std::hypot(1.0, pitch_)))
    {
        if (b.roof == RoofKind::HIP || b.roof == RoofKind::PYRAMID)
        {
            hipHalf_  = wide_ + f_->eaveM;
            hipDepth_ = wide_ + f_->eaveM;
            verge_    = f_->eaveM;
        }
        else
        {
            hipHalf_  = f_->halfHip * wide_;
            hipDepth_ = hipHalf_ / 1.3;
            verge_    = f_->vergeM;
        }
    }

    void write()
    {
        const bool tower = b_->use == BuildingUse::TOWER;
        for (int side = 0; side < 4; ++side)
        {
            writeWall(side);
        }
        if (tower)
        {
            writeSpire();
            return;
        }
        writeRoof();
        writeEaves();
        writeChimneys();
        for (int i = 0; i < f_->dormers; ++i)
        {
            const double r = (i - (0.5 * (f_->dormers - 1))) * 3.1;
            if (std::abs(r) + 1.1 < long_ - hipDepth_)
            {
                dormer(r, 1.0);
                dormer(r, -1.0);
            }
        }
        if (f_->balconySide >= 0)
        {
            balcony();
        }
        if (b_->use == BuildingUse::CHURCH)
        {
            apse();
        }
        if (b_->frontSide >= 0)
        {
            doorstep();
        }
    }

private:
    /// A point at r along the ridge, a across it, y up.
    [[nodiscard]] Vec3d at(double r, double a, double y) const
    {
        return f_->ridgeAcross ? Vec3d(a, y, r) : Vec3d(r, y, a);
    }
    /// The top of the tiles at a distance a from the ridge line.
    [[nodiscard]] double roofTop(double a) const
    {
        return wall_ + kRoofLiftM + ((wide_ - std::abs(a)) * pitch_);
    }
    [[nodiscard]] bool isGable(int side) const
    {
        return b_->roof == RoofKind::GABLE && (f_->ridgeAcross ? side % 2 == 0 : side % 2 == 1);
    }
    [[nodiscard]] double halfWidthOf(int side) const
    {
        return side % 2 == 0 ? b_->halfSize.x : b_->halfSize.y;
    }
    [[nodiscard]] double outOf(int side) const
    {
        return side % 2 == 0 ? b_->halfSize.y : b_->halfSize.x;
    }

    [[nodiscard]] FacadeRecord record(int side)
    {
        const double  width = 2.0 * halfWidthOf(side);
        const bool    front = side == b_->frontSide;
        const bool    gable = isGable(side);
        const bool    blind = ((blind_ >> static_cast<unsigned>(side)) & 1U) != 0;
        std::uint32_t flags = f_->surrounds ? facade_flag::kSurrounds : 0U;
        flags |= f_->flowers ? facade_flag::kFlowers : 0U;
        flags |= (b_->seed & 4U) != 0 ? facade_flag::kStoneBase : 0U;
        const double bay  = f_->bayM;
        int          bays = static_cast<int>(std::floor((width - 0.9) / bay));
        switch (b_->use)
        {
            case BuildingUse::SHOP:
                flags |= front ? facade_flag::kShop : 0U;
                break;
            case BuildingUse::CHURCH:
                flags |= facade_flag::kChurch | facade_flag::kStoneBase;
                break;
            case BuildingUse::TOWER:
                flags |= facade_flag::kTower | facade_flag::kStoneBase;
                bays = 1;
                break;
            case BuildingUse::BARN:
                flags |= facade_flag::kBarn;
                bays = 0;
                break;
            case BuildingUse::HALL:
                flags |= (front ? facade_flag::kArcade : 0U) | facade_flag::kStoneBase;
                break;
            case BuildingUse::BOATHOUSE:
                flags |= front ? facade_flag::kBoathouse | facade_flag::kBarn : facade_flag::kBarn;
                bays = 0;
                break;
            case BuildingUse::HOUSE:
            case BuildingUse::FARMHOUSE:
                break;
        }
        if (bays == 0 && width > 2.4 && (flags & facade_flag::kBarn) == 0)
        {
            bays = 1;
        }
        bays               = blind ? 0 : std::clamp(bays, 0, 24);
        const double first = 0.5 * (width - ((bays - 1) * bay));
        const int    doorBay =
            front && bays > 0 ? static_cast<int>(random_.next() % static_cast<std::uint64_t>(bays))
                              : -1;
        const double middle = front && b_->use != BuildingUse::HOUSE && b_->use != BuildingUse::SHOP
                                  ? bays / 2
                                  : doorBay;
        if (front)
        {
            doorX_ = first + (middle * bay);
        }
        const double seed  = random_.uniform();
        const auto   left  = static_cast<std::size_t>((side + 1) % 4);
        const auto   right = static_cast<std::size_t>(side);
        const double hipY  = hipHalf_ > 0.0 ? wall_ + ((wide_ - hipHalf_) * pitch_) : 1.0e3;
        return {.size    = Vec4f(width, wall_, b_->storeyHeightM, gable ? pitch_ : 0.0),
                .bays    = Vec4f(bays, bay, first, 0.5 * f_->windowWidthM),
                .seed    = Vec4f(seed, f_->boardedFrom, f_->plinthM, gable ? verge_ : f_->eaveM),
                .ground  = Vec4f(f_->ground.at(left), f_->ground.at(right),
                                 bays == 0 && front ? 0.0 : middle, flags),
                .wall    = Vec4f(f_->wall, f_->windowHeightM),
                .shutter = Vec4f(f_->shutter, b_->use == BuildingUse::CHURCH ? 2.4 : 0.85),
                .timber  = Vec4f(f_->timber, b_->storeys),
                .trim    = Vec4f(f_->trim, hipY)};
    }

    void writeWall(int side)
    {
        const Vec3d        n      = kSides.at(static_cast<std::size_t>(side));
        const Vec3d        along  = glm::cross(kUp, n);
        const double       half   = halfWidthOf(side);
        const Vec3d        left   = (n * outOf(side)) - (along * half);
        const FacadeRecord facade = record(side);
        const double       bottom = -b_->foundation;
        std::vector<Vec3d> points;
        std::vector<Vec2d> uvs;
        const auto         corner = [&](double x, double y) {
            points.push_back(left + (along * x) + (kUp * y));
            uvs.emplace_back(x, y);
        };
        corner(0.0, bottom);
        corner(2.0 * half, bottom);
        corner(2.0 * half, wall_);
        if (isGable(side))
        {
            const double cut = std::min(hipHalf_, wide_);
            corner(half + cut, wall_ + ((wide_ - cut) * pitch_));
            corner(half - cut, wall_ + ((wide_ - cut) * pitch_));
        }
        corner(0.0, wall_);
        const auto put = [&](TownMeshWriter& writer, std::vector<FacadeRecord>& facades) {
            const auto material =
                town_material::kFacade | (static_cast<std::uint32_t>(facades.size()) << 4U);
            facades.push_back(facade);
            writer.polygon(points, uvs, material, n);
        };
        put(levels_->mid, *levels_->midFacades);
        put(levels_->far, *levels_->farFacades);
        if ((static_cast<std::uint32_t>(facade.ground.w) & facade_flag::kShop) != 0)
        {
            awning(left, along, n, 2.0 * half);
        }
    }

    void awning(const Vec3d& left, const Vec3d& along, const Vec3d& n, double width)
    {
        const std::array<Vec3f, 4> colours{
            {Vec3f(0.24F, 0.055F, 0.040F), Vec3f(0.060F, 0.12F, 0.075F), Vec3f(0.33F, 0.25F, 0.12F),
             Vec3f(0.075F, 0.10F, 0.15F)}};
        const Vec3f colour = pick(colours, random_);
        const Vec3d a      = left + (along * 0.4) + (kUp * 2.62) + (n * 0.04);
        const Vec3d b      = left + (along * (width - 0.4)) + (kUp * 2.62) + (n * 0.04);
        const Vec3d out    = (n * 1.25) - (kUp * 0.42);
        const Vec3d drop   = kUp * -0.2;
        const auto  cloth  = paint(colour, Pattern::STRIPES);
        const Vec3d over   = kUp + (n * 0.3);
        levels_->mid.quad(a, b, b + out, a + out, cloth, over);
        levels_->mid.quad(a, b, b + out, a + out, cloth, -over);
        levels_->mid.quad(a + out, b + out, b + out + drop, a + out + drop, cloth, n);
        levels_->mid.quad(a + out, b + out, b + out + drop, a + out + drop, cloth, -n);
    }

    /// The slopes of the roof as thick slabs, with a ridge of half-round tiles.
    void writeRoof()
    {
        const double eave  = wide_ + f_->eaveM;
        const double end   = long_ + verge_;
        const double ridge = end - hipDepth_;
        const double grade = std::hypot(1.0, pitch_);
        const auto   slab  = paint(f_->timber * 0.8F, Pattern::BOARDS, 1);
        const auto   board = paint(f_->timber, Pattern::PLAIN, 2);
        for (const double side : {-1.0, 1.0})
        {
            const auto corner = [&](double r, double a, double drop) {
                return at(r, side * a, roofTop(a) - drop);
            };
            const std::array<Vec2d, 6> plan{Vec2d(-end, eave),    Vec2d(end, eave),
                                            Vec2d(end, hipHalf_), Vec2d(ridge, 0.0),
                                            Vec2d(-ridge, 0.0),   Vec2d(-end, hipHalf_)};
            std::array<Vec3d, 6>       top{};
            std::array<Vec3d, 6>       under{};
            std::array<Vec2d, 6>       uv{};
            for (std::size_t i = 0; i < plan.size(); ++i)
            {
                top.at(i)   = corner(plan.at(i).x, plan.at(i).y, 0.0);
                under.at(i) = corner(plan.at(i).x, plan.at(i).y, kRoofThickM);
                uv.at(i)    = Vec2d(plan.at(i).x + (side * 3.7), (eave - plan.at(i).y) * grade);
            }
            const Vec3d out = at(0.0, side, 0.0);
            levels_->mid.polygon(top, uv, tiles_, out + kUp);
            levels_->far.polygon(top, uv, tiles_, out + kUp);
            levels_->mid.polygon(under, uv, slab, -out - kUp);
            // The board along the eaves, and those up the gables.
            levels_->mid.quad(under[0], under[1], top[1], top[0], board, out);
            if (hipHalf_ < eave - 0.01)
            {
                levels_->mid.quad(under[1], under[2], top[2], top[1], board, at(1.0, 0.0, 0.0));
                levels_->mid.quad(under[0], under[5], top[5], top[0], board, at(-1.0, 0.0, 0.0));
            }
            // Ridge tiles, a little proud of the rest.
            const double cap = 0.17;
            const auto on = [&](double r, double a) { return at(r, side * a, roofTop(a) + 0.05); };
            levels_->mid.quad(
                on(-ridge, cap), on(ridge, cap), on(ridge, 0.0), on(-ridge, 0.0),
                {Vec2d(-ridge, 0.0), Vec2d(ridge, 0.0), Vec2d(ridge, 0.3), Vec2d(-ridge, 0.3)},
                tiles_, out + kUp);
        }
        if (hipHalf_ <= 0.0)
        {
            return;
        }
        for (const double side : {-1.0, 1.0})
        {
            // The hips, or the half hips over the gables.
            const double               y    = roofTop(hipHalf_);
            const double               peak = roofTop(0.0);
            const double               run  = std::hypot(hipDepth_, peak - y);
            const std::array<Vec3d, 3> top{at(side * end, -hipHalf_, y),
                                           at(side * end, hipHalf_, y),
                                           at(side * ridge, 0.0, peak)};
            const std::array<Vec2d, 3> uv{Vec2d(-hipHalf_, 0.0), Vec2d(hipHalf_, 0.0),
                                          Vec2d(0.0, run)};
            const Vec3d                out  = at(side, 0.0, 0.0);
            const Vec3d                drop = kUp * -kRoofThickM;
            levels_->mid.polygon(top, uv, tiles_, out + kUp);
            levels_->far.polygon(top, uv, tiles_, out + kUp);
            const std::array<Vec3d, 3> under{top[0] + drop, top[1] + drop, top[2] + drop};
            levels_->mid.polygon(under, uv, slab, -out - kUp);
            levels_->mid.quad(under[0], under[1], top[1], top[0], board, out);
        }
    }

    /// What one sees under the eaves from the street: rafters, purlins, gutters and downpipes.
    void writeEaves()
    {
        TownMeshWriter& fine   = levels_->fine;
        const auto      timber = paint(f_->timber * 0.9F, Pattern::PLAIN, 2);
        const auto      zinc   = paint(kZinc, Pattern::PLAIN, 7);
        const double    eave   = wide_ + f_->eaveM;
        const double    end    = long_ + verge_;
        for (const double side : {-1.0, 1.0})
        {
            const auto under = [&](double r, double a, double drop) {
                return at(r, side * a, roofTop(a) - kRoofThickM - drop);
            };
            const int rafters = static_cast<int>(2.0 * (end - 0.15) / 0.85);
            for (int i = 0; i <= rafters && f_->eaveM > 0.35; ++i)
            {
                const double r = -end + 0.15 + (2.0 * (end - 0.15) * i / std::max(rafters, 1));
                fine.bar(under(r, wide_ - 0.05, 0.06), under(r, eave - 0.06, 0.06), 0.05, 0.065,
                         timber, kUp);
            }
            const auto gutter = [&](double r) {
                return at(r, side * (eave + 0.06), roofTop(eave) - 0.14);
            };
            fine.bar(gutter(-end + 0.05), gutter(end - 0.05), 0.065, 0.05, zinc, kUp, true);
            const double r = (b_->seed & 1U) != 0 ? long_ - 0.25 : 0.25 - long_;
            const double y = roofTop(eave) - 0.2;
            const double bottom =
                std::min({f_->ground[0], f_->ground[1], f_->ground[2], f_->ground[3], 0.0});
            fine.bar(at(r, side * (eave + 0.04), y), at(r, side * (wide_ + 0.08), y - 0.45), 0.04,
                     0.04, zinc, at(1.0, 0.0, 0.0));
            fine.bar(at(r, side * (wide_ + 0.08), y - 0.42), at(r, side * (wide_ + 0.08), bottom),
                     0.04, 0.04, zinc, at(1.0, 0.0, 0.0));
        }
        if (b_->roof == RoofKind::GABLE && verge_ > 0.45)
        {
            // The ends of the purlins under a deep verge.
            for (const double end2 : {-1.0, 1.0})
            {
                for (const double a : {-0.92, -0.45, 0.0, 0.45, 0.92})
                {
                    if (std::abs(a) * wide_ < hipHalf_)
                    {
                        continue;
                    }
                    const double y = roofTop(a * wide_) - kRoofThickM - 0.12;
                    fine.bar(at(end2 * (long_ - 0.05), a * wide_, y),
                             at(end2 * (end - 0.12), a * wide_, y), 0.08, 0.1, timber, kUp, true);
                }
            }
        }
    }

    void writeChimneys()
    {
        for (int i = 0; i < f_->chimneys; ++i)
        {
            const double along  = random_.uniform(-0.62, 0.62) * (long_ - hipDepth_);
            const double off    = random_.uniform(0.12, 0.34) * wide_;
            const double side   = random_.uniform() < 0.5 ? -1.0 : 1.0;
            const double tall   = random_.uniform(0.7, 1.15);
            const double half   = random_.uniform(0.27, 0.38);
            const double longer = random_.uniform(1.0, 1.7);
            const double base   = roofTop(off) - 0.6;
            const double top    = roofTop(0.0) + tall;
            const Vec3d  foot   = at(along, side * off, 0.0);
            const Vec3d  size   = at(half * longer, half, 0.0);
            const auto   render = paint(f_->wall * 0.62F, Pattern::PLAIN, 1);
            levels_->mid.box(foot + (kUp * (0.5 * (base + top))),
                             size + (kUp * (0.5 * (top - base))), render);
            levels_->mid.box(foot + (kUp * (top + 0.05)), size + at(0.07, 0.07, 0.05),
                             masonry(kDressedStone * 0.75F, Stonework::COPING), kAllFaces);
            levels_->far.box(foot + (kUp * (0.5 * (base + top))),
                             size + (kUp * (0.5 * (top - base))), render);
            const std::array<Vec2d, 3> pot{Vec2d(0.11, 0.0), Vec2d(0.09, 0.34), Vec2d(0.12, 0.38)};
            levels_->fine.turned(foot + (kUp * (top + 0.1)) + at(0.12 * longer, 0.0, 0.0), pot, 8,
                                 paint(Vec3f(0.19F, 0.075F, 0.042F)));
        }
    }

    /// A gabled dormer at r along the roof, on one slope of it.
    void dormer(double r0, double side)
    {
        const double half  = 0.74;
        const double face  = wide_ - 0.35;
        const double base  = roofTop(face);
        const double head  = base + 1.38;
        const double slope = 0.85;
        const double peak  = head + (half * slope);
        if (peak > roofTop(0.0) - 0.25)
        {
            return;
        }
        const auto  put  = [&](double r, double a, double y) { return at(r0 + r, side * a, y); };
        const auto  back = [&](double y) { return wide_ - ((y - wall_ - kRoofLiftM) / pitch_); };
        const Vec3d out  = at(0.0, side, 0.0);
        const auto  wall =
            f_->boardedFrom < 1.0e2 ? paint(f_->timber, Pattern::BOARDS) : paint(f_->wall * 0.94F);
        const std::array<Vec3d, 5> front{put(-half, face, base - 0.1), put(half, face, base - 0.1),
                                         put(half, face, head), put(0.0, face, peak),
                                         put(-half, face, head)};
        const std::array<Vec2d, 5> uv{Vec2d(0.0), Vec2d(2.0 * half, 0.0), Vec2d(2.0 * half, 1.4),
                                      Vec2d(half, 2.0), Vec2d(0.0, 1.4)};
        TownMeshWriter&            mid = levels_->mid;
        mid.polygon(front, uv, wall, out);
        const auto glass =
            paint(f_->trim, Pattern::WINDOW, 12, static_cast<std::uint32_t>(random_.next() % 32));
        const double x = half - 0.17;
        mid.quad(put(-x, face + 0.015, base + 0.16), put(x, face + 0.015, base + 0.16),
                 put(x, face + 0.015, head - 0.02), put(-x, face + 0.015, head - 0.02),
                 {Vec2d(-1.0), Vec2d(1.0, -1.0), Vec2d(1.0), Vec2d(-1.0, 1.0)}, glass, out);
        const double lap = 0.16;
        for (const double s : {-1.0, 1.0})
        {
            const Vec3d cheek = at(s, 0.0, 0.0);
            mid.triangle(put(s * half, face, base - 0.05), put(s * half, face, head),
                         put(s * half, back(head), head), wall, cheek);
            const double               low  = head - (lap * slope) + 0.07;
            const double               high = peak + 0.07;
            const double               run  = face + lap - back(high);
            const std::array<Vec3d, 4> top{put(s * (half + lap), face + lap, low),
                                           put(s * (half + lap), back(low), low),
                                           put(0.0, back(high), high), put(0.0, face + lap, high)};
            const double               rise = std::hypot(half + lap, high - low);
            mid.quad(top[0], top[1], top[2], top[3],
                     {Vec2d(0.0), Vec2d(face + lap - back(low), 0.0), Vec2d(run, rise),
                      Vec2d(0.0, rise)},
                     tiles_, cheek + kUp);
            // Its edge, dark against the wall.
            const Vec3d drop = kUp * -0.13;
            mid.quad(top[0], top[3], top[3] + drop, top[0] + drop,
                     paint(f_->timber, Pattern::PLAIN), out);
            mid.quad(top[0], top[1], top[1] + drop, top[0] + drop,
                     paint(f_->timber, Pattern::PLAIN), cheek);
        }
    }

    /// A timber balcony across a wall, its rail boarded in, often with geraniums along it.
    void balcony()
    {
        const int       side  = f_->balconySide;
        const Vec3d     n     = kSides.at(static_cast<std::size_t>(side));
        const Vec3d     along = glm::cross(kUp, n);
        const double    out   = outOf(side);
        const double    half  = f_->balconyShare * halfWidthOf(side);
        const double    deep  = b_->use == BuildingUse::HALL ? 1.0 : 1.2;
        const double    y     = (f_->balconyStorey * b_->storeyHeightM) - 0.05;
        const Vec3d     size  = glm::abs(along) * half;
        const Vec3d     depth = glm::abs(n) * (0.5 * deep);
        const auto      wood  = paint(f_->timber, Pattern::FRETWORK, 2, b_->seed % 32U);
        const auto      plain = paint(f_->timber, Pattern::BOARDS, 2);
        TownMeshWriter& mid   = levels_->mid;
        mid.box((n * (out + (0.5 * deep))) + (kUp * (y - 0.08)), size + depth + (kUp * 0.08), plain,
                kAllFaces);
        const Vec3d edge = n * (out + deep);
        const auto  rail = [&](const Vec3d& a, const Vec3d& b, const Vec3d& facing) {
            const Vec3d                low  = kUp * (y + 0.06);
            const Vec3d                high = kUp * (y + 0.95);
            const double               wide = glm::distance(a, b);
            const std::array<Vec2d, 4> uv{Vec2d(0.0), Vec2d(wide, 0.0), Vec2d(wide, 0.89),
                                          Vec2d(0.0, 0.89)};
            mid.quad(a + low, b + low, b + high, a + high, uv, wood, facing);
            mid.quad(a + low, b + low, b + high, a + high, uv, wood, -facing);
            mid.bar(a + high, b + high, 0.05, 0.035, plain, kUp, true);
        };
        const Vec3d l = along * -half;
        const Vec3d r = along * half;
        rail(edge + l, edge + r, n);
        rail((n * out) + l, edge + l, -along);
        rail((n * out) + r, edge + r, along);
        if (f_->flowers || random_.uniform() < 0.4)
        {
            mid.box(edge + (n * 0.12) + (kUp * (y + 0.93)),
                    (size * 0.94) + (glm::abs(n) * 0.13) + (kUp * 0.16),
                    paint(kGeranium, Pattern::FLOWERS, 1, b_->seed % 32U), kAllFaces);
        }
        // Brackets under it, and posts up to the roof where that comes out over it.
        const int  posts = std::max(2, static_cast<int>(half / 1.3));
        const bool reach = isGable(side) && verge_ > deep - 0.35;
        for (int i = 0; i <= posts; ++i)
        {
            const double x = std::lerp(-half + 0.08, half - 0.08, static_cast<double>(i) / posts);
            const Vec3d  p = along * x;
            levels_->fine.bar(p + (n * (out + 0.02)) + (kUp * (y - 0.95)),
                              p + (n * (out + deep - 0.15)) + (kUp * (y - 0.18)), 0.05, 0.06, plain,
                              along);
            const double under = roofTop(x) - kRoofThickM;
            if (reach)
            {
                levels_->fine.bar(p + edge + (kUp * y), p + edge + (kUp * under), 0.05, 0.05, plain,
                                  along);
            }
        }
    }

    /// Steps up to the door (which the shader draws), where the floor is above the street.
    void doorstep()
    {
        const int    side  = b_->frontSide;
        const Vec3d  n     = kSides.at(static_cast<std::size_t>(side));
        const Vec3d  along = glm::cross(kUp, n);
        const double down  = -0.5 * (f_->ground.at(static_cast<std::size_t>((side + 1) % 4)) +
                                     f_->ground.at(static_cast<std::size_t>(side)));
        if (b_->use == BuildingUse::BARN || b_->use == BuildingUse::BOATHOUSE || down < 0.08 ||
            down > 1.2)
        {
            return;
        }
        const int    steps = std::max(1, static_cast<int>(std::lround(down / 0.17)));
        const double x     = doorX_ - halfWidthOf(side);
        for (int i = 0; i < steps; ++i)
        {
            const double y    = -down * (i + 0.5) / steps;
            const double deep = 0.28 * (i + 1);
            levels_->fine.box((along * x) + (n * (outOf(side) + (0.5 * deep))) + (kUp * (y - 0.5)),
                              (glm::abs(along) * 0.75) + (glm::abs(n) * (0.5 * deep)) +
                                  (kUp * (0.5 + (0.5 * down / steps))),
                              masonry(kDressedStone, Stonework::COPING));
        }
    }

    /// The church's east end: five sides of an octagon under a cone of slates.
    void apse()
    {
        const int       end    = f_->apseSide;
        const Vec3d     n      = kSides.at(static_cast<std::size_t>(end));
        const Vec3d     along  = glm::cross(kUp, n);
        const double    radius = 0.78 * halfWidthOf(end);
        const double    top    = 0.8 * wall_;
        const double    peak   = top + (1.25 * radius);
        const Vec3d     centre = n * outOf(end);
        TownMeshWriter& mid    = levels_->mid;
        const auto      rim    = [&](double angle, double r) {
            return centre + (along * (-std::cos(angle) * r)) + (n * (std::sin(angle) * r));
        };
        for (int i = 0; i < 5; ++i)
        {
            const double a0     = kPi * i / 5.0;
            const double a1     = kPi * (i + 1) / 5.0;
            const Vec3d  p      = rim(a0, radius);
            const Vec3d  q      = rim(a1, radius);
            const Vec3d  out    = rim(0.5 * (a0 + a1), 1.0) - centre;
            const double width  = glm::distance(p, q);
            FacadeRecord facade = record(end);
            facade.size         = Vec4f(width, top, b_->storeyHeightM, 0.0F);
            facade.bays         = Vec4f(1.0F, 3.0F, 0.5 * width, 0.42F);
            facade.seed.w       = 0.4F;
            facade.wall.w       = 3.1F;
            facade.ground       = Vec4f(-0.3F, -0.3F, -1.0F, facade.ground.w);
            const auto put      = [&](TownMeshWriter& writer, std::vector<FacadeRecord>& facades) {
                const auto material =
                    town_material::kFacade | (static_cast<std::uint32_t>(facades.size()) << 4U);
                facades.push_back(facade);
                writer.quad(p + (kUp * -b_->foundation), q + (kUp * -b_->foundation),
                            q + (kUp * top), p + (kUp * top),
                            {Vec2d(0.0, -b_->foundation), Vec2d(width, -b_->foundation),
                             Vec2d(width, top), Vec2d(0.0, top)},
                            material, out);
                writer.triangle(rim(a0, radius + 0.35) + (kUp * (top - 0.1)),
                                rim(a1, radius + 0.35) + (kUp * (top - 0.1)), centre + (kUp * peak),
                                tiles_, out + kUp);
            };
            put(mid, *levels_->midFacades);
            put(levels_->far, *levels_->farFacades);
        }
    }

    /// What crowns a tower: its string courses, and the spire.
    void writeSpire()
    {
        const double half   = b_->halfSize.x;
        const double storey = b_->storeyHeightM;
        const auto   stone  = masonry(kDressedStone, Stonework::COPING, 2);
        const double tall   = f_->spireM;
        const auto   both   = [&](const auto& write) {
            write(levels_->mid);
            write(levels_->far);
        };
        both([&](TownMeshWriter& w) {
            for (const double y : {(b_->storeys - 2) * storey, (b_->storeys - 1) * storey, wall_})
            {
                w.box(kUp * y, Vec3d(half + 0.13, 0.13, half + 0.13), stone, kAllFaces);
            }
        });
        const double base = wall_ + 0.13;
        if (f_->spire == SpireKind::ONION)
        {
            const double               s = half;
            const std::array<Vec2d, 9> onion{
                Vec2d(1.12 * s, -0.1), Vec2d(0.80 * s, 0.55),        Vec2d(0.78 * s, 0.95),
                Vec2d(1.02 * s, 1.75), Vec2d(0.98 * s, 2.7),         Vec2d(0.62 * s, 3.9),
                Vec2d(0.24 * s, 5.0),  Vec2d(0.10 * s, 0.86 * tall), Vec2d(0.0, tall)};
            both([&](TownMeshWriter& w) { w.turned(kUp * base, onion, 12, tiles_, kPi / 12.0); });
        }
        else if (f_->spire == SpireKind::TENT)
        {
            const double e = half + 0.4;
            both([&](TownMeshWriter& w) {
                for (const Vec3d& n : kSides)
                {
                    const Vec3d along = glm::cross(kUp, n);
                    w.triangle((n * e) - (along * e) + (kUp * (base - 0.05)),
                               (n * e) + (along * e) + (kUp * (base - 0.05)), kUp * (base + tall),
                               tiles_, n + kUp);
                }
            });
        }
        else
        {
            // Four gables, and out of the roofs behind them a needle of eight sides.
            const double gable = 1.25 * half;
            const double e     = half + 0.1;
            both([&](TownMeshWriter& w) {
                for (const Vec3d& n : kSides)
                {
                    const Vec3d along = glm::cross(kUp, n);
                    const Vec3d apex  = (n * e) + (kUp * (base + gable));
                    const Vec3d crown = kUp * (base + gable);
                    w.triangle((n * half) - (along * half) + (kUp * base),
                               (n * half) + (along * half) + (kUp * base),
                               (n * half) + (kUp * (base + gable - 0.1)), paint(f_->wall * 0.95F),
                               n);
                    for (const double s : {-1.0, 1.0})
                    {
                        w.triangle((n * e) + (along * (s * e)) + (kUp * base), apex, crown, tiles_,
                                   kUp + (along * s));
                    }
                }
                const std::array<Vec2d, 4> needle{Vec2d(0.93 * half, 0.32 * gable),
                                                  Vec2d(0.60 * half, 1.25 * gable),
                                                  Vec2d(0.045, 0.985 * tall), Vec2d(0.0, tall)};
                w.turned(kUp * base, needle, 8, tiles_, kPi / 8.0);
            });
        }
        // The ball and the cross.
        const double               top = base + tall;
        const std::array<Vec2d, 5> ball{Vec2d(0.0, -0.05), Vec2d(0.2, 0.08), Vec2d(0.2, 0.3),
                                        Vec2d(0.06, 0.44), Vec2d(0.0, 0.46)};
        const auto                 gilt = paint(Vec3f(0.42F, 0.27F, 0.07F), Pattern::PLAIN, 13);
        levels_->mid.turned(kUp * (top - 0.1), ball, 8, gilt);
        levels_->mid.box(kUp * (top + 0.95), Vec3d(0.04, 0.65, 0.04), gilt);
        levels_->mid.box(kUp * (top + 1.15), Vec3d(0.34, 0.04, 0.04), gilt, kAllFaces);
    }

    Levels*         levels_;
    const Building* b_;
    const Finish*   f_;
    unsigned        blind_ = 0;  // the sides built against, bit by bit
    SplitMix64      random_;
    double          wall_     = 0.0;
    double          pitch_    = 1.0;
    double          long_     = 1.0;  // half the footprint along the ridge
    double          wide_     = 1.0;  // and across it
    std::uint32_t   tiles_    = 0;
    double          hipHalf_  = 0.0;  // half the width of the hips at their eaves
    double          hipDepth_ = 0.0;  // how far they reach back to the ridge
    double          verge_    = 0.0;
    double          doorX_    = 0.0;  // along the front wall, from its left end
};

// ---- Furniture ----------------------------------------------------------------------------------

void writeBoat(Levels& levels, SplitMix64& random)
{
    struct Station
    {
        double z    = 0.0;
        double half = 0.0;
        double keel = 0.0;
    };
    const std::array<Station, 7> hull{{{.z = -2.15, .half = 0.46, .keel = 0.10},
                                       {.z = -1.3, .half = 0.66, .keel = 0.02},
                                       {.z = -0.2, .half = 0.74, .keel = 0.0},
                                       {.z = 0.8, .half = 0.66, .keel = 0.0},
                                       {.z = 1.6, .half = 0.44, .keel = 0.04},
                                       {.z = 2.1, .half = 0.21, .keel = 0.14},
                                       {.z = 2.42, .half = 0.015, .keel = 0.34}}};
    const Vec3f                  outside = pick(kBoatPaints, random);
    const auto                   paintIt = paint(outside, Pattern::PLAIN, 8);
    const auto                   inside  = paint(Vec3f(0.17F, 0.095F, 0.045F), Pattern::BOARDS, 6);
    const auto                   top     = [](double z) { return 0.46 + (0.045 * z * z); };
    const auto                   gunwale = [&](const Station& s, double side) {
        return Vec3d(side * s.half, top(s.z), s.z);
    };
    const auto bilge = [](const Station& s, double side) {
        return Vec3d(side * 0.72 * s.half, s.keel + 0.1, s.z);
    };
    const auto      keel = [](const Station& s) { return Vec3d(0.0, s.keel, s.z); };
    TownMeshWriter& mid  = levels.mid;
    for (std::size_t i = 0; i + 1 < hull.size(); ++i)
    {
        const Station& s = hull.at(i);
        const Station& t = hull.at(i + 1);
        for (const double side : {-1.0, 1.0})
        {
            const Vec3d out(side, 0.0, 0.0);
            const Vec3d in = kUp * 0.03;
            mid.quad(bilge(s, side), bilge(t, side), gunwale(t, side), gunwale(s, side), paintIt,
                     out);
            mid.quad(keel(s), keel(t), bilge(t, side), bilge(s, side), paintIt, out - kUp);
            mid.quad(bilge(s, side) + in, bilge(t, side) + in, gunwale(t, side), gunwale(s, side),
                     inside, kUp - out);
            mid.quad(keel(s) + in, keel(t) + in, bilge(t, side) + in, bilge(s, side) + in, inside,
                     kUp);
            levels.fine.bar(gunwale(s, side), gunwale(t, side), 0.035, 0.03, inside, kUp);
        }
    }
    const Station&             stern = hull.front();
    const std::array<Vec3d, 5> transom{keel(stern), bilge(stern, 1.0), gunwale(stern, 1.0),
                                       gunwale(stern, -1.0), bilge(stern, -1.0)};
    const std::array<Vec2d, 5> flat{};
    mid.polygon(transom, flat, paintIt, Vec3d(0.0, 0.0, -1.0));
    mid.polygon(transom, flat, inside, Vec3d(0.0, 0.0, 1.0));
    for (const double z : {-1.35, -0.1, 1.1})
    {
        mid.box(Vec3d(0.0, 0.36, z), Vec3d(z > 0.5 ? 0.55 : 0.66, 0.02, 0.13), inside);
    }
    const auto oar = paint(Vec3f(0.24F, 0.16F, 0.085F), Pattern::PLAIN, 4);
    levels.fine.bar(Vec3d(-0.2, 0.42, -1.6), Vec3d(-0.32, 0.44, 1.3), 0.022, 0.022, oar, kUp);
    levels.fine.bar(Vec3d(0.15, 0.42, -1.7), Vec3d(0.28, 0.44, 1.2), 0.022, 0.022, oar, kUp);
}

void writeWheel(TownMeshWriter& writer, const Vec3d& hub, double radius, std::uint32_t material)
{
    constexpr int kSpokes = 14;
    for (int i = 0; i < kSpokes; ++i)
    {
        const double a0 = 2.0 * kPi * i / kSpokes;
        const double a1 = 2.0 * kPi * (i + 1) / kSpokes;
        const Vec3d  p  = hub + (Vec3d(std::cos(a0), std::sin(a0), 0.0) * radius);
        const Vec3d  q  = hub + (Vec3d(std::cos(a1), std::sin(a1), 0.0) * radius);
        writer.bar(p, q, 0.018, 0.018, material, Vec3d(0.0, 0.0, 1.0));
        if (i % 2 == 0)
        {
            writer.bar(hub, p, 0.004, 0.004, material, Vec3d(0.0, 0.0, 1.0));
        }
    }
}

void writeBicycle(TownMeshWriter& w, SplitMix64& random)
{
    const std::array<Vec3f, 4> colours{{Vec3f(0.035F, 0.040F, 0.045F), Vec3f(0.050F, 0.11F, 0.13F),
                                        Vec3f(0.21F, 0.035F, 0.030F), Vec3f(0.30F, 0.29F, 0.26F)}};
    const auto                 frame = paint(pick(colours, random), Pattern::PLAIN, 9);
    const auto                 tyre  = paint(kIron, Pattern::PLAIN, 3);
    const Vec3d                side(0.0, 0.0, 1.0);
    const Vec3d                back(-0.52, 0.34, 0.0);
    const Vec3d                fore(0.52, 0.34, 0.0);
    const Vec3d                pedals(-0.08, 0.28, 0.0);
    const Vec3d                seat(-0.22, 0.82, 0.0);
    const Vec3d                head(0.36, 0.86, 0.0);
    writeWheel(w, back, 0.33, tyre);
    writeWheel(w, fore, 0.33, tyre);
    for (const auto& [a, b] : std::array<std::pair<Vec3d, Vec3d>, 6>{{{back, pedals},
                                                                      {pedals, seat},
                                                                      {back, seat},
                                                                      {seat, head},
                                                                      {pedals, head},
                                                                      {head, fore}}})
    {
        w.bar(a, b, 0.016, 0.016, frame, side);
    }
    w.bar(head, head + Vec3d(-0.05, 0.16, 0.0), 0.014, 0.014, tyre, side);
    w.bar(head + Vec3d(-0.05, 0.16, -0.24), head + Vec3d(-0.05, 0.16, 0.24), 0.014, 0.014, tyre,
          kUp, true);
    w.box(seat + Vec3d(-0.02, 0.09, 0.0), Vec3d(0.13, 0.03, 0.07), tyre, 0);
}

void writeLaundry(TownMeshWriter& w, SplitMix64& random)
{
    const auto post = paint(kOldWood, Pattern::PLAIN);
    for (const double x : {-2.3, 2.3})
    {
        w.box(Vec3d(x, 0.95, 0.0), Vec3d(0.045, 0.95, 0.045), post);
        w.box(Vec3d(x, 1.86, 0.0), Vec3d(0.03, 0.03, 0.4), post, 0);
    }
    for (const double z : {-0.35, 0.35})
    {
        w.bar(Vec3d(-2.3, 1.88, z), Vec3d(2.3, 1.88, z), 0.006, 0.006, paint(Vec3f(0.4F)), kUp);
        double x = -2.1;
        while (x < 1.7)
        {
            const double wide = random.uniform(0.35, 1.0);
            const double tall = random.uniform(0.45, 1.2);
            const double blow = random.uniform(-0.08, 0.14);
            const double gap  = random.uniform(0.05, 0.4);
            const auto   sort = paint(pick(kCloths, random), Pattern::CLOTH, 1);
            if (x + wide > 2.15)
            {
                break;
            }
            const Vec3d a(x, 1.88, z);
            const Vec3d b(x + wide, 1.88, z);
            const Vec3d down(0.0, -tall, blow);
            for (const double face : {-1.0, 1.0})
            {
                w.quad(a, b, b + down, a + down, sort, Vec3d(0.0, 0.0, face));
            }
            x += wide + gap;
        }
    }
}

void writeFountain(Levels& levels)
{
    // Eight-sided, with a column in the middle that carries four spouts.
    const auto                 stone = masonry(kDressedStone * 0.8F, Stonework::COPING, 5);
    const auto                 water = paint(Vec3f(0.018F, 0.035F, 0.038F), Pattern::WATER, 15);
    const std::array<Vec2d, 6> basin{Vec2d(2.25, -0.4), Vec2d(2.25, 0.16), Vec2d(2.05, 0.16),
                                     Vec2d(2.05, 0.74), Vec2d(2.14, 0.76), Vec2d(2.14, 0.88)};
    levels.mid.turned(Vec3d(0.0), basin, 8, stone, kPi / 8.0);
    const std::array<Vec2d, 2> rim{Vec2d(2.14, 0.88), Vec2d(1.80, 0.88)};
    levels.mid.turned(Vec3d(0.0), rim, 8, stone, kPi / 8.0);
    const auto corner = [](int i, double r, double y) {
        const double a = (kPi / 8.0) + (2.0 * kPi * i / 8.0);
        return Vec3d(r * std::cos(a), y, r * std::sin(a));
    };
    for (int i = 0; i < 8; ++i)
    {
        const Vec3d p = corner(i, 1.80, 0.0);
        const Vec3d q = corner(i + 1, 1.80, 0.0);
        levels.mid.quad(p + (kUp * 0.5), q + (kUp * 0.5), q + (kUp * 0.88), p + (kUp * 0.88), stone,
                        -(p + q));
        levels.mid.triangle(kUp * 0.7, p + (kUp * 0.7), q + (kUp * 0.7), water, kUp);
    }
    const std::array<Vec2d, 9> column{Vec2d(0.42, 0.3),  Vec2d(0.42, 0.95), Vec2d(0.26, 1.1),
                                      Vec2d(0.22, 2.25), Vec2d(0.34, 2.4),  Vec2d(0.34, 2.55),
                                      Vec2d(0.16, 2.7),  Vec2d(0.2, 3.05),  Vec2d(0.0, 3.35)};
    levels.mid.turned(Vec3d(0.0), column, 10, stone);
    const auto iron = paint(kIron, Pattern::PLAIN, 8);
    for (const Vec3d& n : kSides)
    {
        levels.fine.bar((n * 0.2) + (kUp * 1.75), (n * 0.85) + (kUp * 1.68), 0.025, 0.025, iron,
                        kUp, true);
        levels.fine.bar((n * 0.84) + (kUp * 1.66), (n * 0.98) + (kUp * 0.72), 0.014, 0.014,
                        paint(Vec3f(0.25F, 0.28F, 0.30F), Pattern::PLAIN, 14), glm::cross(kUp, n));
    }
}

void writeFurniture(Levels& levels, const Furniture& item, SplitMix64& random)
{
    TownMeshWriter& fine = levels.fine;
    TownMeshWriter& mid  = levels.mid;
    const auto      iron = paint(kIron, Pattern::PLAIN, 7);
    const auto      wood = paint(kOldWood, Pattern::BOARDS, 2);
    switch (item.kind)
    {
        case FurnitureKind::LAMP:
        {
            const std::array<Vec2d, 7> post{Vec2d(0.13, 0.0),  Vec2d(0.13, 0.25), Vec2d(0.07, 0.45),
                                            Vec2d(0.045, 1.2), Vec2d(0.04, 3.1),  Vec2d(0.09, 3.16),
                                            Vec2d(0.03, 3.3)};
            fine.turned(Vec3d(0.0), post, 8, iron);
            const auto                 glass = paint(Vec3f(0.50F, 0.46F, 0.38F), Pattern::LAMP);
            const std::array<Vec2d, 2> lantern{Vec2d(0.12, 3.3), Vec2d(0.20, 3.74)};
            fine.turned(Vec3d(0.0), lantern, 6, glass);
            const std::array<Vec2d, 4> cap{Vec2d(0.25, 3.72), Vec2d(0.12, 3.90), Vec2d(0.04, 3.95),
                                           Vec2d(0.0, 4.10)};
            fine.turned(Vec3d(0.0), cap, 6, iron);
            break;
        }
        case FurnitureKind::BENCH:
            for (const double z : {-0.13, 0.02, 0.17})
            {
                fine.box(Vec3d(0.0, 0.45, z), Vec3d(0.85, 0.02, 0.06), wood);
            }
            for (const double y : {0.62, 0.80})
            {
                fine.box(Vec3d(0.0, y, -0.24), Vec3d(0.85, 0.06, 0.02), wood, 0);
            }
            for (const double x : {-0.68, 0.68})
            {
                fine.box(Vec3d(x, 0.21, 0.02), Vec3d(0.03, 0.22, 0.17), iron);
                fine.bar(Vec3d(x, 0.4, -0.2), Vec3d(x, 0.88, -0.27), 0.025, 0.025, iron,
                         Vec3d(0.0, 0.0, 1.0));
            }
            break;
        case FurnitureKind::PLANTER:
            fine.box(Vec3d(0.0, 0.25, 0.0), Vec3d(0.6, 0.25, 0.28), wood);
            fine.box(Vec3d(0.0, 0.62, 0.0), Vec3d(0.58, 0.17, 0.3),
                     paint(kGeranium, Pattern::FLOWERS, 1, 7), 0);
            break;
        case FurnitureKind::FOUNTAIN:
            writeFountain(levels);
            break;
        case FurnitureKind::STALL:
        {
            const std::array<Vec3f, 3> colours{{Vec3f(0.25F, 0.06F, 0.045F),
                                                Vec3f(0.08F, 0.14F, 0.09F),
                                                Vec3f(0.36F, 0.30F, 0.20F)}};
            const auto                 cloth = paint(pick(colours, random), Pattern::STRIPES);
            fine.box(Vec3d(0.0, 0.42, 0.0), Vec3d(1.2, 0.42, 0.42), wood);
            const std::array<Vec3f, 5> wares{
                {Vec3f(0.33F, 0.10F, 0.03F), Vec3f(0.16F, 0.21F, 0.05F), Vec3f(0.34F, 0.25F, 0.05F),
                 Vec3f(0.27F, 0.035F, 0.028F), Vec3f(0.26F, 0.19F, 0.11F)}};
            for (int i = 0; i < 5; ++i)
            {
                fine.box(
                    Vec3d(-0.92 + (0.46 * i), 0.9, 0.0), Vec3d(0.2, 0.09, 0.3),
                    paint(pick(wares, random), Pattern::FLOWERS, 3, static_cast<std::uint32_t>(i)));
            }
            for (const double x : {-1.15, 1.15})
            {
                for (const double z : {-0.7, 0.6})
                {
                    fine.box(Vec3d(x, 1.15, z), Vec3d(0.035, 1.15, 0.035), wood);
                }
            }
            const Vec3d a(-1.35, 2.2, 0.85);
            const Vec3d b(1.35, 2.2, 0.85);
            const Vec3d c(1.35, 2.55, -0.85);
            const Vec3d d(-1.35, 2.55, -0.85);
            mid.quad(a, b, c, d, cloth, kUp);
            mid.quad(a, b, c, d, cloth, -kUp);
            mid.quad(a, b, b - (kUp * 0.22), a - (kUp * 0.22), cloth, Vec3d(0.0, 0.0, 1.0));
            break;
        }
        case FurnitureKind::ROWING_BOAT:
            writeBoat(levels, random);
            break;
        case FurnitureKind::BICYCLE:
            writeBicycle(fine, random);
            break;
        case FurnitureKind::LAUNDRY:
            writeLaundry(fine, random);
            break;
        case FurnitureKind::PARASOL:
        {
            const std::array<Vec3f, 3> colours{{Vec3f(0.46F, 0.42F, 0.33F),
                                                Vec3f(0.42F, 0.38F, 0.28F),
                                                Vec3f(0.22F, 0.065F, 0.045F)}};
            const auto                 cloth = paint(pick(colours, random), Pattern::CLOTH, 1);
            fine.box(Vec3d(0.0, 1.2, 0.0), Vec3d(0.025, 1.2, 0.025), wood);
            for (int i = 0; i < 8; ++i)
            {
                const double a0 = kPi * i / 4.0;
                const double a1 = kPi * (i + 1) / 4.0;
                const Vec3d  p(1.35 * std::cos(a0), 2.05, 1.35 * std::sin(a0));
                const Vec3d  q(1.35 * std::cos(a1), 2.05, 1.35 * std::sin(a1));
                mid.triangle(p, q, kUp * 2.5, cloth, kUp);
                mid.triangle(p, q, kUp * 2.5, cloth, -kUp);
            }
            break;
        }
        case FurnitureKind::HANDCART:
            fine.box(Vec3d(0.0, 0.62, 0.0), Vec3d(0.62, 0.03, 0.4), wood, 0);
            for (const double z : {-0.4, 0.4})
            {
                fine.box(Vec3d(0.0, 0.76, z), Vec3d(0.62, 0.13, 0.02), wood, 0);
                fine.bar(Vec3d(0.55, 0.66, z), Vec3d(1.5, 0.12, z * 0.7), 0.025, 0.025, wood, kUp);
                writeWheel(fine, Vec3d(-0.1, 0.36, z * 1.2), 0.35, wood);
            }
            break;
        case FurnitureKind::WOODPILE:
            mid.box(Vec3d(0.0, 0.62, 0.0), Vec3d(1.6, 0.62, 0.3),
                    paint(Vec3f(0.25F, 0.165F, 0.085F), Pattern::LOG_ENDS, 1));
            mid.box(Vec3d(0.0, 1.3, 0.02), Vec3d(1.75, 0.03, 0.4), paint(kOldWood, Pattern::BOARDS),
                    0);
            break;
        case FurnitureKind::VEGETABLES:
            mid.box(Vec3d(0.0, -0.1, 0.0), Vec3d(1.9, 0.18, 1.3), paint(kSoil));
            for (int i = 0; i < 4; ++i)
            {
                const double tall = random.uniform(0.08, 0.34);
                const double tone = random.uniform(0.7, 1.5);
                mid.box(Vec3d(0.0, 0.08 + tall, -0.96 + (0.64 * i)), Vec3d(1.75, tall, 0.2),
                        paint(kVine * static_cast<float>(tone), Pattern::FOLIAGE, 1,
                              static_cast<std::uint32_t>(i)));
            }
            break;
    }
}

// ---- What stands on the plan
// ----------------------------------------------------------------------

/// A point of the plan with its height, for writers that place plan coordinates.
Vec3d raised(const Vec2d& p, double height)
{
    return {p.x, p.y, height};
}

std::uint32_t coverMaterial(TopCover cover)
{
    switch (cover)
    {
        case TopCover::COBBLES:
            return masonry(kWallStone, Stonework::COBBLES);
        case TopCover::FLAGSTONES:
            return masonry(kDressedStone, Stonework::FLAGSTONES);
        case TopCover::GRAVEL:
            return masonry(kWallStone, Stonework::COBBLES);
        case TopCover::GRASS:
            break;
    }
    return town_material::kGround;
}

void writeMasonry(Levels& levels, const Masonry& m)
{
    const double length = glm::distance(m.from, m.to);
    if (length < 0.05)
    {
        return;
    }
    const Vec2d dir   = (m.to - m.from) / length;
    const Vec2d in    = quarterTurn(dir);
    const Vec3d front = raised(-in, 0.0);
    const auto  seed  = static_cast<std::uint32_t>(std::abs(m.from.x * 7.0)) % 32U;
    const auto  stone = masonry(kWallStone, Stonework::RUBBLE, 6, seed);
    const auto  slab  = masonry(kDressedStone * 0.85F, Stonework::COPING, 5, seed);
    // The courses run on from one piece to the next: measured along the plan, not along the piece.
    const double start = std::abs(dir.y) >= std::abs(dir.x) ? m.from.y / dir.y : m.from.x / dir.x;
    const double thick = std::min(0.42, m.farM - m.nearM);
    const auto   at    = [&](double s, double off, double height) {
        return raised(m.from + (dir * (s * length)) + (in * off), height);
    };
    const double top0 = m.topFrom + m.parapetM;
    const double top1 = m.topTo + m.parapetM;
    const auto   face = [&](TownMeshWriter& w, double off, double low0, double low1,
                            const Vec3d& facing) {
        w.quad(at(0.0, off, low0), at(1.0, off, low1), at(1.0, off, top1), at(0.0, off, top0),
               {Vec2d(start, low0), Vec2d(start + length, low1), Vec2d(start + length, top1),
                Vec2d(start, top0)},
               stone, facing);
    };
    const auto fill = [&](TownMeshWriter& w) {
        w.quad(at(0.0, m.nearM + (0.5 * thick), m.topFrom),
               at(1.0, m.nearM + (0.5 * thick), m.topTo), at(1.0, m.farM, m.topTo - 0.04),
               at(0.0, m.farM, m.topFrom - 0.04), coverMaterial(m.cover), kPlanUp);
    };
    face(levels.mid, m.nearM, m.footFrom, m.footTo, front);
    fill(levels.mid);
    if (std::max(m.topFrom - m.footFrom, m.topTo - m.footTo) > 3.4)
    {
        face(levels.far, m.nearM, m.footFrom, m.footTo, front);
        fill(levels.far);
    }
    if (m.parapetM > 0.0)
    {
        face(levels.mid, m.nearM + thick, m.topFrom - 0.1, m.topTo - 0.1, -front);
    }
    // Its ends, for where the wall stops.
    for (const double s : {0.0, 1.0})
    {
        const double low  = s < 0.5 ? m.footFrom : m.footTo;
        const double high = s < 0.5 ? m.topFrom : m.topTo;
        const double cap  = s < 0.5 ? top0 : top1;
        const Vec3d  out  = raised(dir * (s < 0.5 ? -1.0 : 1.0), 0.0);
        levels.mid.quad(at(s, m.nearM, low), at(s, m.farM, low), at(s, m.farM, high - 0.16),
                        at(s, m.nearM, high),
                        {Vec2d(0.0, low), Vec2d(m.farM - m.nearM, low),
                         Vec2d(m.farM - m.nearM, high), Vec2d(0.0, high)},
                        stone, out);
        if (m.parapetM > 0.0)
        {
            levels.mid.quad(at(s, m.nearM, high), at(s, m.nearM + thick, high),
                            at(s, m.nearM + thick, cap), at(s, m.nearM, cap), stone, out);
        }
    }
    // The coping: slabs a little wider than the wall.
    const double low  = m.nearM - 0.05;
    const double wide = m.nearM + thick + (m.parapetM > 0.0 ? 0.05 : 0.0);
    const double high = 0.11;
    levels.mid.quad(at(0.0, low, top0 + high), at(1.0, low, top1 + high),
                    at(1.0, wide, top1 + high), at(0.0, wide, top0 + high),
                    {Vec2d(start, 0.0), Vec2d(start + length, 0.0),
                     Vec2d(start + length, wide - low), Vec2d(start, wide - low)},
                    slab, kPlanUp);
    levels.mid.quad(at(0.0, low, top0), at(1.0, low, top1), at(1.0, low, top1 + high),
                    at(0.0, low, top0 + high),
                    {Vec2d(start, 0.0), Vec2d(start + length, 0.0), Vec2d(start + length, high),
                     Vec2d(start, high)},
                    slab, front);
    levels.mid.quad(at(0.0, wide, top0 - 0.02), at(1.0, wide, top1 - 0.02),
                    at(1.0, wide, top1 + high), at(0.0, wide, top0 + high),
                    {Vec2d(start, 0.0), Vec2d(start + length, 0.0), Vec2d(start + length, high),
                     Vec2d(start, high)},
                    slab, -front);
}

void writeStairs(Levels& levels, const Stairs& s)
{
    const double length = glm::distance(s.from, s.to);
    const double rise   = s.highM - s.lowM;
    if (length < 0.1)
    {
        return;
    }
    const Vec2d dir   = (s.to - s.from) / length;
    const Vec2d side  = quarterTurn(dir) * s.halfWidth;
    const auto  stone = masonry(kDressedStone * 0.9F, Stonework::COPING, 4);
    const auto  slope = masonry(kDressedStone * 0.9F, Stonework::STEPS, 4);
    const Vec3d up3   = kPlanUp;
    const auto  at    = [&](double t, double across, double height) {
        return raised(s.from + (dir * (t * length)) + (side * across), height);
    };
    // Seen from afar, a slope with lines across it.
    levels.mid.quad(at(0.0, -1.0, s.lowM - 0.03), at(0.0, 1.0, s.lowM - 0.03),
                    at(1.0, 1.0, s.highM - 0.03), at(1.0, -1.0, s.highM - 0.03),
                    {Vec2d(0.0), Vec2d(2.0 * s.halfWidth, 0.0), Vec2d(2.0 * s.halfWidth, length),
                     Vec2d(0.0, length)},
                    slope, up3);
    const int steps = std::max(1, static_cast<int>(std::lround(std::abs(rise) / 0.165)));
    for (int i = 0; i < steps; ++i)
    {
        const double t0 = static_cast<double>(i) / steps;
        const double t1 = static_cast<double>(i + 1) / steps;
        const double y0 = std::lerp(s.lowM, s.highM, t0);
        const double y1 = std::lerp(s.lowM, s.highM, t1);
        levels.fine.quad(at(t0, -1.0, y1), at(t0, 1.0, y1), at(t1 + (0.02 / length), 1.0, y1),
                         at(t1 + (0.02 / length), -1.0, y1), stone, up3);
        levels.fine.quad(at(t0, -1.0, y0 - 0.05), at(t0, 1.0, y0 - 0.05), at(t0, 1.0, y1),
                         at(t0, -1.0, y1), stone, raised(-dir, 0.0));
    }
    // Kerbs either side, and a handrail where it is steep.
    for (const double across : {-1.0, 1.0})
    {
        const double out = across * (1.0 + (0.1 / s.halfWidth));
        levels.mid.bar(at(0.0, out, s.lowM - 0.06), at(1.0, out, s.highM - 0.06), 0.11, 0.17, stone,
                       up3, true);
    }
    if (s.halfWidth > 0.8 && rise / length > 0.16)
    {
        const auto   iron = paint(kIron, Pattern::PLAIN, 7);
        const double out  = 1.0 + (0.1 / s.halfWidth);
        levels.fine.bar(at(0.0, out, s.lowM + 1.0), at(1.0, out, s.highM + 1.0), 0.02, 0.02, iron,
                        up3, true);
        const int posts = std::max(1, static_cast<int>(length / 1.8));
        for (int i = 0; i <= posts; ++i)
        {
            const double t = static_cast<double>(i) / posts;
            const double y = std::lerp(s.lowM, s.highM, t);
            levels.fine.bar(at(t, out, y + 0.1), at(t, out, y + 1.0), 0.015, 0.015, iron,
                            raised(dir, 0.0));
        }
    }
}

/// The straight line of a hedge or a fence: places are `s` along it, `off` to its left and `lift`
/// above the ground.
struct FenceLine
{
    Vec2d  from{0.0};
    Vec2d  dir{1.0, 0.0};
    double lengthM    = 0.0;
    double fromHeight = 0.0;
    double toHeight   = 0.0;

    [[nodiscard]] Vec2d side() const { return quarterTurn(dir); }
    [[nodiscard]] Vec3d at(double s, double off, double lift) const
    {
        return raised(from + (dir * s) + (side() * off),
                      std::lerp(fromHeight, toHeight, s / lengthM) + lift);
    }
};

/// A clipped hedge, or a row of vines on their wires: a rounded bank of leaves, `outline` across.
void writeBank(Levels& levels, const FenceLine& line, std::span<const Vec2d> outline,
               std::uint32_t material)
{
    const double length = line.lengthM;
    double       around = 0.0;
    for (std::size_t i = 0; i + 1 < outline.size(); ++i)
    {
        const Vec2d  p    = outline[i];
        const Vec2d  q    = outline[i + 1];
        const double step = glm::distance(p, q);
        const Vec2d  out  = Vec2d(-(q.y - p.y), q.x - p.x);
        levels.mid.quad(line.at(0.0, p.x, p.y), line.at(length, p.x, p.y),
                        line.at(length, q.x, q.y), line.at(0.0, q.x, q.y),
                        {Vec2d(0.0, around), Vec2d(length, around), Vec2d(length, around + step),
                         Vec2d(0.0, around + step)},
                        material, raised(line.side() * out.x, out.y));
        around += step;
    }
    std::array<Vec3d, 6> end{};
    std::array<Vec2d, 6> uv{};
    for (const double s : {0.0, length})
    {
        for (std::size_t i = 0; i < outline.size(); ++i)
        {
            end.at(i) = line.at(s, outline[i].x, outline[i].y);
            uv.at(i)  = outline[i];
        }
        levels.mid.polygon(std::span(end).first(outline.size()),
                           std::span(uv).first(outline.size()), material,
                           raised(line.dir * (s > 0.0 ? 1.0 : -1.0), 0.0));
    }
}

/// A picket fence `h` high: two rails with the pickets on them.
void writePickets(Levels& levels, const FenceLine& line, double h, std::uint32_t wood)
{
    const double length = line.lengthM;
    for (const double y : {0.28, 0.68})
    {
        levels.fine.bar(line.at(0.0, 0.03, y), line.at(length, 0.03, y), 0.02, 0.035, wood,
                        kPlanUp);
    }
    const int pickets = std::max(1, static_cast<int>(length / 0.17));
    for (int i = 0; i < pickets; ++i)
    {
        const double s = length * (i + 0.5) / pickets;
        for (const double face : {-1.0, 1.0})
        {
            const double off = face * 0.012;
            levels.fine.quad(line.at(s - 0.04, off, 0.05), line.at(s + 0.04, off, 0.05),
                             line.at(s + 0.04, off, h), line.at(s - 0.04, off, h), wood,
                             raised(line.side() * face, 0.0));
        }
    }
}

/// Posts with two rails along them, `h` high.
void writeRails(Levels& levels, const FenceLine& line, double h)
{
    const double length = line.lengthM;
    const auto   wood   = paint(kOldWood);
    const int    posts  = std::max(1, static_cast<int>(length / 2.2));
    for (int i = 0; i <= posts; ++i)
    {
        const double s = length * i / posts;
        levels.fine.bar(line.at(s, 0.0, -0.2), line.at(s, 0.0, h + 0.06), 0.05, 0.05, wood,
                        raised(line.dir, 0.0), true);
    }
    for (const double y : {0.45 * h, 0.92 * h})
    {
        levels.fine.bar(line.at(0.0, 0.0, y), line.at(length, 0.0, y), 0.03, 0.05, wood, kPlanUp);
    }
}

void writeBoundary(Levels& levels, const Boundary& b, SplitMix64& random)
{
    const double length = glm::distance(b.from, b.to);
    if (length < 0.1)
    {
        return;
    }
    const FenceLine line{.from       = b.from,
                         .dir        = (b.to - b.from) / length,
                         .lengthM    = length,
                         .fromHeight = b.fromHeight,
                         .toHeight   = b.toHeight};
    const double    tone  = random.uniform(0.8, 1.2);
    const auto      seed  = static_cast<std::uint32_t>(random.next() % 32);
    const auto      leafy = [&](const Vec3f& colour) {
        return paint(colour * static_cast<float>(tone), Pattern::FOLIAGE, 1, seed);
    };
    const double h = b.heightM;
    switch (b.kind)
    {
        case BoundaryKind::HEDGE:
        {
            const double               high = h * random.uniform(0.92, 1.08);
            const std::array<Vec2d, 6> hedge{Vec2d(-0.36, -0.4),       Vec2d(-0.42, 0.62 * high),
                                             Vec2d(-0.24, high),       Vec2d(0.24, high),
                                             Vec2d(0.42, 0.62 * high), Vec2d(0.36, -0.4)};
            writeBank(levels, line, hedge, leafy(kLeaf));
            break;
        }
        case BoundaryKind::VINES:
        {
            const double               low = random.uniform(0.45, 0.65);
            const std::array<Vec2d, 6> vines{Vec2d(-0.16, low),    Vec2d(-0.30, 0.6 * h),
                                             Vec2d(-0.18, h),      Vec2d(0.18, h),
                                             Vec2d(0.30, 0.6 * h), Vec2d(0.16, low)};
            writeBank(levels, line, vines, leafy(kVine));
            for (const double s : evenSteps(0.0, length, 2.75))
            {
                levels.fine.bar(line.at(s, 0.0, -0.2), line.at(s, 0.0, h + 0.15), 0.04, 0.04,
                                paint(kOldWood), raised(line.dir, 0.0));
            }
            break;
        }
        case BoundaryKind::PICKETS:
        {
            const bool grey = random.uniform() < 0.12;
            writePickets(levels, line, h,
                         paint(grey ? Vec3f(0.30F, 0.29F, 0.26F) : kOldWood * 1.2F));
            break;
        }
        case BoundaryKind::RAILS:
            writeRails(levels, line, h);
            break;
    }
}

void writeJetty(Levels& levels, const Jetty& j)
{
    const double length = glm::distance(j.from, j.to);
    const Vec2d  dir    = (j.to - j.from) / std::max(length, 1e-9);
    const Vec2d  side   = quarterTurn(dir) * j.halfWidth;
    const auto   deck   = paint(kOldWood * 1.35F, Pattern::BOARDS, 4);
    const auto   edge   = paint(kOldWood * 0.7F, Pattern::PLAIN, 3);
    const auto   at     = [&](double s, double across, double lift) {
        return raised(j.from + (dir * s) + (side * across), j.deckM + lift);
    };
    levels.mid.quad(at(0.0, -1.0, 0.0), at(length, -1.0, 0.0), at(length, 1.0, 0.0),
                    at(0.0, 1.0, 0.0), deck, kPlanUp);
    levels.mid.quad(at(0.0, -1.0, -0.1), at(length, -1.0, -0.1), at(length, 1.0, -0.1),
                    at(0.0, 1.0, -0.1), edge, -kPlanUp);
    for (const double across : {-1.0, 1.0})
    {
        levels.mid.quad(at(0.0, across, -0.2), at(length, across, -0.2), at(length, across, 0.0),
                        at(0.0, across, 0.0), edge, raised(side * across, 0.0));
        for (const double s : evenSteps(1.6, length, 2.9))
        {
            levels.mid.bar(at(s, across, -2.4), at(s, across, across > 0.0 ? 0.75 : 0.3), 0.075,
                           0.075, edge, raised(dir, 0.0), true);
        }
    }
    levels.mid.quad(at(length, -1.0, -0.2), at(length, 1.0, -0.2), at(length, 1.0, 0.0),
                    at(length, -1.0, 0.0), edge, raised(dir, 0.0));
}

// ---- Putting it together
// --------------------------------------------------------------------------

/// The meshes of one settlement: near ones for each square of its plan, and one for afar.
class PlaceMesher
{
public:
    PlaceMesher(const Settlements& settlements, std::size_t place)
      : all_(&settlements),
        index_(place),
        place_(&settlements.places.at(place)),
        origin_(place_->plane.point(Vec2d(0.0), 0.0))
    {
    }

    void build(std::vector<SettlementMesh>& out)
    {
        std::vector<const Building*> buildings;
        for (const Building& b : all_->buildings)
        {
            if (b.settlement == index_)
            {
                buildings.push_back(&b);
            }
        }
        for (const Building* b : buildings)
        {
            const Frame frame  = frameOf(*place_, b->centre, b->floorHeight, b->angle);
            Levels      levels = levelsAt(b->centre, [this, &frame](const Vec3d& local) {
                return frame.toHabitat(local) - origin_;
            });
            HouseWriter(levels, *b, blindSides(*b, buildings)).write();
        }
        for (std::size_t i = 0; i < all_->furniture.size(); ++i)
        {
            const Furniture& item = all_->furniture[i];
            if (item.settlement != index_)
            {
                continue;
            }
            SplitMix64  random(hashSeed(0xF0421, i));
            const Frame frame  = frameOf(*place_, item.position, item.height, item.angle);
            Levels      levels = levelsAt(item.position, [this, &frame](const Vec3d& local) {
                return frame.toHabitat(local) - origin_;
            });
            writeFurniture(levels, item, random);
        }
        const auto onPlan = [this](const Vec3d& p) {
            return place_->plane.point(Vec2d(p.x, p.y), p.z) - origin_;
        };
        for (const Masonry& m : all_->masonry)
        {
            if (m.settlement == index_)
            {
                Levels levels = levelsAt(m.from, onPlan);
                writeMasonry(levels, m);
            }
        }
        for (const Stairs& s : all_->stairs)
        {
            if (s.settlement == index_)
            {
                Levels levels = levelsAt(s.from, onPlan);
                writeStairs(levels, s);
            }
        }
        for (std::size_t i = 0; i < all_->boundaries.size(); ++i)
        {
            if (all_->boundaries[i].settlement == index_)
            {
                SplitMix64 random(hashSeed(0x4ED6, i));
                Levels     levels = levelsAt(all_->boundaries[i].from, onPlan);
                writeBoundary(levels, all_->boundaries[i], random);
            }
        }
        for (const Jetty& j : all_->jetties)
        {
            if (j.settlement == index_)
            {
                Levels levels = levelsAt(j.from, onPlan);
                writeJetty(levels, j);
            }
        }
        for (auto& [key, cell] : cells_)
        {
            finish(cell.fine, 0.0, kTownFineM, true, out);
            finish(cell.mid, 0.0, kTownMidM, false, out);
        }
        finish(far_, kTownMidM, 1.0e9, false, out);
    }

private:
    struct Cell
    {
        SettlementMesh fine;
        SettlementMesh mid;
    };

    Levels levelsAt(const Vec2d& p, const std::function<Vec3d(const Vec3d&)>& place)
    {
        Cell& cell = cells_[{static_cast<int>(std::floor(p.x / kCellM)),
                             static_cast<int>(std::floor(p.y / kCellM))}];
        return {.fine       = TownMeshWriter(cell.fine.mesh, place),
                .mid        = TownMeshWriter(cell.mid.mesh, place),
                .far        = TownMeshWriter(far_.mesh, place),
                .midFacades = &cell.mid.facades,
                .farFacades = &far_.facades};
    }

    /// The sides of a building that another one stands against, bit by bit.
    static unsigned blindSides(const Building& b, const std::vector<const Building*>& others)
    {
        const Vec2d x(std::cos(b.angle), std::sin(b.angle));
        const Vec2d y     = quarterTurn(x);
        unsigned    blind = 0;
        for (std::size_t side = 0; side < kSides.size(); ++side)
        {
            const Vec3d& n = kSides.at(side);
            const Vec2d  out =
                (x * (n.x * (b.halfSize.x + 0.9))) + (y * (n.z * (b.halfSize.y + 0.9)));
            const Vec2d probe = b.centre + out;
            for (const Building* other : others)
            {
                if (other == &b)
                {
                    continue;
                }
                const Vec2d ox(std::cos(other->angle), std::sin(other->angle));
                const Vec2d d = probe - other->centre;
                if (std::abs(glm::dot(d, ox)) < other->halfSize.x &&
                    std::abs(glm::dot(d, quarterTurn(ox))) < other->halfSize.y &&
                    other->halfSize.x * other->halfSize.y > 14.0)
                {
                    blind |= 1U << side;
                }
            }
        }
        return blind;
    }

    void finish(SettlementMesh& mesh, double nearM, double farM, bool ownCentre,
                std::vector<SettlementMesh>& out) const
    {
        if (mesh.mesh.indices.empty())
        {
            return;
        }
        Vec3f low(std::numeric_limits<float>::max());
        Vec3f high(std::numeric_limits<float>::lowest());
        for (const Vertex& v : mesh.mesh.vertices)
        {
            low  = glm::min(low, v.position);
            high = glm::max(high, v.position);
        }
        mesh.settlement = index_;
        mesh.origin     = origin_;
        mesh.boundsMin  = low;
        mesh.boundsMax  = high;
        mesh.detailed   = true;
        mesh.nearM      = nearM;
        mesh.farM       = farM;
        // The near and the far meshes of a place change over together, all of it at once.
        mesh.lodCentre = ownCentre ? 0.5F * (low + high) : Vec3f(0.0F);
        out.push_back(std::move(mesh));
    }

    const Settlements*                  all_;
    std::size_t                         index_;
    const Settlement*                   place_;
    Vec3d                               origin_;
    std::map<std::pair<int, int>, Cell> cells_;
    SettlementMesh                      far_;
};

}  // namespace

// ---- Materials
// ------------------------------------------------------------------------------------

namespace town_material
{

std::uint32_t packColour(const Vec3f& colour)
{
    const auto channel = [](float value) {
        const float root = std::sqrt(std::clamp(value, 0.0F, 1.0F));
        return static_cast<std::uint32_t>(std::lround(root * 31.0F));
    };
    return channel(colour.x) | (channel(colour.y) << 5U) | (channel(colour.z) << 10U);
}

std::uint32_t paint(const Vec3f& colour, Pattern pattern, int gloss, std::uint32_t seed)
{
    return kPaint | (packColour(colour) << 4U) | (static_cast<std::uint32_t>(pattern) << 19U) |
           (static_cast<std::uint32_t>(std::clamp(gloss, 0, 15)) << 23U) | ((seed & 31U) << 27U);
}

std::uint32_t roof(const Vec3f& colour, RoofCover cover, std::uint32_t seed, double slopeM)
{
    const auto slope = static_cast<std::uint32_t>(std::clamp(std::lround(slopeM / 0.4), 0L, 63L));
    return kRoof | (packColour(colour) << 4U) | (static_cast<std::uint32_t>(cover) << 19U) |
           ((seed & 31U) << 21U) | (slope << 26U);
}

std::uint32_t masonry(const Vec3f& colour, Stonework kind, int moss, std::uint32_t seed)
{
    return kMasonry | (packColour(colour) << 4U) | (static_cast<std::uint32_t>(kind) << 19U) |
           (static_cast<std::uint32_t>(std::clamp(moss, 0, 15)) << 23U) | ((seed & 31U) << 27U);
}

}  // namespace town_material

Vec3f roofColour(std::uint8_t which)
{
    constexpr std::array<Vec3f, 6> kRoofs{
        {Vec3f(0.200F, 0.092F, 0.058F), Vec3f(0.135F, 0.077F, 0.052F),
         Vec3f(0.140F, 0.108F, 0.086F), Vec3f(0.235F, 0.100F, 0.058F),
         Vec3f(0.078F, 0.079F, 0.083F), Vec3f(0.155F, 0.143F, 0.126F)}};
    return kRoofs.at(which % kRoofs.size());
}

void buildTownMeshes(const Settlements& settlements, std::size_t place,
                     std::vector<SettlementMesh>& out)
{
    PlaceMesher(settlements, place).build(out);
}

// ---- Colliders
// ------------------------------------------------------------------------------------

void addTownCollider(const Settlements& settlements, const Building& b, StaticColliders& out)
{
    const Settlement& place = settlements.places.at(b.settlement);
    const Frame       frame = frameOf(place, b.centre, b.floorHeight, b.angle);
    const double      wall  = b.wallHeight();
    out.boxes.push_back(
        {.centre      = frame.toHabitat(Vec3d(0.0, 0.5 * (wall - b.foundation), 0.0)),
         .orientation = frame.orientation,
         .halfExtents = Vec3d(b.halfSize.x, 0.5 * (wall + b.foundation), b.halfSize.y)});
    const bool   across = b.finish.ridgeAcross;
    const double longer = across ? b.halfSize.y : b.halfSize.x;
    const double wide   = across ? b.halfSize.x : b.halfSize.y;
    const double pitch  = std::tan(degreesToRadians(b.roofPitchDeg));
    const auto   at     = [&](double r, double a, double y) {
        return across ? Vec3f(a, y, r) : Vec3f(r, y, a);
    };
    StaticHull   hull{.origin = frame.base, .orientation = frame.orientation, .points = {}};
    const bool   tower = b.use == BuildingUse::TOWER;
    const double eave  = tower ? 0.0 : b.finish.eaveM;
    const double end   = longer + (tower ? 0.0 : b.finish.vergeM);
    const double ridge = tower || b.roof != RoofKind::GABLE ? std::max(longer - wide, 0.0) : end;
    const double peak  = tower ? wall + b.finish.spireM : wall + kRoofLiftM + (wide * pitch);
    for (const double r : {-1.0, 1.0})
    {
        for (const double a : {-1.0, 1.0})
        {
            hull.points.push_back(
                at(r * end, a * (wide + eave), wall + kRoofLiftM - (eave * pitch)));
        }
        hull.points.push_back(at(r * std::max(ridge, 0.05), 0.0, peak));
    }
    out.hulls.push_back(std::move(hull));
}

namespace
{

/// Half the thickness of a boundary, to bump into (m).
double halfThickness(BoundaryKind kind)
{
    switch (kind)
    {
        case BoundaryKind::HEDGE:
            return 0.38;
        case BoundaryKind::VINES:
            return 0.2;
        case BoundaryKind::PICKETS:
        case BoundaryKind::RAILS:
            break;
    }
    return 0.05;
}

}  // namespace

void addTownColliders(const Settlements& settlements, StaticColliders& out)
{
    // A box standing on a run between two points of the plan, tilted with it.
    const auto run = [&](std::size_t settlement, const Vec2d& from, const Vec2d& to, double lowFrom,
                         double lowTo, double tall, double halfWidth) {
        const double length = glm::distance(from, to);
        if (length < 0.05 || tall < 0.05)
        {
            return;
        }
        const Settlement& place = settlements.places.at(settlement);
        const Vec2d       dir   = (to - from) / length;
        const double      angle = std::atan2(dir.y, dir.x) - (0.5 * kPi);  // local x across it
        Frame             frame = frameOf(place, 0.5 * (from + to), 0.5 * (lowFrom + lowTo), angle);
        const double      pitch = std::atan2(lowTo - lowFrom, length);
        frame.orientation =
            glm::normalize(frame.orientation * glm::angleAxis(-pitch, Vec3d(1.0, 0.0, 0.0)));
        out.boxes.push_back({.centre      = frame.toHabitat(Vec3d(0.0, 0.5 * tall, 0.0)),
                             .orientation = frame.orientation,
                             .halfExtents = Vec3d(halfWidth, 0.5 * tall,
                                                  0.5 * std::hypot(length, lowTo - lowFrom))});
    };
    for (const Masonry& m : settlements.masonry)
    {
        const Vec2d  in    = quarterTurn(glm::normalize(m.to - m.from));
        const double thick = m.farM - m.nearM;
        const Vec2d  mid   = in * (0.5 * (m.nearM + m.farM));
        const double deep  = std::min(m.topFrom - m.footFrom, m.topTo - m.footTo);
        run(m.settlement, m.from + mid, m.to + mid, m.topFrom - deep, m.topTo - deep, deep,
            0.5 * thick);
        if (m.parapetM > 0.0)
        {
            const Vec2d edge = in * (m.nearM + 0.2);
            run(m.settlement, m.from + edge, m.to + edge, m.topFrom, m.topTo, m.parapetM + 0.1,
                0.22);
        }
    }
    for (const Stairs& s : settlements.stairs)
    {
        run(s.settlement, s.from, s.to, s.lowM - 0.45, s.highM - 0.45, 0.5, s.halfWidth);
    }
    for (const Jetty& j : settlements.jetties)
    {
        run(j.settlement, j.from, j.to, j.deckM - 0.2, j.deckM - 0.2, 0.2, j.halfWidth);
    }
    for (const Boundary& b : settlements.boundaries)
    {
        run(b.settlement, b.from, b.to, b.fromHeight, b.toHeight, b.heightM, halfThickness(b.kind));
    }
}

}  // namespace StarshipSimulator
