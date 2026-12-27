#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/Passenger.h"
#include "StarshipSimulator/core/physics/PlayerController.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/train_mesh.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"
#include "StarshipSimulator/physics/PhysicsWorld.h"

// Going by train on foot: its doors, walking in at them, about the car and out again.
namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

constexpr double kStep = 1.0 / 60.0;
constexpr Vec3d  kNorth(0.0, 0.0, 1.0);

/// A preset's land and railways, with the solid world built when a test walks in it.
struct World
{
    std::shared_ptr<const HabitatGeometry> geometry;
    std::shared_ptr<TerrainGrid>           grid;
    std::vector<TramLine>                  lines;

    explicit World(const std::string& name)
      : geometry(std::make_shared<HabitatGeometry>(
            loadScenario(pathFromUtf8(STARSHIPSIMULATOR_DATA_DIR) / "presets" /
                         pathFromUtf8(name + ".toml"))
                .value()
                .habitat)),
        grid(std::make_shared<TerrainGrid>(sampleTerrain(*geometry, 1.5))),
        lines(planTramLines(*geometry, *grid))
    {
        gradeForTrack(*grid, lines);
        addTramStops(lines,
                     planSettlements(*geometry, *grid, [this](double z, double theta, double m) {
                         return nearTrack(lines, z, theta, m);
                     }));
    }

    [[nodiscard]] std::size_t railway() const
    {
        return static_cast<std::size_t>(std::ranges::find(lines, true, &TramLine::drawn) -
                                        lines.begin());
    }
};

const World& world(const char* name = "kalpana_one")
{
    static std::map<std::string, std::unique_ptr<World>> s_built;
    auto&                                                it = s_built[name];
    if (!it)
    {
        it = std::make_unique<World>(name);
    }
    return *it;
}

/// How many steps of the simulation a while takes.
int stepsIn(double seconds)
{
    return static_cast<int>(std::ceil(seconds / kStep));
}

/// A car standing somewhere level, its doors open on one side.
Tram standing(CarKind kind, bool last, double doorSide)
{
    Tram car{.position = Vec3d(-250.0, 0.0, 0.0), .forward = Vec3d(0.0, 0.0, last ? -1.0 : 1.0)};
    car.atStop    = true;
    car.kind      = kind;
    car.last      = last;
    car.doorsOpen = 1.0;
    car.doorSide  = doorSide;
    return car;
}

/// A view level with the car, turned this far to the left of the way it goes.
LookRig facing(const Tram& car, double leftRad)
{
    const SeatView view = seatIn(car, {});
    LookRig        look(view.up, view.forward);
    look.setAngles(leftRad, 0.0);
    return look;
}

/// Where a passenger is in the car's own axes: x across, y along.
Vec2d inCar(const Passenger& someone, const Tram& car)
{
    return Vec2d(someone.place().x, someone.place().z) * (car.last ? -1.0 : 1.0);
}

// ---- The doors ---------------------------------------------------------------------------------

TEST(Boarding, DoorsOpenOnlyAtAPlatformAndOnItsSide)
{
    for (const char* name : {"kalpana_one", "stanford_torus"})
    {
        const World&      w    = world(name);
        const TramLine&   line = w.lines.at(w.railway());
        std::vector<bool> opened(line.stops.size(), false);
        double            last = 0.0;
        for (const double t : evenSteps(0.0, line.journeyS, 0.1))
        {
            std::vector<Tram> cars;
            addTrains(cars, line, w.railway(), t);
            for (const Tram& car : cars)
            {
                ASSERT_GE(car.doorsOpen, 0.0);
                ASSERT_LE(car.doorsOpen, 1.0);
                if (car.speedMS > 0.0)
                {
                    ASSERT_EQ(car.doorsOpen, 0.0) << name << " at " << t;
                    continue;
                }
                if (car.doorsOpen < 1.0)
                {
                    continue;
                }
                opened.at(car.stop) = true;
                // The platform is on the side they open: the stand on it is that way.
                const StopStand stand = standAt(line, line.stops.at(car.stop));
                const Vec3d left = glm::cross(HabitatGeometry::localUp(car.position), car.forward);
                EXPECT_GT(glm::dot(stand.position - line.stops.at(car.stop).position, left) *
                              car.doorSide,
                          1.0);
            }
            // Never a jump: they take more than a second to open.
            const double now = cars.front().doorsOpen;
            ASSERT_LT(std::abs(now - last), 0.1) << name << " at " << t;
            last = now;
        }
        EXPECT_TRUE(std::ranges::all_of(opened, [](bool yes) { return yes; })) << name;
    }
}

