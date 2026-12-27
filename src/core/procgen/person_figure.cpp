#include "StarshipSimulator/core/procgen/person_figure.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/people.h"

namespace StarshipSimulator
{

namespace
{

// ---- What they wear -----------------------------------------------------------------------------

constexpr std::uint32_t bit(PersonPiece piece)
{
    return 1U << static_cast<std::uint32_t>(piece);
}

/// Wool, linen and loden (linear albedos): what people walk about a valley in.
constexpr std::array<Vec3f, kPersonClothes> kTops{{
    {0.085F, 0.110F, 0.066F},  // loden
    {0.034F, 0.046F, 0.082F},  // navy
    {0.420F, 0.375F, 0.290F},  // oatmeal
    {0.220F, 0.082F, 0.046F},  // rust
    {0.060F, 0.060F, 0.066F},  // charcoal
    {0.540F, 0.515F, 0.460F},  // linen
    {0.092F, 0.030F, 0.032F},  // burgundy
    {0.150F, 0.195F, 0.260F},  // slate blue
    {0.310F, 0.200F, 0.070F},  // ochre
    {0.135F, 0.084F, 0.052F},  // brown
    {0.200F, 0.240F, 0.165F},  // sage
    {0.260F, 0.330F, 0.420F},  // chambray
}};
constexpr std::array<Vec3f, 8>              kTrousers{{
    {0.040F, 0.056F, 0.092F},
    {0.095F, 0.130F, 0.195F},
    {0.052F, 0.052F, 0.056F},
    {0.250F, 0.200F, 0.128F},
    {0.115F, 0.074F, 0.046F},
    {0.145F, 0.145F, 0.150F},
    {0.094F, 0.096F, 0.060F},
    {0.028F, 0.028F, 0.032F},
}};
constexpr std::array<Vec3f, 7>              kSkirts{{
    {0.045F, 0.074F, 0.052F},
    {0.120F, 0.120F, 0.128F},
    {0.034F, 0.044F, 0.076F},
    {0.130F, 0.038F, 0.038F},
    {0.150F, 0.104F, 0.070F},
    {0.190F, 0.220F, 0.270F},
    {0.360F, 0.310F, 0.230F},
}};
constexpr std::array<Vec3f, 6>              kAccents{{
    {0.150F, 0.090F, 0.050F},  // leather
    {0.300F, 0.230F, 0.140F},  // straw, canvas
    {0.090F, 0.105F, 0.062F},  // olive
    {0.050F, 0.050F, 0.056F},  // felt
    {0.200F, 0.050F, 0.040F},  // a red
    {0.090F, 0.130F, 0.180F},  // a blue
}};

template <std::size_t N>
const Vec3f& pick(const std::array<Vec3f, N>& from, SplitMix64& rng)
{
    return from.at(std::min(static_cast<std::size_t>(rng.uniform() * N), N - 1));
}

/// The same cloth a little faded or freshly dyed.
Vec3f faded(const Vec3f& colour, SplitMix64& rng)
{
    const double fade  = rng.uniform(0.82, 1.18);
    const double grey  = rng.uniform(0.0, 0.18);
    const Vec3d  c     = Vec3d(colour);
    const double level = (0.3 * c.x) + (0.6 * c.y) + (0.1 * c.z);
    return Vec3f(glm::mix(c, Vec3d(level), grey) * fade);
}

// ---- How they hold themselves -------------------------------------------------------------------

constexpr double kThighM = kPersonHipM - kPersonKneeM;
constexpr double kShankM = kPersonKneeM - kPersonAnkleM;
constexpr double kLegM   = kThighM + kShankM - 0.002;  // nobody's knee goes quite straight
constexpr Vec3d  kPelvis(0.0, 0.95, 0.0);              // what the hips turn about

Vec3d aboutX(const Vec3d& v, double angle)
{
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {v.x, (c * v.y) - (s * v.z), (s * v.y) + (c * v.z)};
}

Vec3d aboutY(const Vec3d& v, double angle)
{
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {(c * v.x) + (s * v.z), v.y, (c * v.z) - (s * v.x)};
}

Vec3d aboutZ(const Vec3d& v, double angle)
{
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {(c * v.x) - (s * v.y), (s * v.x) + (c * v.y), v.z};
}

double sideOf(int side)
{
    return side == 0 ? -1.0 : 1.0;
}

/// Where the hips' pose puts a leg's joint.
Vec3d hipJoint(const PersonPose& pose, int side)
{
    const Vec3d rest(sideOf(side) * kPersonHipAcrossM, kPersonHipM, 0.0);
    return kPelvis + Vec3d(pose.shift, 0.0) + aboutZ(aboutY(rest - kPelvis, pose.yaw), pose.roll);
}

/// Bends a leg so that its ankle is at a place, the foot pitched so much (positive: heel up).
LegPose reach(const PersonPose& pose, int side, const Vec3d& ankle, double pitch)
{
    const Vec3d  way    = ankle - hipJoint(pose, side);
    const double length = std::clamp(glm::length(way), 0.35, kLegM);
    const double whole  = -std::asin(std::clamp(way.z / glm::length(way), -1.0, 1.0));
    const double atHip  = std::acos(std::clamp(
        ((kThighM * kThighM) + (length * length) - (kShankM * kShankM)) / (2.0 * kThighM * length),
        -1.0, 1.0));
    const double atKnee = std::acos(std::clamp(
        ((kThighM * kThighM) + (kShankM * kShankM) - (length * length)) / (2.0 * kThighM * kShankM),
        -1.0, 1.0));
    LegPose      leg;
    leg.hip   = whole - atHip;
    leg.knee  = kPi - atKnee;
    leg.ankle = pitch - (leg.hip + leg.knee);
    leg.out   = std::atan2(way.x, -way.y);
    return leg;
}

/// A foot through a stride: down on its heel, flat while the body goes over it, off its ball, and
/// through the air to the next step. While it is down it moves back exactly as the body goes on.
struct Footfall
{
    Vec2d  ankle{0.0};  // z ahead, y up
    double pitch = 0.0;
};

constexpr double kDown = 0.60;  // of a stride a foot is on the ground

Footfall footOnGround(double phase, double stride)
{
    constexpr double kHeelM = -0.06;  // the heel and the ball from the ankle
    constexpr double kBallM = 0.12;
    const double     flat   = (stride * ((0.5 * kDown) - phase)) - 0.045;
    double           pitch  = 0.0;
    double           pivot  = 0.0;
    if (phase < 0.10)
    {
        pitch = -0.30 * (1.0 - (phase / 0.10));
        pivot = kHeelM;
    }
    else if (phase > 0.32)
    {
        const double off = (phase - 0.32) / (kDown - 0.32);
        pitch            = 0.95 * off * off * (1.6 - (0.6 * off));
        pivot            = kBallM;
    }
    const Vec3d ankle = aboutX(Vec3d(0.0, kPersonAnkleM, -pivot), pitch);
    return {.ankle = Vec2d(flat + pivot + ankle.z, ankle.y), .pitch = pitch};
}

Footfall footfall(double phase, double stride)
{
    if (phase < kDown)
    {
        return footOnGround(phase, stride);
    }
    const Footfall left = footOnGround(kDown, stride);
    const Footfall next = footOnGround(0.0, stride);
    const double   t    = (phase - kDown) / (1.0 - kDown);
    const double   ease = t * t * (3.0 - (2.0 * t));
    const double   toe  = std::min(1.35 * t, 1.0);
    return {
        .ankle = Vec2d(glm::mix(left.ankle.x, next.ankle.x, ease),
                       glm::mix(left.ankle.y, next.ankle.y, ease) + (0.055 * std::sin(kPi * t))),
        .pitch = glm::mix(left.pitch, next.pitch, toe * toe * (3.0 - (2.0 * toe)))};
}

/// An arm at somebody's side, the elbow a little bent.
ArmPose hanging(int side)
{
    return {
        .swing = -0.03, .out = sideOf(side) * 0.095, .elbow = -0.24, .twist = sideOf(side) * -0.45};
}

void walk(PersonPose& pose, const Person& person, const PersonLook& look)
{
    const double scale  = person.heightM / kPersonHeightM;
    const double stride = person.strideM / scale;
    const double brisk  = std::clamp((person.speedMS - 1.0) / 0.7, 0.0, 1.0);
    const double turn   = 2.0 * kPi * person.gait;
    // The hips ride over the leg that is down, lowest with both feet on the ground, and turn to
    // carry the leg that swings.
    pose.shift.x      = -0.020 * std::sin(turn - 0.3);
    const double step = 0.046 + (0.10 * std::max(stride - 1.31, -0.2));
    pose.shift.y      = -glm::mix(0.004, step, 0.5 + (0.5 * std::cos(2.0 * (turn - 0.4))));
    pose.roll         = -0.045 * std::sin(turn - 0.2);
    pose.yaw          = (look.woman ? 0.10 : 0.08) * std::cos(turn);
    pose.side         = 0.040 * std::sin(turn - 0.2);
    pose.twist        = -(0.16 + (0.08 * brisk)) * std::cos(turn);
    pose.lean         = 0.035 + (0.03 * brisk) + (look.elder ? 0.13 : 0.0) +
                        (look.wears(PersonPiece::RUCKSACK) ? 0.05 : 0.0);
    pose.headYaw      = 0.10 * std::cos(turn);
    pose.headNod      = 0.04 - (0.6 * pose.lean);
    std::array<Vec3d, 2>  ankles{};
    std::array<double, 2> pitches{};
    for (int side = 0; side < 2; ++side)
    {
        const auto     s    = static_cast<std::size_t>(side);
        const Footfall foot = footfall(std::fmod(person.gait + (0.5 * side), 1.0), stride);
        ankles.at(s) =
            Vec3d(sideOf(side) * 0.055, foot.ankle.y + (person.grade * foot.ankle.x), foot.ankle.x);
        pitches.at(s) = foot.pitch - std::atan(person.grade);
        // No higher than the legs are long.
        const Vec3d  joint = hipJoint(pose, side);
        const Vec3d  way   = ankles.at(s) - joint;
        const double long2 = (kLegM * kLegM) - (way.x * way.x) - (way.z * way.z);
        pose.shift.y += std::min(ankles.at(s).y + std::sqrt(std::max(long2, 0.0)) - joint.y, 0.0);
    }
    for (int side = 0; side < 2; ++side)
    {
        const auto   s     = static_cast<std::size_t>(side);
        const double phase = std::fmod(person.gait + (0.5 * side), 1.0);
        pose.legs.at(s)    = reach(pose, side, ankles.at(s), pitches.at(s));
        // Each arm swings with the leg across from it.
        const double swing = std::cos((2.0 * kPi * phase) - 0.2);
        const double wide  = (0.24 + (0.16 * brisk)) * (look.elder ? 0.7 : 1.0);
        ArmPose&     arm   = pose.arms.at(s);
        arm                = hanging(side);
        arm.swing += (wide * swing) - 0.03;
        arm.elbow -= 0.10 + (0.22 * brisk) + ((0.16 + (0.22 * brisk)) * (0.5 - (0.5 * swing)));
        if (look.stance == Stance::POCKETS)
        {
            arm = {.swing = 0.24 + (0.05 * swing),
                   .out   = sideOf(side) * 0.20,
                   .elbow = -0.85,
                   .twist = sideOf(side) * -0.55};
        }
        if (side == 0 && look.wears(PersonPiece::BASKET))
        {
            arm = {.swing = -0.02 + (0.06 * swing), .out = -0.17, .elbow = -0.22, .twist = 0.3};
        }
    }
}

/// How they stand with their weight on one leg and then the other, their feet where they are.
void stand(PersonPose& pose, const Person& person, const PersonLook& look)
{
    const double turn = 2.0 * kPi * person.gait;
    const double on   = std::clamp(2.6 * std::sin(turn), -1.0, 1.0);
    const double over = on * (1.5 - (0.5 * on * on));  // -1 .. 1: which leg bears them
    const double fore = (person.self & 4U) != 0U ? 1.0 : -1.0;
    pose.shift        = Vec2d(0.048 * over, -0.013);
    pose.roll         = 0.075 * over;
    pose.side         = -0.105 * over;
    pose.yaw          = -0.10 * fore;
    pose.twist        = (0.10 * fore) + (0.06 * std::sin(turn + 1.0));
    pose.lean         = look.elder ? 0.13 : 0.0;
    pose.headYaw      = 0.38 * std::sin((2.0 * turn) + (static_cast<double>(person.self % 7U)));
    pose.headNod      = 0.05 + (0.05 * std::sin(3.0 * turn)) - (0.5 * pose.lean);
    for (int side = 0; side < 2; ++side)
    {
        const double sign = sideOf(side);
        const double z    = sign * fore > 0.0 ? 0.075 : -0.035;
        pose.legs.at(static_cast<std::size_t>(side)) =
            reach(pose, side, Vec3d(sign * 0.112, kPersonAnkleM, z), 0.0);
    }
    const auto arms = [&pose](const std::function<ArmPose(double)>& of) {
        pose.arms = {of(-1.0), of(1.0)};
    };
    pose.arms = {hanging(0), hanging(1)};
    switch (look.stance)
    {
        case Stance::EASY:
            break;
        case Stance::POCKETS:
            arms([](double s) {
                return ArmPose{.swing = 0.24, .out = s * 0.22, .elbow = -0.85, .twist = s * -0.55};
            });
            break;
        case Stance::ARMS_CROSSED:
            arms([](double s) {
                return ArmPose{.swing = -0.42 - (0.06 * s),
                               .out   = s * 0.10,
                               .elbow = -1.62 - (0.10 * s),
                               .twist = s * -1.12};
            });
            break;
        case Stance::HAND_ON_HIP:
            pose.arms.at(1) = {.swing = 0.16, .out = 0.70, .elbow = -1.35, .twist = -1.05};
            break;
        case Stance::HANDS_BEHIND:
            arms([](double s) {
                return ArmPose{.swing = 0.42, .out = s * 0.16, .elbow = -0.75, .twist = s * -2.1};
            });
            break;
        case Stance::TALKING:
        {
            const double beat = std::sin(9.0 * turn);
            pose.arms.at(1)   = {.swing = -0.28 + (0.08 * beat),
                                 .out   = 0.18,
                                 .elbow = -1.45 + (0.22 * std::sin((14.0 * turn) + 1.0)),
                                 .twist = -0.45 + (0.20 * beat)};
            pose.headNod += 0.04 * beat;
            break;
        }
    }
    if (look.wears(PersonPiece::BASKET))
    {
        pose.arms.at(0) = {.swing = -0.04, .out = -0.17, .elbow = -0.22, .twist = 0.3};
    }
}

void sit(PersonPose& pose, const Person& person, const PersonLook& look)
{
    const double turn = 2.0 * kPi * person.gait;
    // Down to the height of the seat, leaning back or over the knees.
    const bool over  = !look.wears(PersonPiece::SKIRT) && (person.self & 3U) == 0U;
    pose.shift       = Vec2d(0.0, kPersonKneeM - kPersonHipM + 0.015);
    pose.lean        = over ? 0.55 : -0.13 + (look.elder ? 0.12 : 0.0);
    pose.twist       = 0.07 * std::sin(turn);
    pose.headYaw     = 0.45 * std::sin((2.0 * turn) + static_cast<double>(person.self % 5U));
    pose.headNod     = (-0.7 * pose.lean) + 0.06;
    const double far = (person.self & 8U) != 0U ? 1.0 : -1.0;
    for (int side = 0; side < 2; ++side)
    {
        const auto   s     = static_cast<std::size_t>(side);
        const double sign  = sideOf(side);
        const double ahead = 0.47 + (sign * far > 0.0 ? 0.13 : 0.0);
        const double apart = look.woman ? 0.085 : 0.135;
        pose.legs.at(s)    = reach(pose, side, Vec3d(sign * apart, kPersonAnkleM, ahead), 0.0);
        pose.arms.at(s) =
            over
                ? ArmPose{.swing = -0.95, .out = sign * 0.10, .elbow = -1.05, .twist = sign * -0.65}
                : ArmPose{.swing = -0.22 - pose.lean,
                          .out   = sign * 0.10,
                          .elbow = -0.98,
                          .twist = sign * (sign * far > 0.0 ? -0.35 : -0.75)};
    }
}

// ---- The mesh -----------------------------------------------------------------------------------

/// A cross-section: an oval about a centre, flattened toward a box as `power` grows.
struct Ring
{
    Vec3d  centre{0.0};
    double across = 0.0;  // half its width along u
    double front  = 0.0;  // how far it reaches along +v and -v
    double back   = 0.0;
    double open   = 1.0;  // how much of the light all round gets here
};

/// A tube through some cross-sections, in order along its length.
struct Loft
{
    std::vector<Ring> rings;
    PersonPiece       piece = PersonPiece::TOP;
    int               side  = 0;  // for limbs: 0 at -x, 1 at +x
    Vec3d             u{1.0, 0.0, 0.0};
    Vec3d             v{0.0, 0.0, 1.0};
    double            power   = 2.0;
    int               columns = 12;
    int               finer   = 1;  // steps between one cross-section and the next
    /// Moves a point: from its angle round the tube (0 at +u, a quarter turn at +v), and itself.
    std::function<Vec3d(double, const Vec3d&)> shape = nullptr;
};

Ring blend(const Ring& a, const Ring& b, const Ring& c, const Ring& d, double t)
{
    // Catmull-Rom through b and c.
    const auto curve = [t](auto p, auto q, auto r, auto s) {
        const double t2 = t * t;
        const double t3 = t2 * t;
        return 0.5 * ((2.0 * q) + ((r - p) * t) + (((2.0 * p) - (5.0 * q) + (4.0 * r) - s) * t2) +
                      (((3.0 * q) - p - (3.0 * r) + s) * t3));
    };
    return {.centre = curve(a.centre, b.centre, c.centre, d.centre),
            .across = std::max(curve(a.across, b.across, c.across, d.across), 0.0),
            .front  = std::max(curve(a.front, b.front, c.front, d.front), 0.0),
            .back   = std::max(curve(a.back, b.back, c.back, d.back), 0.0),
            .open   = glm::mix(b.open, c.open, t)};
}

std::vector<Ring> refined(const std::vector<Ring>& rings, int finer)
{
    if (finer < 1)
    {
        // Every other one, or every third of many, but always the ends.
        const std::size_t step = rings.size() > 9 ? 3 : 2;
        std::vector<Ring> fewer;
        for (std::size_t i = 0; i < rings.size(); ++i)
        {
            if (i % step == 0 || i + 1 == rings.size())
            {
                fewer.push_back(rings[i]);
            }
        }
        return fewer;
    }
    std::vector<Ring> more;
    const std::size_t last = rings.size() - 1;
    for (std::size_t i = 0; i < last; ++i)
    {
        for (int k = 0; k < finer; ++k)
        {
            const std::size_t before = std::max<std::size_t>(i, 1) - 1;
            more.push_back(k == 0 ? rings[i]
                                  : blend(rings[before], rings[i], rings[i + 1],
                                          rings[std::min(i + 2, last)],
                                          static_cast<double>(k) / finer));
        }
    }
    more.push_back(rings[last]);
    return more;
}

std::uint32_t partOf(PersonPiece piece, int side, double y)
{
    using namespace person_part;  // NOLINT(google-build-using-namespace): the part names, just here
    switch (piece)
    {
        case PersonPiece::HEAD:
        case PersonPiece::NECK:
            return kHead;
        case PersonPiece::HAND:
        case PersonPiece::SLEEVE:
        case PersonPiece::BASKET:
            return side == 0 ? kArmL : kArmR;
        case PersonPiece::TROUSERS:
        case PersonPiece::LEG:
        case PersonPiece::SHOE:
            if (y > kPersonKneeM)
            {
                return side == 0 ? kThighL : kThighR;
            }
            return side == 0 ? kShinL : kShinR;
        case PersonPiece::HAIR_SHORT:
        case PersonPiece::HAIR_LONG:
        case PersonPiece::BUN:
        case PersonPiece::HAT:
        case PersonPiece::CAP:
        case PersonPiece::BEANIE:
            return kHair;
        case PersonPiece::TOP:
        case PersonPiece::SEAT:
        case PersonPiece::SKIRT:
        case PersonPiece::COAT:
        case PersonPiece::RUCKSACK:
        case PersonPiece::SATCHEL:
        case PersonPiece::SCARF:
            return kTorso;
    }
    return kTorso;
}

/// Builds the tube, smooth all round, closed where its end cross-sections are points.
void add(CpuMesh& mesh, const Loft& loft)
{
    const std::vector<Ring> rings   = refined(loft.rings, loft.finer);
    const auto              columns = static_cast<std::size_t>(loft.columns);
    std::vector<Vec3d>      points;
    points.reserve(rings.size() * columns);
    const auto bent = [&loft](double x) {
        return std::copysign(std::pow(std::abs(x), 2.0 / loft.power), x);
    };
    for (const Ring& ring : rings)
    {
        for (std::size_t k = 0; k < columns; ++k)
        {
            const double angle  = 2.0 * kPi * static_cast<double>(k) / loft.columns;
            const double toward = bent(std::sin(angle));
            const Vec3d  at     = ring.centre + (loft.u * (ring.across * bent(std::cos(angle)))) +
                                  (loft.v * (toward * (toward > 0.0 ? ring.front : ring.back)));
            points.push_back(loft.shape ? loft.shape(angle, at) : at);
        }
    }
    const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
    const auto at   = [&points, columns](std::size_t i, std::size_t k) {
        return points[(i * columns) + (k % columns)];
    };
    for (std::size_t i = 0; i < rings.size(); ++i)
    {
        const std::size_t before = i == 0 ? 0 : i - 1;
        const std::size_t after  = std::min(i + 1, rings.size() - 1);
        const bool        point  = std::max(rings[i].across, rings[i].front) < 0.004;
        const Vec3d       ends   = rings[after].centre - rings[before].centre;
        for (std::size_t k = 0; k < columns; ++k)
        {
            const Vec3d along  = at(after, k) - at(before, k);
            const Vec3d round  = at(i, k + 1) - at(i, k + columns - 1);
            Vec3d       normal = glm::cross(along, round);
            if (point || glm::dot(normal, normal) < 1e-14)
            {
                normal = i == 0 ? -ends : ends;
            }
            const Vec3d p = at(i, k);
            mesh.vertices.push_back(
                {.position = Vec3f(p),
                 .normal   = Vec3f(glm::normalize(normal)),
                 .uv = Vec2f(static_cast<float>(loft.piece), static_cast<float>(rings[i].open)),
                 .material = partOf(loft.piece, loft.side, p.y)});
        }
    }
    const auto index = [base, columns](std::size_t i, std::size_t k) {
        return base + static_cast<std::uint32_t>((i * columns) + (k % columns));
    };
    for (std::size_t i = 0; i + 1 < rings.size(); ++i)
    {
        for (std::size_t k = 0; k < columns; ++k)
        {
            mesh.indices.insert(mesh.indices.end(),
                                {index(i, k), index(i + 1, k), index(i, k + 1), index(i + 1, k),
                                 index(i + 1, k + 1), index(i, k + 1)});
        }
    }
}

/// A cross-section standing level at a height.
Ring level(double y, double across, double front, double back, double z = 0.0, double open = 1.0,
           double x = 0.0)
{
    return {.centre = Vec3d(x, y, z), .across = across, .front = front, .back = back, .open = open};
}

/// How finely each sort of tube is made.
struct Fineness
{
    int body;
    int head;
    int arm;
    int leg;
    int small;
    int finer;
};
constexpr std::array<Fineness, kPersonDetails> kFineness{{
    {.body = 24, .head = 20, .arm = 10, .leg = 12, .small = 10, .finer = 2},
    {.body = 10, .head = 10, .arm = 6, .leg = 7, .small = 6, .finer = 1},
    {.body = 7, .head = 6, .arm = 4, .leg = 5, .small = 4, .finer = 0},
}};

double bump(double x, double width)
{
    return std::exp(-(x * x) / (width * width));
}

const std::vector<Ring>& skull()
{
    static const std::vector<Ring> kSkull{
        level(1.508, 0.002, 0.002, 0.002, 0.050, 0.55),
        level(1.512, 0.022, 0.026, 0.030, 0.048, 0.60),
        level(1.522, 0.036, 0.042, 0.052, 0.040, 0.70),
        level(1.545, 0.050, 0.060, 0.070, 0.028, 0.90),
        level(1.575, 0.060, 0.074, 0.082, 0.018),
        level(1.605, 0.067, 0.081, 0.090, 0.012),
        level(1.640, 0.072, 0.084, 0.097, 0.008),
        level(1.675, 0.074, 0.086, 0.100, 0.004),
        level(1.705, 0.068, 0.077, 0.091, 0.000),
        level(1.727, 0.052, 0.058, 0.070, -0.004),
        level(1.739, 0.028, 0.032, 0.040, -0.006),
        level(1.743, 0.002, 0.002, 0.002, -0.006),
    };
    return kSkull;
}

/// Hair or a hat on the skull: its cross-sections above a height, a little larger.
std::vector<Ring> overSkull(double from, double thick)
{
    std::vector<Ring> rings;
    for (const Ring& ring : skull())
    {
        if (ring.centre.y < from)
        {
            continue;
        }
        Ring more = ring;
        more.centre.y += thick * std::clamp((ring.centre.y - 1.66) / 0.08, 0.0, 1.0) * 0.9;
        if (ring.across > 0.004)
        {
            more.across += thick;
            more.front += thick;
            more.back += thick;
        }
        more.open = 1.0;
        rings.push_back(more);
    }
    return rings;
}

void addHead(CpuMesh& person, const Fineness& fine)
{
    add(person, {.rings   = {level(1.40, 0.058, 0.050, 0.060, -0.012, 0.5),
                             level(1.455, 0.056, 0.050, 0.058, -0.006, 0.6),
                             level(1.50, 0.053, 0.050, 0.056, 0.002, 0.55),
                             level(1.55, 0.052, 0.048, 0.056, 0.004, 0.5),
                             level(1.60, 0.040, 0.030, 0.045, 0.0, 0.5)},
                 .piece   = PersonPiece::NECK,
                 .columns = fine.arm,
                 .finer   = 1});
    add(person,
        {.rings   = skull(),
         .piece   = PersonPiece::HEAD,
         .power   = 2.15,
         .columns = fine.head,
         .finer   = fine.finer,
         .shape   = [](double angle, const Vec3d& p) {
             // The nose, the brow and chin, the ears.
             const double ahead = bump(std::remainder(angle - (0.5 * kPi), 2.0 * kPi), 0.30);
             const double aside = std::abs(std::cos(angle));
             Vec3d        q     = p;
             q.z +=
                 ahead * ((0.020 * bump(p.y - 1.612, 0.016)) + (0.010 * bump(p.y - 1.630, 0.020)) +
                          (0.007 * bump(p.y - 1.530, 0.016)));
             q.x += std::copysign(0.014 * std::pow(aside, 12.0) * bump(p.y - 1.630, 0.026), p.x);
             return q;
         }});

    // Hair: a shell over the skull that dives under the skin where none grows. (The line it grows
    // to is drawn by shaders/person.frag.)
    const auto grown = [](double falls, double lowest) {
        return [falls, lowest](double angle, const Vec3d& p) {
            const double ahead  = std::sin(angle);  // 1 over the face
            const double face   = glm::smoothstep(0.30, 0.80, ahead);
            const double behind = glm::mix(lowest, falls, glm::smoothstep(-0.75, 0.1, ahead));
            const double brow   = 1.690 + (0.014 * std::abs(std::cos(angle)));
            const double line   = glm::mix(behind, brow, face);
            const double shows  = glm::smoothstep(line - 0.024, line + 0.014, p.y);
            const Vec3d  middle(0.0, p.y, -0.004);
            return glm::mix(middle + ((p - middle) * 0.45), p, shows);
        };
    };
    add(person, {.rings   = overSkull(1.52, 0.010),
                 .piece   = PersonPiece::HAIR_SHORT,
                 .columns = fine.head,
                 .finer   = fine.finer,
                 .shape   = grown(1.628, 1.548)});
    std::vector<Ring> locks{level(1.375, 0.040, 0.020, 0.030, -0.080, 0.7),
                            level(1.40, 0.076, 0.040, 0.050, -0.066, 0.8),
                            level(1.45, 0.086, 0.060, 0.066, -0.042, 0.8),
                            level(1.50, 0.083, 0.072, 0.082, -0.020, 0.9),
                            level(1.55, 0.080, 0.078, 0.092, -0.004)};
    for (const Ring& ring : overSkull(1.59, 0.013))
    {
        locks.push_back(ring);
    }
    add(person, {.rings   = locks,
                 .piece   = PersonPiece::HAIR_LONG,
                 .columns = fine.head,
                 .finer   = fine.finer,
                 .shape   = [](double angle, const Vec3d& p) {
                     // Open over the face, down on either side of it.
                     const double ahead = std::sin(angle);
                     const double face  = glm::smoothstep(0.45, 0.80, ahead);
                     const double shows = glm::mix(1.0, glm::smoothstep(1.682, 1.700, p.y), face);
                     const Vec3d  middle(0.0, p.y, -0.02);
                     return glm::mix(middle + ((p - middle) * 0.62), p, shows);
                 }});
    add(person, {.rings   = {level(1.640, 0.004, 0.004, 0.004, -0.112),
                             level(1.648, 0.030, 0.030, 0.030, -0.112),
                             level(1.672, 0.040, 0.040, 0.040, -0.116),
                             level(1.696, 0.030, 0.030, 0.030, -0.112),
                             level(1.706, 0.003, 0.003, 0.003, -0.108)},
                 .piece   = PersonPiece::BUN,
                 .columns = fine.small,
                 .finer   = 1});

    // A brimmed hat, a flat cap and a woollen one.
    const auto dip = [](double angle, const Vec3d& p) {
        const double out = std::hypot(p.x, p.z);
        return p + Vec3d(0.0,
                         -0.10 * std::max(out - 0.10, 0.0) *
                             (0.4 + (0.9 * std::pow(std::sin(angle), 2.0))),
                         0.0);
    };
    add(person,
        {.rings = {level(1.690, 0.078, 0.088, 0.100, 0.0, 0.5),
                   level(1.688, 0.150, 0.158, 0.160, 0.0, 0.6),
                   level(1.692, 0.153, 0.161, 0.163, 0.0),
                   level(1.697, 0.100, 0.110, 0.118, 0.0, 0.85),
                   level(1.704, 0.087, 0.097, 0.106, 0.0, 0.85),
                   level(1.735, 0.082, 0.092, 0.100, 0.0), level(1.765, 0.070, 0.082, 0.088, 0.0),
                   level(1.775, 0.050, 0.060, 0.064, 0.0), level(1.772, 0.003, 0.003, 0.003, 0.0)},
         .piece = PersonPiece::HAT,
         .columns = fine.head,
         .finer   = 1,
         .shape   = dip});
    add(person,
        {.rings   = {level(1.690, 0.076, 0.086, 0.100, 0.0, 0.6),
                     level(1.692, 0.090, 0.138, 0.110, 0.0, 0.8),
                     level(1.700, 0.093, 0.140, 0.114, 0.0), level(1.725, 0.092, 0.116, 0.112, 0.0),
                     level(1.750, 0.074, 0.076, 0.090, -0.004),
                     level(1.762, 0.040, 0.040, 0.050, -0.008),
                     level(1.764, 0.003, 0.003, 0.003, -0.008)},
         .piece   = PersonPiece::CAP,
         .columns = fine.head,
         .finer   = 1});
    const std::vector<Ring> wool{level(1.655, 0.080, 0.090, 0.104, 0.004, 0.8),
                                 level(1.660, 0.088, 0.098, 0.114, 0.004),
                                 level(1.690, 0.088, 0.099, 0.114, 0.002),
                                 level(1.698, 0.083, 0.095, 0.108, 0.002, 0.8),
                                 level(1.725, 0.076, 0.086, 0.100, -0.004),
                                 level(1.755, 0.050, 0.056, 0.070, -0.012),
                                 level(1.772, 0.022, 0.024, 0.030, -0.018),
                                 level(1.775, 0.003, 0.003, 0.003, -0.018)};
    add(person, {.rings = wool, .piece = PersonPiece::BEANIE, .columns = fine.head, .finer = 1});
}

void addBody(CpuMesh& person, const Fineness& fine)
{
    // From the hem over the hips, in at the waist, out over the ribs, and in over the shoulders.
    add(person,
        {.rings =
             {level(0.905, 0.120, 0.080, 0.080, 0.0, 0.4),
              level(0.885, 0.168, 0.112, 0.120, 0.0, 0.8), level(0.900, 0.174, 0.117, 0.127, 0.0),
              level(0.96, 0.171, 0.114, 0.124, 0.0), level(1.02, 0.161, 0.110, 0.110, 0.004),
              level(1.09, 0.151, 0.106, 0.098, 0.006, 0.95),
              level(1.16, 0.152, 0.110, 0.100, 0.004, 0.85),
              level(1.23, 0.161, 0.117, 0.109, 0.0, 0.75),
              level(1.30, 0.171, 0.119, 0.117, -0.004, 0.75),
              level(1.36, 0.180, 0.108, 0.116, -0.008, 0.85),
              level(1.405, 0.183, 0.088, 0.100, -0.012), level(1.434, 0.159, 0.074, 0.086, -0.014),
              level(1.455, 0.110, 0.064, 0.074, -0.012), level(1.478, 0.073, 0.058, 0.066, -0.008),
              level(1.497, 0.063, 0.055, 0.062, -0.004),
              level(1.495, 0.048, 0.042, 0.048, -0.004, 0.5)},
         .piece   = PersonPiece::TOP,
         .power   = 2.35,
         .columns = fine.body,
         .finer   = fine.finer});
    add(person,
        {.rings   = {level(0.818, 0.020, 0.040, 0.045, 0.0, 0.7),
                     level(0.832, 0.100, 0.080, 0.092, -0.002, 0.8),
                     level(0.870, 0.152, 0.100, 0.117, -0.002, 0.95),
                     level(0.92, 0.164, 0.106, 0.120, 0.0), level(1.00, 0.152, 0.100, 0.104, 0.0),
                     level(1.04, 0.140, 0.090, 0.094, 0.0)},
         .piece   = PersonPiece::SEAT,
         .power   = 2.3,
         .columns = fine.body,
         .finer   = 1});
    // A skirt hangs in folds that deepen toward its hem; the inside is turned up behind it.
    const auto pleats = [](double angle, const Vec3d& p) {
        const double down = std::clamp((0.98 - p.y) / 0.55, 0.0, 1.0);
        const double wave = std::cos((6.0 * angle) + (1.3 * std::sin(2.0 * angle))) +
                            (0.5 * std::cos((9.0 * angle) + 1.0));
        const double grow = 1.0 + (0.075 * down * wave);
        return Vec3d(p.x * grow, p.y, p.z * grow);
    };
    add(person,
        {.rings   = {level(0.46, 0.100, 0.090, 0.090, 0.0, 0.2),
                     level(0.352, 0.205, 0.190, 0.200, 0.0, 0.7),
                     level(0.350, 0.215, 0.200, 0.210, 0.0), level(0.50, 0.202, 0.180, 0.192, 0.0),
                     level(0.65, 0.190, 0.158, 0.172, 0.0), level(0.80, 0.181, 0.134, 0.150, 0.0),
                     level(0.90, 0.173, 0.116, 0.130, 0.0), level(1.00, 0.158, 0.105, 0.110, 0.0),
                     level(1.05, 0.145, 0.095, 0.095, 0.0)},
         .piece   = PersonPiece::SKIRT,
         .power   = 2.1,
         .columns = fine.finer > 1 ? 30 : fine.body,
         .finer   = 1,
         .shape   = fine.finer > 0 ? std::function(pleats) : nullptr});
    add(person,
        {.rings   = {level(0.72, 0.120, 0.090, 0.090, 0.0, 0.2),
                     level(0.642, 0.186, 0.142, 0.156, 0.0, 0.6),
                     level(0.640, 0.198, 0.152, 0.168, 0.0), level(0.74, 0.192, 0.142, 0.158, 0.0),
                     level(0.86, 0.186, 0.130, 0.143, 0.0), level(0.96, 0.179, 0.123, 0.131, 0.0),
                     level(1.05, 0.165, 0.116, 0.112, 0.004),
                     level(1.10, 0.140, 0.095, 0.090, 0.004)},
         .piece   = PersonPiece::COAT,
         .power   = 2.3,
         .columns = fine.body,
         .finer   = 1});
    add(person, {.rings   = {level(1.432, 0.070, 0.064, 0.070, -0.004, 0.5),
                             level(1.440, 0.090, 0.082, 0.086, -0.002, 0.8),
                             level(1.470, 0.092, 0.086, 0.086, 0.000),
                             level(1.505, 0.080, 0.076, 0.076, 0.002),
                             level(1.518, 0.062, 0.058, 0.060, 0.002, 0.6)},
                 .piece   = PersonPiece::SCARF,
                 .columns = fine.arm,
                 .finer   = 1});
}

void addArm(CpuMesh& person, const Fineness& fine, int side)
{
    const double x    = sideOf(side) * kPersonArmAcrossM;
    const auto   ring = [x](double y, double across, double front, double back, double z,
                            double open) { return level(y, across, front, back, z, open, x); };
    // The top of a sleeve leans in to the shoulder it is sewn to.
    const auto cap = [side](double y, double from, double across, double deep, double z) {
        return level(y, across, deep, deep, z, 1.0, sideOf(side) * from);
    };
    add(person,
        {.rings = {ring(0.900, 0.020, 0.020, 0.020, 0.002, 0.4),
                   ring(0.876, 0.029, 0.032, 0.032, 0.002, 0.7),
                   ring(0.886, 0.034, 0.037, 0.037, 0.002, 1.0),
                   ring(0.95, 0.036, 0.040, 0.039, 0.002, 0.95),
                   ring(1.04, 0.041, 0.045, 0.043, 0.001, 0.9),
                   ring(1.12, 0.042, 0.045, 0.046, -0.002, 0.85),
                   ring(1.21, 0.045, 0.049, 0.050, -0.004, 0.8),
                   ring(1.29, 0.047, 0.055, 0.055, -0.006, 0.8),
                   ring(1.345, 0.048, 0.058, 0.060, -0.008, 0.9),
                   cap(1.374, 0.182, 0.045, 0.054, -0.010), cap(1.396, 0.172, 0.038, 0.045, -0.012),
                   cap(1.411, 0.158, 0.028, 0.034, -0.013), cap(1.420, 0.146, 0.010, 0.014, -0.014),
                   cap(1.421, 0.142, 0.002, 0.002, -0.014)},
         .piece = PersonPiece::SLEEVE,
         .side  = side,
         .columns = fine.arm,
         .finer   = fine.finer});
    // The forearm, then the hand with its fingers a little curled.
    add(person, {.rings   = {ring(0.690, 0.003, 0.004, 0.004, 0.020, 0.8),
                             ring(0.698, 0.010, 0.018, 0.016, 0.018, 0.8),
                             ring(0.735, 0.014, 0.031, 0.026, 0.011, 0.9),
                             ring(0.775, 0.016, 0.040, 0.032, 0.005, 1.0),
                             ring(0.815, 0.017, 0.040, 0.034, 0.003, 1.0),
                             ring(0.850, 0.019, 0.029, 0.029, 0.002, 1.0),
                             ring(0.880, 0.021, 0.026, 0.026, 0.002, 1.0),
                             ring(0.950, 0.028, 0.032, 0.031, 0.002, 1.0),
                             ring(1.04, 0.036, 0.039, 0.038, 0.001, 1.0),
                             ring(1.12, 0.036, 0.038, 0.040, -0.002, 0.9),
                             ring(1.20, 0.040, 0.043, 0.043, -0.004, 0.8),
                             ring(1.27, 0.030, 0.034, 0.034, -0.004, 0.5)},
                 .piece   = PersonPiece::HAND,
                 .side    = side,
                 .columns = fine.arm,
                 .finer   = fine.finer});
    if (fine.finer > 0)
    {
        // The thumb.
        const double in = -sideOf(side);
        add(person, {.rings   = {level(0.762, 0.002, 0.002, 0.002, 0.056, 0.9, x + (in * 0.010)),
                                 level(0.768, 0.009, 0.010, 0.009, 0.054, 0.9, x + (in * 0.010)),
                                 level(0.795, 0.011, 0.011, 0.011, 0.046, 0.9, x + (in * 0.010)),
                                 level(0.835, 0.012, 0.012, 0.012, 0.024, 0.9, x + (in * 0.006))},
                     .piece   = PersonPiece::HAND,
                     .side    = side,
                     .columns = std::max(fine.small / 2, 4),
                     .finer   = 1});
    }
}

void addLeg(CpuMesh& person, const Fineness& fine, int side)
{
    const double x  = sideOf(side) * kPersonHipAcrossM;
    const auto ring = [x](double y, double across, double front, double back, double z = 0.0,
                          double open = 1.0) { return level(y, across, front, back, z, open, x); };
    add(person,
        {.rings = {ring(0.090, 0.034, 0.036, 0.036, 0.004, 0.4),
                   ring(0.050, 0.050, 0.060, 0.056, 0.006, 0.7),
                   ring(0.054, 0.056, 0.068, 0.063, 0.006, 0.9),
                   ring(0.13, 0.056, 0.061, 0.063, 0.000), ring(0.25, 0.058, 0.058, 0.067, -0.006),
                   ring(0.38, 0.060, 0.060, 0.070, -0.006), ring(0.48, 0.061, 0.067, 0.064, 0.000),
                   ring(0.60, 0.070, 0.077, 0.076, 0.000, 0.9),
                   ring(0.72, 0.078, 0.086, 0.089, 0.000, 0.88),
                   ring(0.82, 0.083, 0.092, 0.101, -0.002, 0.9),
                   ring(0.90, 0.079, 0.090, 0.104, -0.002, 0.9),
                   ring(0.95, 0.056, 0.066, 0.076, -0.002, 0.8)},
         .piece = PersonPiece::TROUSERS,
         .side  = side,
         .power = 2.1,
         .columns = fine.leg,
         .finer   = fine.finer});
    add(person,
        {.rings = {ring(0.050, 0.030, 0.034, 0.034, 0.0, 0.8), ring(0.10, 0.031, 0.034, 0.036, 0.0),
                   ring(0.18, 0.037, 0.037, 0.046, -0.004),
                   ring(0.30, 0.049, 0.045, 0.061, -0.008, 0.9),
                   ring(0.40, 0.050, 0.047, 0.058, -0.004, 0.7),
                   ring(0.48, 0.051, 0.055, 0.052, 0.0, 0.5),
                   ring(0.60, 0.062, 0.068, 0.066, 0.0, 0.3),
                   ring(0.72, 0.050, 0.055, 0.055, 0.0, 0.2)},
         .piece = PersonPiece::LEG,
         .side  = side,
         .columns = fine.arm,
         .finer   = 1});
    // A shoe, from its toe to its heel, turned out a little and flat underneath.
    const double turned = sideOf(side) * 0.13;
    const auto   sole   = [x](double z, double across, double high) {
        return Ring{.centre = Vec3d(x, 0.42 * high, z),
                    .across = across,
                    .front  = 0.58 * high,
                    .back   = 0.42 * high,
                    .open   = 0.9};
    };
    add(person,
        {.rings = {sole(0.205, 0.004, 0.014), sole(0.198, 0.024, 0.036), sole(0.170, 0.040, 0.050),
                   sole(0.120, 0.047, 0.062), sole(0.070, 0.044, 0.084), sole(0.025, 0.038, 0.112),
                   sole(-0.020, 0.036, 0.118), sole(-0.055, 0.034, 0.108),
                   sole(-0.075, 0.024, 0.080), sole(-0.080, 0.004, 0.040)},
         .piece = PersonPiece::SHOE,
         .side  = side,
         .u     = Vec3d(1.0, 0.0, 0.0),
         .v     = Vec3d(0.0, 1.0, 0.0),
         .power = 2.7,
         .columns = fine.small,
         .finer   = 1,
         .shape   = [x, turned](double, const Vec3d& p) {
             const Vec3d foot(x, 0.0, 0.0);
             return foot + aboutY(p - foot, turned);
         }});
}

void addThings(CpuMesh& person, const Fineness& fine)
{
    // A rucksack against the back, its lid rounded over the top.
    add(person, {.rings   = {level(0.975, 0.060, 0.030, 0.040, -0.185, 0.5),
                             level(0.985, 0.125, 0.060, 0.070, -0.185, 0.6),
                             level(1.06, 0.146, 0.072, 0.100, -0.185, 0.8),
                             level(1.20, 0.146, 0.072, 0.098, -0.185),
                             level(1.34, 0.136, 0.072, 0.086, -0.185),
                             level(1.355, 0.142, 0.074, 0.094, -0.185),
                             level(1.41, 0.126, 0.066, 0.074, -0.182),
                             level(1.435, 0.060, 0.030, 0.034, -0.180)},
                 .piece   = PersonPiece::RUCKSACK,
                 .power   = 3.4,
                 .columns = fine.finer > 1 ? 14 : 8,
                 .finer   = 1});
    // A basket under the hand of -x, its handle over the fingers.
    const double x = -kPersonArmAcrossM;
    add(person, {.rings   = {level(0.390, 0.003, 0.003, 0.003, 0.02, 0.5, x),
                             level(0.392, 0.085, 0.130, 0.130, 0.02, 0.6, x),
                             level(0.46, 0.104, 0.160, 0.160, 0.02, 0.9, x),
                             level(0.545, 0.114, 0.178, 0.178, 0.02, 1.0, x),
                             level(0.555, 0.112, 0.176, 0.176, 0.02, 1.0, x),
                             level(0.548, 0.100, 0.162, 0.162, 0.02, 0.8, x),
                             level(0.525, 0.060, 0.090, 0.090, 0.02, 0.5, x),
                             level(0.522, 0.003, 0.003, 0.003, 0.02, 0.5, x)},
                 .piece   = PersonPiece::BASKET,
                 .side    = 0,
                 .columns = fine.finer > 1 ? 16 : 8,
                 .finer   = 1});
    if (fine.finer > 0)
    {
        std::vector<Ring> hoop;
        const int         steps = fine.finer > 1 ? 10 : 6;
        for (int i = 0; i <= steps; ++i)
        {
            const double angle = kPi * i / steps;
            hoop.push_back({.centre = Vec3d(x, 0.54 + (0.20 * std::sin(angle)),
                                            0.02 + (0.165 * std::cos(angle))),
                            .across = 0.010,
                            .front  = 0.007,
                            .back   = 0.007});
        }
        // Its cross-sections all stand upright: good enough for a withy a finger thick.
        add(person, {.rings   = hoop,
                     .piece   = PersonPiece::BASKET,
                     .side    = 0,
                     .v       = Vec3d(0.0, 1.0, 0.0),
                     .columns = 4,
                     .finer   = 1});
    }
    // A bag on a strap, against the hip of +x.
    add(person, {.rings   = {level(0.755, 0.004, 0.060, 0.060, -0.03, 0.6, 0.200),
                             level(0.765, 0.036, 0.110, 0.110, -0.03, 0.7, 0.200),
                             level(0.86, 0.042, 0.122, 0.122, -0.03, 0.9, 0.200),
                             level(0.945, 0.034, 0.118, 0.118, -0.03, 1.0, 0.196),
                             level(0.955, 0.004, 0.090, 0.090, -0.03, 1.0, 0.192)},
                 .piece   = PersonPiece::SATCHEL,
                 .power   = 3.6,
                 .columns = fine.finer > 1 ? 12 : 8,
                 .finer   = 1});
}

/// What a draw from 0 to 1 comes to: the first of `choices` that it is below, or else the last
/// thing.
template <typename T>
T drawn(double draw, std::initializer_list<std::pair<double, T>> choices, T otherwise)
{
    for (const auto& [below, what] : choices)
    {
        if (draw < below)
        {
            return what;
        }
    }
    return otherwise;
}

/// Their build: a man or a woman, how old, how stout and how broad.
void giveBuild(PersonLook& look, SplitMix64& rng)
{
    look.woman       = rng.uniform() < 0.5;
    const double age = rng.uniform();
    look.young       = age < 0.09;
    look.elder       = age > 0.78;

    look.stout     = static_cast<float>(std::clamp(
        rng.uniform(-1.0, 0.7) + (look.elder ? 0.3 : 0.0) - (look.young ? 0.6 : 0.0), -1.0, 1.0));
    look.shoulders = static_cast<float>(((look.woman ? 0.885 : 1.0) * rng.uniform(0.96, 1.05)) -
                                        (look.young ? 0.05 : 0.0));
    look.hips      = static_cast<float>((look.woman ? 1.05 : 0.97) * rng.uniform(0.97, 1.05));
}

struct Skirts
{
    bool skirt = false;
    bool dress = false;  // a skirt of one piece with the top
};

/// What everybody wears: a top, shoes, and trousers or a skirt.
Skirts clothe(PersonLook& look, const Person& person, SplitMix64& rng)
{
    look.top             = faded(kTops.at(person.clothes % kPersonClothes), rng);
    look.accent          = faded(pick(kAccents, rng), rng);
    const double legwear = rng.uniform();
    const bool   skirt   = look.woman && legwear < (look.elder ? 0.6 : 0.42);
    const bool   dress   = skirt && legwear < 0.16;
    if (dress)
    {
        look.bottom = look.top;
    }
    else
    {
        look.bottom = faded(skirt ? pick(kSkirts, rng) : pick(kTrousers, rng), rng);
    }
    look.hem    = static_cast<float>(rng.uniform(look.elder ? 0.94 : 0.80, 1.10));
    look.pieces = bit(PersonPiece::HEAD) | bit(PersonPiece::NECK) | bit(PersonPiece::HAND) |
                  bit(PersonPiece::TOP) | bit(PersonPiece::SLEEVE) | bit(PersonPiece::SHOE);
    look.pieces |= skirt ? bit(PersonPiece::SKIRT) | bit(PersonPiece::LEG)
                         : bit(PersonPiece::SEAT) | bit(PersonPiece::TROUSERS);
    return {.skirt = skirt, .dress = dress};
}

/// Their hair, and what is on it.
void giveHair(PersonLook& look, SplitMix64& rng)
{
    // Grey with age, and seldom fair.
    const double shade  = rng.uniform();
    const int    colour = look.elder ? drawn(shade, {{0.5, 4}}, 5)
                                     : drawn(shade, {{0.34, 0}, {0.70, 1}, {0.86, 2}}, 3);
    look.hair           = static_cast<std::uint8_t>(colour);
    look.beard          = !look.woman && !look.young && rng.uniform() < 0.30;
    const double cut    = rng.uniform();
    const double onIt   = rng.uniform();

    std::uint32_t worn = 0;
    if (onIt < 0.13)
    {
        worn = bit(PersonPiece::HAT);
    }
    else if (!look.woman && onIt > 0.86)
    {
        worn = bit(PersonPiece::CAP);
    }
    else if (onIt > 0.60 && onIt < 0.67)
    {
        worn = bit(PersonPiece::BEANIE);
    }
    const bool isLong = look.woman && cut < 0.52;
    const bool bun    = look.woman && !isLong && cut < 0.84 && worn != bit(PersonPiece::BEANIE);
    look.pieces |= isLong ? bit(PersonPiece::HAIR_LONG) : bit(PersonPiece::HAIR_SHORT);
    look.pieces |= bun ? bit(PersonPiece::BUN) : 0U;
    if (worn != 0U)
    {
        // Leather, straw, loden and felt.
        const std::array<Vec3f, 4> plain{kAccents[0], kAccents[1], kAccents[2], kAccents[3]};
        look.accent = faded(pick(plain, rng), rng);
    }
    look.pieces |= worn;
}

/// A coat or a jacket over it, or sleeves rolled up; and perhaps a scarf.
void giveLayers(PersonLook& look, bool sitting, bool dress, SplitMix64& rng)
{
    const double over = rng.uniform();
    const bool   coat = !dress && over < 0.17;
    look.open         = !dress && over < 0.44;
    // Somebody sitting has their coat open and its tails behind them.
    look.pieces |= coat && !sitting ? bit(PersonPiece::COAT) : 0U;
    if (!look.open)
    {
        look.sleeves =
            drawn(rng.uniform(), {{0.34, Sleeves::ROLLED}, {0.46, Sleeves::SHORT}}, Sleeves::LONG);
        // Nothing knitted has short sleeves.
        const double knitted = look.sleeves == Sleeves::LONG ? 0.50 : 0.0;
        look.pattern =
            drawn(rng.uniform(),
                  {{0.24, Pattern::CHECK}, {0.34, Pattern::STRIPES}, {knitted, Pattern::KNITTED}},
                  Pattern::PLAIN);
    }
    const bool scarf = rng.uniform() < 0.12 && look.sleeves == Sleeves::LONG;
    look.pieces |= scarf ? bit(PersonPiece::SCARF) : 0U;
}

/// How somebody standing or sitting holds themselves.
Stance stanceOf(const PersonLook& look, bool skirt, double manner)
{
    const auto stance = drawn(manner,
                              {{0.24, Stance::EASY},
                               {0.42, Stance::POCKETS},
                               {0.58, Stance::ARMS_CROSSED},
                               {0.72, Stance::HAND_ON_HIP},
                               {look.elder ? 0.90 : 0.78, Stance::HANDS_BEHIND}},
                              Stance::TALKING);
    return skirt && stance == Stance::POCKETS ? Stance::EASY : stance;
}

}  // namespace

PersonLook lookOf(const Person& person)
{
    const bool sitting = person.doing == Activity::SITTING;
    PersonLook look;
    SplitMix64 rng(hashSeed(person.self, 0xC107E5U));
    giveBuild(look, rng);
    const Skirts wears = clothe(look, person, rng);
    giveHair(look, rng);
    giveLayers(look, sitting, wears.dress, rng);

    // What they carry, if they are on their feet.
    const double load = rng.uniform();
    if (!sitting)
    {
        look.pieces |= drawn(load,
                             {{0.20, bit(PersonPiece::RUCKSACK)},
                              {0.34, bit(PersonPiece::SATCHEL)},
                              {0.50, bit(PersonPiece::BASKET)}},
                             0U);
    }
    const double manner = rng.uniform();
    if (person.doing == Activity::WALKING)
    {
        look.stance = manner < 0.14 ? Stance::POCKETS : Stance::EASY;
    }
    else
    {
        look.stance = stanceOf(look, wears.skirt, manner);
    }
    return look;
}

PersonPose poseOf(const Person& person, const PersonLook& look)
{
    PersonPose pose;
    switch (person.doing)
    {
        case Activity::WALKING:
            walk(pose, person, look);
            break;
        case Activity::STANDING:
            stand(pose, person, look);
            break;
        case Activity::SITTING:
            sit(pose, person, look);
            break;
    }
    return pose;
}

Vec3d ankleOf(const PersonPose& pose, int side)
{
    const LegPose& leg   = pose.legs.at(static_cast<std::size_t>(side));
    const Vec3d    shank = aboutX(Vec3d(0.0, -kShankM, 0.0), leg.knee);
    return hipJoint(pose, side) +
           aboutZ(aboutX(Vec3d(0.0, -kThighM, 0.0) + shank, leg.hip), leg.out);
}

CpuMesh buildPersonMesh(int coarseness)
{
    const Fineness& fine =
        kFineness.at(static_cast<std::size_t>(std::clamp(coarseness, 0, kPersonDetails - 1)));
    CpuMesh person;
    addHead(person, fine);
    addBody(person, fine);
    for (int side = 0; side < 2; ++side)
    {
        addArm(person, fine, side);
        addLeg(person, fine, side);
    }
    addThings(person, fine);
    return person;
}

}  // namespace StarshipSimulator
