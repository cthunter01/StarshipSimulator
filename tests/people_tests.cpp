#include "StarshipSimulator/core/procgen/people.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/habitat_spec.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/person_figure.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"

namespace
{

using namespace StarshipSimulator;  // NOLINT(google-build-using-namespace): test brevity

/// A small habitat with towns, built once: planning settlements is not cheap.
struct Town
{
    HabitatGeometry geometry;
    TerrainGrid     grid;
    Settlements     places;
};

const Town& town()
{
    static const Town kBuilt = [] {
        HabitatSpec spec;
        spec.radiusM = 500.0;
        spec.lengthM = 3000.0;
        Town made{.geometry = HabitatGeometry(spec), .grid = {}, .places = {}};
        made.grid   = sampleTerrain(made.geometry, 4.0);
        made.places = planSettlements(made.geometry, made.grid);
        return made;
    }();
    return kBuilt;
}

/// Standing in the middle of the first town.
Vec3d inTheTown()
{
    const Settlement& place = town().places.places.front();
    return place.plane.point(Vec2d(0.0),
                             town().grid.groundHeight(place.plane.z0, place.plane.theta0));
}

TEST(People, AreOutAndAboutInTheTowns)
{
    ASSERT_FALSE(town().places.places.empty());
    const std::vector<Person> people =
        peopleNear(town().places, town().grid, inTheTown(), 10.0, 1975);
    ASSERT_FALSE(people.empty());
    for (const Person& person : people)
    {
        EXPECT_LE(glm::distance(person.position, inTheTown()), CrowdSettings{}.rangeM + 1.0);
        EXPECT_NEAR(glm::length(person.forward), 1.0, 1e-9);
        // Facing along the ground, not into it or up into the sky.
        const Vec3d up = HabitatGeometry::localUp(person.position);
        EXPECT_NEAR(glm::dot(person.forward, up), 0.0, 1e-9);
        // Standing on the ground, not floating or sunk.
        const double radius = std::hypot(person.position.x, person.position.y);
        const double ground =
            town().geometry.radius() -
            town().grid.groundHeight(person.position.z, HabitatGeometry::angleOf(person.position));
        EXPECT_NEAR(radius, ground, 0.05);
        EXPECT_GT(person.heightM, 1.4);
        EXPECT_LT(person.heightM, 2.0);
        EXPECT_LT(person.clothes, kPersonClothes);
        EXPECT_LT(person.skin, kPersonSkins);
        EXPECT_GE(person.gait, 0.0);
        EXPECT_LE(person.gait, 1.0);
    }
}

TEST(People, AreTheSameEveryTimeAndWalkOn)
{
    const std::vector<Person> now = peopleNear(town().places, town().grid, inTheTown(), 10.0, 1975);
    const std::vector<Person> again =
        peopleNear(town().places, town().grid, inTheTown(), 10.0, 1975);
    ASSERT_EQ(now.size(), again.size());
    for (std::size_t i = 0; i < now.size(); ++i)
    {
        EXPECT_EQ(now[i].position, again[i].position);
        EXPECT_EQ(now[i].gait, again[i].gait);
    }

    // Two seconds later the walkers have moved on, at a walking pace.
    const std::vector<Person> later =
        peopleNear(town().places, town().grid, inTheTown(), 12.0, 1975);
    ASSERT_EQ(later.size(), now.size());
    double walked = 0.0;
    for (std::size_t i = 0; i < now.size(); ++i)
    {
        const double moved = glm::distance(now[i].position, later[i].position);
        EXPECT_LT(moved, 2.0 * 2.0);  // nobody covers more than 2 m/s
        if (now[i].doing == Activity::WALKING)
        {
            walked = std::max(walked, moved);
        }
        else
        {
            EXPECT_EQ(moved, 0.0) << "someone standing or sitting moved";
        }
    }
    EXPECT_GT(walked, 1.0);
}

TEST(People, StayInAtNight)
{
    const CrowdSettings quiet{.busy = 0.0};
    EXPECT_TRUE(peopleNear(town().places, town().grid, inTheTown(), 5.0, 1975, quiet).empty());

    const CrowdSettings few{.busy = 0.3};
    const CrowdSettings many{.busy = 1.0};
    EXPECT_LT(peopleNear(town().places, town().grid, inTheTown(), 5.0, 1975, few).size(),
              peopleNear(town().places, town().grid, inTheTown(), 5.0, 1975, many).size());
}

TEST(People, SitOnTheBenchesAndStandAboutTheSquare)
{
    const std::vector<Person> people =
        peopleNear(town().places, town().grid, inTheTown(), 7.0, 4242);
    const auto doing = [&people](Activity what) {
        return std::ranges::count_if(people, [what](const Person& p) { return p.doing == what; });
    };
    EXPECT_GT(doing(Activity::WALKING), 0);
    EXPECT_GT(doing(Activity::SITTING) + doing(Activity::STANDING), 0);
    // Everyone sitting is on a bench, and every bench holds at most one person.
    for (const Person& person : people)
    {
        if (person.doing != Activity::SITTING)
        {
            continue;
        }
        double nearest = 1e9;
        for (const Furniture& item : town().places.furniture)
        {
            if (item.kind != FurnitureKind::BENCH)
            {
                continue;
            }
            const Settlement& place = town().places.places[item.settlement];
            const Vec3d       at    = place.plane.point(item.position, 0.0);
            nearest =
                std::min(nearest, std::hypot(at.x - person.position.x, at.y - person.position.y) +
                                      std::abs(at.z - person.position.z));
        }
        EXPECT_LT(nearest, 1.5) << "someone is sitting on nothing";
    }
}

TEST(People, TheBodyIsBuiltToScale)
{
    const CpuMesh person = buildPersonMesh();
    ASSERT_FALSE(person.vertices.empty());
    EXPECT_EQ(person.indices.size() % 3, 0U);
    float               lowest  = 1e9F;
    float               highest = -1e9F;
    std::array<bool, 9> parts{};
    for (const Vertex& vertex : person.vertices)
    {
        lowest  = std::min(lowest, vertex.position.y);
        highest = std::max(highest, vertex.position.y);
        EXPECT_LT(vertex.material, 9U);
        parts.at(vertex.material) = true;
        EXPECT_LT(std::abs(vertex.position.x), 0.45F);  // no one is that wide
    }
    EXPECT_NEAR(lowest, 0.0, 0.02);              // feet on the ground
    EXPECT_NEAR(highest, kPersonHeightM, 0.03);  // and the top of the head 1.75 m up
    for (const bool present : parts)
    {
        EXPECT_TRUE(present) << "a part of the body is missing";
    }
}

TEST(People, WalkWithoutSlidingAndTurnRoundWithoutJumping)
{
    // Follow everyone for half a minute in small steps. The foot that is down (the lower ankle, in
    // the middle of its time there) stays where it is, and nobody is suddenly somewhere else.
    constexpr double    kStepS = 1.0 / 30.0;
    std::vector<Person> before = peopleNear(town().places, town().grid, inTheTown(), 0.0, 1975);
    int                 down   = 0;
    for (int step = 1; step < 900; ++step)
    {
        const std::vector<Person> now = peopleNear(town().places, town().grid, inTheTown(),
                                                   static_cast<double>(step) * kStepS, 1975);
        if (now.size() != before.size())
        {
            before = now;  // somebody came into range or left it
            continue;
        }
        for (std::size_t i = 0; i < now.size(); ++i)
        {
            if (now[i].self != before[i].self || now[i].doing != Activity::WALKING)
            {
                continue;
            }
            const double moved = glm::distance(now[i].position, before[i].position);
            ASSERT_LT(moved, (1.02 * now[i].speedMS * kStepS) + 1e-6) << "somebody jumped";
            if (glm::dot(now[i].forward, before[i].forward) < 1.0 - 1e-9)
            {
                continue;  // turning round
            }
            const PersonLook look  = lookOf(now[i]);
            const double     scale = now[i].heightM / kPersonHeightM;
            for (int side = 0; side < 2; ++side)
            {
                const double phase = std::fmod(now[i].gait + (0.5 * side), 1.0);
                if (phase < 0.14 || phase > 0.30)
                {
                    continue;  // on its way, or rolling over its heel or its ball
                }
                const Vec3d  was  = ankleOf(poseOf(before[i], look), side) * scale;
                const Vec3d  is   = ankleOf(poseOf(now[i], look), side) * scale;
                const double slid = std::abs((is.z - was.z) + moved);
                EXPECT_LT(slid, 0.001) << "a foot on the ground slid";
                EXPECT_NEAR(is.y - (now[i].grade * is.z), kPersonAnkleM * scale, 0.002)
                    << "a foot left the ground";
                ++down;
            }
        }
        before = now;
    }
    EXPECT_GT(down, 1000);
}

TEST(People, DoNotJumpWhenTheClockStartsAgain)
{
    constexpr double          kStepS = 1.0 / 60.0;
    const std::vector<Person> before =
        peopleNear(town().places, town().grid, inTheTown(), kPeopleHourS - kStepS, 1975);
    const std::vector<Person> after =
        peopleNear(town().places, town().grid, inTheTown(), 0.0, 1975);
    ASSERT_EQ(before.size(), after.size());
    ASSERT_FALSE(after.empty());
    for (std::size_t i = 0; i < after.size(); ++i)
    {
        ASSERT_EQ(before[i].self, after[i].self);
        const double moved = glm::distance(before[i].position, after[i].position);
        EXPECT_LT(moved, (1.02 * after[i].speedMS * kStepS) + 1e-6);
        const double turned = std::abs(std::remainder(after[i].gait - before[i].gait, 1.0));
        EXPECT_LT(turned, 0.03);
    }
}

TEST(People, SetTheirFeetOnTheSlope)
{
    // The foot that is flat on the ground is as much higher ahead of them as the ground is.
    Person person;
    person.doing          = Activity::WALKING;
    person.speedMS        = 1.3;
    person.strideM        = naturalStrideM(person.speedMS, person.heightM);
    person.gait           = 0.14;
    const PersonLook look = lookOf(person);
    const Vec3d      flat = ankleOf(poseOf(person, look), 0);
    for (const double grade : {-0.2, 0.1, 0.2})
    {
        person.grade     = grade;
        const Vec3d foot = ankleOf(poseOf(person, look), 0);
        EXPECT_NEAR(foot.z, flat.z, 0.002);
        EXPECT_NEAR(foot.y, flat.y + (grade * flat.z), 0.002);
    }
}

TEST(People, KneesAndElbowsBendTheWayTheyDo)
{
    for (const Activity doing : {Activity::WALKING, Activity::STANDING, Activity::SITTING})
    {
        for (std::uint32_t who = 0; who < 300; ++who)
        {
            Person person;
            person.self           = who * 7919U;
            person.doing          = doing;
            person.gait           = static_cast<double>(who % 40U) / 40.0;
            person.speedMS        = doing == Activity::WALKING ? 1.05 + (0.002 * who) : 0.0;
            person.strideM        = naturalStrideM(person.speedMS, person.heightM);
            const PersonLook look = lookOf(person);
            const PersonPose pose = poseOf(person, look);
            for (std::size_t side = 0; side < 2; ++side)
            {
                EXPECT_GE(pose.legs.at(side).knee, 0.0);
                EXPECT_LT(pose.legs.at(side).knee, 2.0);
                EXPECT_LT(std::abs(pose.legs.at(side).hip), 1.9);
                EXPECT_LT(pose.arms.at(side).elbow, 0.0);
                EXPECT_GT(pose.arms.at(side).elbow, -2.3);
                // Nobody's ankle goes through the ground.
                EXPECT_GT(ankleOf(pose, static_cast<int>(side)).y, kPersonAnkleM - 0.005);
            }
        }
    }
}

TEST(People, DifferAndAreDressed)
{
    int                            women = 0;
    int                            old   = 0;
    std::array<int, kPersonPieces> worn{};
    constexpr int                  kAsked = 2000;
    for (std::uint32_t who = 0; who < kAsked; ++who)
    {
        Person person;
        person.self           = who * 2654435761U;
        person.clothes        = static_cast<std::uint8_t>(who % kPersonClothes);
        person.doing          = who % 2U == 0U ? Activity::WALKING : Activity::STANDING;
        const PersonLook look = lookOf(person);
        women += look.woman ? 1 : 0;
        old += look.elder ? 1 : 0;
        for (std::uint32_t piece = 0; piece < kPersonPieces; ++piece)
        {
            worn.at(piece) += look.wears(static_cast<PersonPiece>(piece)) ? 1 : 0;
        }
        EXPECT_NE(look.wears(PersonPiece::TROUSERS), look.wears(PersonPiece::SKIRT));
        EXPECT_NE(look.wears(PersonPiece::HAIR_SHORT), look.wears(PersonPiece::HAIR_LONG));
        // Wool, linen and leather: nothing in the valley glows.
        for (const Vec3f& colour : {look.top, look.bottom, look.accent})
        {
            EXPECT_LT(std::max({colour.x, colour.y, colour.z}), 0.7F);
        }
    }
    EXPECT_NEAR(women, 0.5 * kAsked, 0.1 * kAsked);
    EXPECT_GT(old, kAsked / 10);
    for (std::uint32_t piece = 0; piece < kPersonPieces; ++piece)
    {
        EXPECT_GT(worn.at(piece), kAsked / 100) << "nobody wears piece " << piece;
    }
}

TEST(People, AreCheaperFartherOff)
{
    const std::size_t near   = buildPersonMesh(0).indices.size() / 3;
    const std::size_t middle = buildPersonMesh(1).indices.size() / 3;
    const std::size_t far    = buildPersonMesh(2).indices.size() / 3;
    EXPECT_LT(near, 16000U);
    EXPECT_LT(middle, 3600U);
    EXPECT_LT(far, 1700U);
}

}  // namespace