TEST(Boarding, TheWaitForATrainIsAsLongAsItSays)
{
    const World&    w    = world();
    const TramLine& line = w.lines.at(w.railway());
    for (std::size_t s = 0; s < line.stops.size(); ++s)
    {
        for (const double from : {0.0, 77.0, 3500.0})
        {
            const double wait = secondsUntilTrain(line, s, from);
            ASSERT_TRUE(std::isfinite(wait));
            ASSERT_LE(wait, line.journeyS);
            std::vector<Tram> cars;
            addTrains(cars, line, w.railway(), from + wait + 0.01);
            EXPECT_TRUE(std::ranges::any_of(cars,
                                            [&](const Tram& car) {
                                                return car.atStop && car.stop == s &&
                                                       car.doorsOpen > 0.99;
                                            }))
                << line.stops[s].name << " from " << from;
        }
    }
}

TEST(Boarding, APlatformIsKnownFromTheGroundBesideIt)
{
    const World&    w    = world();
    const TramLine& line = w.lines.at(w.railway());
    for (std::size_t s = 0; s < line.stops.size(); ++s)
    {
        const StopStand stand = standAt(line, line.stops[s]);
        const auto      here  = platformUnder(w.lines, stand.position);
        ASSERT_TRUE(here.has_value());
        EXPECT_EQ(here->line, w.railway());
        EXPECT_EQ(here->stop, s);
        // Not on the track, nor well past the platform's end.
        EXPECT_FALSE(platformUnder(w.lines, line.stops[s].position).has_value());
        EXPECT_FALSE(platformUnder(w.lines, stand.position + (stand.along * 60.0)).has_value());
    }
}

/// Whether every triangle's winding agrees with its normals.
void expectSound(const CpuMesh& mesh)
{
    ASSERT_FALSE(mesh.indices.empty());
    std::size_t against = 0;
    for (std::size_t k = 0; k + 2 < mesh.indices.size(); k += 3)
    {
        const Vertex& a = mesh.vertices.at(mesh.indices.at(k));
        const Vertex& b = mesh.vertices.at(mesh.indices.at(k + 1));
        const Vertex& c = mesh.vertices.at(mesh.indices.at(k + 2));
        ASSERT_NEAR(glm::length(Vec3f(a.normal)), 1.0F, 1e-2F);
        // In doubles: a triangle with no area faces neither way, however the processor rounds.
        const Vec3d across = glm::cross(Vec3d(b.position) - Vec3d(a.position),
                                        Vec3d(c.position) - Vec3d(a.position));
        const Vec3d facing = Vec3d(a.normal) + Vec3d(b.normal) + Vec3d(c.normal);
        against += glm::dot(across, facing) < 0.0 ? 1U : 0U;
    }
    EXPECT_EQ(against, 0U);
}

TEST(Boarding, TheLeavesFillTheirDoorwaysAndSlideClearOfThem)
{
    const DoorSlide shut = doorSlide(0.0);
    const DoorSlide open = doorSlide(1.0);
    EXPECT_EQ(shut.outM, 0.0);
    EXPECT_EQ(shut.alongM, 0.0);
    for (const bool driving : {false, true})
    {
        expectSound(buildDoors(driving));
        expectSound(buildCarInside(driving));
        for (const double side : {-1.0, 1.0})
        {
            for (const double way : {-1.0, 1.0})
            {
                const CpuMesh leaves = buildDoorLeaves(driving, side, way);
                expectSound(leaves);
                for (const Vertex& v : leaves.vertices)
                {
                    const auto x = static_cast<double>(v.position.x);
                    const auto z = static_cast<double>(v.position.z);
                    EXPECT_GT(x * side, car_layout::kWallM - 0.03);
                    const bool within = std::ranges::any_of(
                        car_layout::doors(driving), [&](const car_layout::Opening& door) {
                            const double along = (z - door.z) * way;
                            return along > -1e-3 && along < door.half + 1e-3;
                        });
                    EXPECT_TRUE(within) << z;
                    // Open, they hang outside the car, short of the platform's edge, and leave
                    // the doorway free but for a hand's breadth.
                    EXPECT_LT((x * side) + open.outM, kPlatformEdgeM);
                    EXPECT_GT((x * side) + open.outM, 1.33);
                }
            }
        }
    }
    EXPECT_GT(open.alongM, car_layout::kCoachDoors[0].half - 0.05);
}

TEST(Boarding, NothingOfTheInsideStandsOutThroughTheSide)
{
    for (const bool driving : {false, true})
    {
        // The side's outline, from the body itself: how far out it is at each height it has.
        std::map<float, float> outline;
        const CpuMesh          body = driving ? buildDrivingCar() : buildCoach();
        for (const Vertex& v : body.vertices)
        {
            // Its roof too, but not what stands on that.
            if (v.material == transit_material::kCarShell ||
                (v.material == transit_material::kCarRoof && v.position.y < 3.4F))
            {
                outline[v.position.y] = std::max(outline[v.position.y], std::abs(v.position.x));
            }
        }
        const auto side = [&](float y) {
            const auto above = outline.lower_bound(y);
            if (above == outline.end() || above == outline.begin())
            {
                return above == outline.end() ? outline.rbegin()->second : above->second;
            }
            const auto  below = std::prev(above);
            const float t     = (y - below->first) / (above->first - below->first);
            return std::lerp(below->second, above->second, t);
        };
        for (const Vertex& v : buildCarInside(driving).vertices)
        {
            ASSERT_LT(std::abs(v.position.x), side(v.position.y) - 0.002F)
                << "at " << v.position.y << ", " << v.position.z;
        }
    }
}

// ---- In the car --------------------------------------------------------------------------------

TEST(Boarding, NobodyWalksThroughASeatOrAWall)
{
    std::mt19937 random(7);  // NOLINT(bugprone-random-generator-seed): the same walk every time
    std::uniform_real_distribution<double> any(-1.0, 1.0);
    const PlayerSettings                   settings;
    for (const bool last : {false, true})
    {
        for (const CarKind kind : {CarKind::DRIVING, CarKind::COACH})
        {
            Tram car           = standing(kind, last, 0.0);
            car.doorsOpen      = 0.0;
            const bool driving = kind == CarKind::DRIVING;
            Passenger  someone = Passenger::inSeat({});
            LookRig    look    = facing(car, 0.0);
            for (int i = 0; i < 60 * 240; ++i)
            {
                if (i % 45 == 0)
                {
                    look = facing(car, any(random) * kPi);
                }
                someone.step({.forward = 1.0, .right = 0.3, .fast = i % 900 > 450}, look, car,
                             settings, kStep);
                ASSERT_FALSE(someone.outside());
                if (someone.seated() || someone.place().eyeM < 1.69)
                {
                    continue;  // getting up
                }
                const Vec2d at = inCar(someone, car);
                ASSERT_LE(std::abs(at.x), car_layout::kWallM - 0.15);
                ASSERT_GT(at.y, car_layout::kBackWallM + 0.15);
                ASSERT_LT(at.y, car_layout::frontWall(driving) - 0.15);
                for (const car_layout::SeatRow& row : car_layout::seats(driving))
                {
                    const double deep = (at.y - row.back) * row.facing;
                    ASSERT_FALSE(deep > -0.05 && deep < car_layout::kSeatDeepM + 0.05 &&
                                 std::abs(at.x) > car_layout::kSeatAisleM - 0.1)
                        << at.x << ", " << at.y;
                }
            }
        }
    }
}

TEST(Boarding, TheAisleCanBeWalkedFromEndToEndWithoutTakingAim)
{
    const PlayerSettings settings;
    for (const bool last : {false, true})
    {
        for (const CarKind kind : {CarKind::DRIVING, CarKind::COACH})
        {
            Tram car      = standing(kind, last, 0.0);
            car.doorsOpen = 0.0;
            // Not quite straight ahead, one way and the other, as one looks about.
            for (const double aside : {-0.45, -0.2, 0.0, 0.2, 0.45})
            {
                Passenger    someone = Passenger::inSeat({});
                const double turn    = last ? kPi : 0.0;
                const auto   walk    = [&](double heading) {
                    const LookRig look = facing(car, heading + turn);
                    for (int i = 0; i < 60 * 20; ++i)
                    {
                        someone.step({.forward = 1.0}, look, car, settings, kStep);
                    }
                    return inCar(someone, car).y;
                };
                EXPECT_GT(walk(aside), car_layout::frontWall(kind == CarKind::DRIVING) - 0.5)
                    << aside;
                EXPECT_LT(walk(kPi + aside), car_layout::kBackWallM + 1.2) << aside;
            }
        }
    }
}

TEST(Boarding, EverySeatCanBeSatInAndLeftAgain)
{
    const PlayerSettings settings;
    for (const bool last : {false, true})
    {
        const Tram car     = standing(CarKind::COACH, last, 0.0);
        const auto look    = facing(car, 0.0);
        Passenger  someone = Passenger::inSeat({});
        const auto wait    = [&](const MoveIntent& intent, double seconds) {
            for (int i = 0; i < stepsIn(seconds); ++i)
            {
                someone.step(intent, look, car, settings, kStep);
            }
        };
        int sat = 0;
        for (const double z : evenSteps(-7.9, 7.9, 0.25))
        {
            someone = Passenger::inSeat({.x = 0.0, .z = z});
            ASSERT_TRUE(someone.sitOrStand(car, look, settings));  // up, into the aisle
            wait({}, 1.0);
            ASSERT_FALSE(someone.seated());
            EXPECT_NEAR(someone.place().eyeM, settings.eyeHeight, 1e-6);
            if (!someone.sitOrStand(car, look, settings))
            {
                continue;  // by a door, where there is none
            }
            wait({}, 1.0);
            ASSERT_TRUE(someone.seated());
            ++sat;
            EXPECT_NEAR(someone.place().eyeM, 1.2, 1e-6);
            EXPECT_GT(std::abs(someone.place().x), 0.4);
            // Asking to walk gets them up again.
            wait({.forward = 1.0}, 0.1);
            wait({}, 1.0);
            EXPECT_FALSE(someone.seated());
            EXPECT_LT(std::abs(someone.place().x), 0.1);
        }
        EXPECT_GT(sat, 30);
    }
}

TEST(Boarding, ClosingDoorsLeaveNobodyBetweenThem)
{
    const PlayerSettings settings;
    for (const double side : {-1.0, 1.0})
    {
        for (const bool last : {false, true})
        {
            Tram           car  = standing(CarKind::COACH, last, last ? -side : side);
            const SeatView view = seatIn(car, {.x = 0.0, .z = 0.0, .eyeM = 0.0});
            const Vec3d    left = glm::cross(view.up, view.forward);
            const auto     in   = facing(car, -side * 0.5 * kPi);
            // Walk in from the platform, and stop at every depth as the doors begin to shut.
            for (const double until : evenSteps(0.0, 0.87, 0.06))
            {
                car.doorsOpen    = 1.0;
                const Vec3d feet = view.eye + (left * (side * 1.70)) + (view.forward * 5.2) -
                                   (view.up * (kCarFloorM - kPlatformRiseM));
                auto        someone =
                    Passenger::steppingIn(std::span(&car, 1), feet, in.horizontalForward(), 1.7);
                ASSERT_TRUE(someone.has_value());
                for (int i = 0; i < stepsIn(until); ++i)
                {
                    someone->step({.forward = 1.0}, in, car, settings, kStep);
                }
                car.doorsOpen = 0.5;
                for (int i = 0; i < stepsIn(0.6); ++i)
                {
                    someone->step({}, in, car, settings, kStep);
                }
                EXPECT_TRUE(someone->outside() || std::abs(someone->place().x) < 1.05)
                    << until << ": " << someone->place().x;
            }
            // Shut, or on the other side, they let nobody in.
            car.doorsOpen = 0.2;
            const Vec3d feet =
                view.eye + (left * (side * 1.6)) + (view.forward * 5.0) - (view.up * 0.58);
            EXPECT_FALSE(
                Passenger::steppingIn(std::span(&car, 1), feet, in.horizontalForward(), 1.7));
            car.doorsOpen     = 1.0;
            const Vec3d other = feet - (left * (side * 3.2));
            EXPECT_FALSE(
                Passenger::steppingIn(std::span(&car, 1), other, -in.horizontalForward(), 1.7));
            // And whoever only walks past is left alone.
            EXPECT_FALSE(Passenger::steppingIn(std::span(&car, 1), feet, view.forward, 1.7));
        }
    }
}

// ---- All the way -------------------------------------------------------------------------------

/// Somebody in the solid world, moved each step as the program moves them.
struct Traveller
{
    const World&             w;
    PhysicsWorld             physics;
    PlayerController         player;
    LookRig                  look{Vec3d(1.0, 0.0, 0.0), kNorth};
    std::optional<Passenger> aboard;
    double                   seconds   = 0.0;
    double                   farthestM = 0.0;  // that the eye has gone in one step, beyond the car
    Vec3d                    eyeBefore{0.0};

    explicit Traveller(const World& in) : w(in), physics(in.geometry, in.grid)
    {
        physics.addColliders(railwayColliders(w.lines));
        player.setMover(&physics.character());
        player.setTerrain(w.grid);
    }

    [[nodiscard]] Vec3d eye() const { return player.eyePosition(); }

    void step(const MoveIntent& intent)
    {
        seconds += kStep;
        const std::vector<Tram> trams   = tramsAt(w.lines, seconds);
        const Vec3d             before  = eye();
        double                  carried = 0.0;
        if (!aboard)
        {
            physics.setTrams(trams, eye());
            look.setFrame(player.viewUp(), kNorth);
            const Vec3d wish =
                (look.horizontalForward() * intent.forward) + (look.right() * intent.right);
            aboard = Passenger::steppingIn(trams, player.feetPosition(), wish, player.eyeHeight());
            if (!aboard)
            {
                player.step(intent, look, *w.geometry, kStep);
            }
        }
        if (aboard)
        {
            physics.setTrams({}, eye());
            const Tram* car = carOf(trams, aboard->place());
            ASSERT_NE(car, nullptr);
            look.setFrame(seatIn(*car, aboard->place()).up, kNorth);
            aboard->step(intent, look, *car, player.settings, kStep);
            const SeatView view = seatIn(*car, aboard->place());
            carried             = view.speedMS * kStep;
            player.teleport(view.eye);
            if (aboard->outside())
            {
                aboard.reset();
                player.setLocomotion(Locomotion::WALK);
            }
        }
        physics.step(kStep, player.feetPosition());
        farthestM = std::max(farthestM, glm::distance(before, eye()) - carried);
    }

    /// Turns to face a direction, level.
    void face(const Vec3d& direction)
    {
        const Vec3d up   = HabitatGeometry::localUp(eye());
        look             = LookRig(up, kNorth);
        const Vec3d west = glm::cross(up, kNorth);
        look.setAngles(std::atan2(glm::dot(direction, west), glm::dot(direction, kNorth)), 0.0);
    }

    /// Stands still.
    void wait(int forSeconds)
    {
        for (int i = 0; i < 60 * forSeconds; ++i)
        {
            step({});
        }
    }

    /// Walks up to a place on the level, or as far as twelve seconds take them, or onto a train.
    void walkTo(const Vec3d& place)
    {
        const auto level = [&] {
            const Vec3d up = HabitatGeometry::localUp(eye());
            const Vec3d by = place - eye();
            return by - (up * glm::dot(by, up));
        };
        for (int i = 0; i < 60 * 12 && glm::length(level()) > 0.25 && !aboard; ++i)
        {
            face(level());
            step({.forward = 1.0});
        }
    }

    /// Stands in the train until it has been under way and stands with its doors open again: their
    /// car, there. Nothing when that has not come by `until`, or they are no longer aboard.
    std::optional<Tram> rideToAPlatform(double until)
    {
        double fastest = 0.0;
        while (seconds < until)
        {
            step({});
            const auto        trams = tramsAt(w.lines, seconds);
            const Tram* const car   = aboard ? carOf(trams, aboard->place()) : nullptr;
            if (car == nullptr)
            {
                return std::nullopt;
            }
            fastest = std::max(fastest, car->speedMS);
            if (fastest > 3.0 && car->doorsOpen >= 1.0)
            {
                return *car;
            }
        }
        return std::nullopt;
    }
};

/// Just outside the open door nearest to `from`, at a hand's height.
Vec3d nearestDoor(const World& w, double seconds, const Vec3d& from)
{
    Vec3d  nearest(0.0);
    double away = 1e9;
    for (const Tram& car : tramsAt(w.lines, seconds))
    {
        if (car.line != w.railway() || car.doorSide == 0.0)
        {
            continue;
        }
        for (const car_layout::Opening& door : car_layout::doors(car.kind == CarKind::DRIVING))
        {
            const double   turn = car.last ? -1.0 : 1.0;
            const SeatView at =
                seatIn(car, {.x = 1.75 * car.doorSide * turn, .z = door.z * turn, .eyeM = 1.1});
            if (glm::distance(at.eye, from) < away)
            {
                away    = glm::distance(at.eye, from);
                nearest = at.eye;
            }
        }
    }
    return nearest;
}

class WalkAboard : public testing::TestWithParam<const char*>
{ };

INSTANTIATE_TEST_SUITE_P(Presets, WalkAboard,
                         testing::Values("kalpana_one", "island_one", "stanford_torus",
                                         "coriolis_playground", "island_three", "after_rain"),
                         [](const auto& tested) { return std::string(tested.param); });

TEST_P(WalkAboard, FromThePlatformToTheNextOneAndOff)
{
    const World&      w    = world(GetParam());
    const TramLine&   line = w.lines.at(w.railway());
    Traveller         who(w);
    const std::size_t stop  = 0;
    const StopStand   stand = standAt(line, line.stops.at(stop));
    who.player.teleport(stand.position + (HabitatGeometry::localUp(stand.position) *
                                          (who.player.settings.eyeHeight + 0.05)));
    // There a little before the train is.
    who.seconds   = secondsUntilTrain(line, stop, 30.0) + 30.0 - 6.0;
    who.eyeBefore = who.eye();
    who.wait(6);
    ASSERT_FALSE(who.aboard.has_value());
    ASSERT_TRUE(who.player.grounded());
    ASSERT_EQ(platformUnder(w.lines, who.player.feetPosition()),
              (OnPlatform{.line = w.railway(), .stop = stop}));

    // Along to the nearest open door, then in at it.
    who.walkTo(nearestDoor(w, who.seconds, who.eye()));
    who.farthestM  = 0.0;
    const Vec3d in = line.stops.at(stop).position - stand.position;
    who.face(in - (HabitatGeometry::localUp(who.eye()) *
                   glm::dot(in, HabitatGeometry::localUp(who.eye()))));
    for (int i = 0; i < 60 * 2; ++i)
    {
        who.step({.forward = i < 70 ? 1.0 : 0.0});
        ASSERT_FALSE(testing::Test::HasFatalFailure());
    }
    ASSERT_TRUE(who.aboard.has_value());
    EXPECT_LT(std::abs(who.aboard->place().x), car_layout::kWallM);
    EXPECT_NEAR(who.aboard->place().eyeM, who.player.settings.eyeHeight, 0.01);
    // In one movement: never more than a brisk step at a time.
    EXPECT_LT(who.farthestM, 0.06);

    // It goes; they stand by the door until it has stopped again.
    const std::optional<Tram> car = who.rideToAPlatform(who.seconds + line.journeyS);
    ASSERT_TRUE(car.has_value());
    // A ring with one platform comes back to it.
    ASSERT_EQ(car->stop != stop, line.stops.size() > 1);
    // Out at the door on the platform's side, straight across the car.
    const SeatView view = seatIn(*car, who.aboard->place());
    who.face(glm::cross(view.up, view.forward) * (car->doorSide * (car->last ? -1.0 : 1.0)));
    who.farthestM = 0.0;
    for (int i = 0; i < 60 * 4 && who.aboard; ++i)
    {
        who.step({.forward = 1.0});
    }
    ASSERT_FALSE(who.aboard.has_value());
    EXPECT_LT(who.farthestM, 0.06);
    who.wait(1);
    EXPECT_TRUE(who.player.grounded());
    const auto off = platformUnder(w.lines, who.player.feetPosition());
    ASSERT_TRUE(off.has_value());
    EXPECT_EQ(off->stop != stop, line.stops.size() > 1);
}

}  // namespace
