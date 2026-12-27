#include "StarshipSimulator/core/physics/Passenger.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <span>

#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/PlayerController.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/train_mesh.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kBodyM = 0.20;  // half as wide as someone going sideways through a crowd
constexpr double kWallM = car_layout::kWallM - kBodyM;  // as near as they get to a wall
constexpr double kStepM = 0.04;  // the walk is worked out in steps no longer than this

// In at a door, measured out from the car's middle.
constexpr double kReachM     = 1.72;  // someone on the platform this near is at the door
constexpr double kAgainstM   = 1.50;  // beside the car, against its side
constexpr double kOverSillM  = 1.36;  // past here one is more out than in when the doors shut
constexpr double kOutM       = 1.78;  // and here one is on the platform
constexpr double kFootUpM    = 1.68;  // between these one goes up the step
constexpr double kFootInM    = 1.16;
constexpr double kPassable   = 0.85;  // how far open the doors must be
constexpr double kLineUpMS   = 1.5;   // how fast one is steered clear of the door's edge
constexpr double kHurryMS    = 2.0;   // and out of the way of a closing one
constexpr double kDoorSlackM = 0.10;

constexpr double kAisleRunMS  = 2.4;   // nobody runs faster than this in a train
constexpr double kAlongShare  = 0.77;  // going more nearly along the car than this (a cosine)...
constexpr double kToAislePerS = 4.0;   // ...one keeps to the aisle, this briskly
constexpr double kSitS        = 0.7;
constexpr double kSitReachM   = 1.35;
constexpr double kSeatEyeM    = 1.2;   // above the floor
constexpr double kSeatHeadM   = 0.36;  // in front of the seat's back
constexpr double kEyeSettleS  = 0.12;

/// Something to walk round, seen from above.
struct Block
{
    Vec2d low{0.0};
    Vec2d high{0.0};
};

/// Which way a car's own axes run, as its train goes: the last one is turned about.
double turnOf(const Tram& car)
{
    return car.last ? -1.0 : 1.0;
}

/// The side its doors open on, as the train goes; 0 between platforms.
double doorSideOf(const Tram& car)
{
    return car.doorSide * turnOf(car);
}

/// How far along the car the door nearest to `z` is, as the train goes.
double nearestDoor(const Tram& car, double z)
{
    double nearest = std::numeric_limits<double>::infinity();
    for (const car_layout::Opening& door : car_layout::doors(car.kind == CarKind::DRIVING))
    {
        const double at = door.z * turnOf(car);
        nearest         = std::abs(at - z) < std::abs(nearest - z) ? at : nearest;
    }
    return nearest;
}

constexpr double kDoorHalfM  = car_layout::kCoachDoors[0].half;
constexpr double kDoorClearM = kDoorHalfM - kBodyM;

/// Moves somebody out of whatever they have walked into.
Vec2d clearOf(const Block& block, const Vec2d& at)
{
    const Vec2d  nearest = glm::clamp(at, block.low, block.high);
    const Vec2d  away    = at - nearest;
    const double far     = glm::length(away);
    if (far >= kBodyM)
    {
        return at;
    }
    if (far > 1e-9)
    {
        return nearest + (away * (kBodyM / far));
    }
    // Right inside it: out at the nearest side.
    const std::array<double, 4> through{at.x - block.low.x, block.high.x - at.x, at.y - block.low.y,
                                        block.high.y - at.y};
    const auto                  side = std::ranges::min_element(through) - through.begin();
    switch (side)
    {
        case 0:
            return {block.low.x - kBodyM, at.y};
        case 1:
            return {block.high.x + kBodyM, at.y};
        case 2:
            return {at.x, block.low.y - kBodyM};
        default:
            return {at.x, block.high.y + kBodyM};
    }
}

/// The nearest place to `at` where there is room to stand between a car's walls, seats and poles,
/// in the car's own axes.
Vec2d roomAt(bool driving, Vec2d at)
{
    const auto around = [&](double x0, double x1, double z0, double z1) {
        // The same to both sides of the aisle.
        at = clearOf({.low = Vec2d(x0, z0), .high = Vec2d(x1, z1)}, at);
        at = clearOf({.low = Vec2d(-x1, z0), .high = Vec2d(-x0, z1)}, at);
    };
    for (int pass = 0; pass < 3; ++pass)
    {
        for (const car_layout::SeatRow& row : car_layout::seats(driving))
        {
            const double front = row.back + (row.facing * car_layout::kSeatDeepM);
            around(car_layout::kSeatAisleM, car_layout::kWallM, std::min(row.back, front),
                   std::max(row.back, front));
        }
        for (const double z : car_layout::poles(driving))
        {
            around(car_layout::kPoleM - car_layout::kPoleHalfM,
                   car_layout::kPoleM + car_layout::kPoleHalfM, z - car_layout::kPoleHalfM,
                   z + car_layout::kPoleHalfM);
        }
        at.x = std::clamp(at.x, -kWallM, kWallM);
        at.y = std::clamp(at.y, car_layout::kBackWallM + kBodyM,
                          car_layout::frontWall(driving) - kBodyM);
    }
    return at;
}

/// What somebody wants, on the level: a direction no longer than 1.
Vec3d wishOf(const MoveIntent& intent, const LookRig& look)
{
    const Vec3d  wish = (look.horizontalForward() * intent.forward) + (look.right() * intent.right);
    const double length = glm::length(wish);
    return length > 1.0 ? wish / length : wish;
}

}  // namespace

Passenger Passenger::inSeat(const TrainSeat& seat)
{
    Passenger someone;
    someone.place_   = seat;
    someone.seated_  = true;
    someone.groundM_ = kPlatformRiseM - kCarFloorM;
    return someone;
}

std::optional<Passenger> Passenger::steppingIn(std::span<const Tram> trams, const Vec3d& feet,
                                               const Vec3d& wish, double eyeHeight)
{
    if (glm::length(wish) < 1e-3)
    {
        return std::nullopt;
    }
    for (const Tram& car : trams)
    {
        if (car.doorsOpen < kPassable || car.doorSide == 0.0 ||
            glm::distance(car.position, feet) > kCarBodyLengthM)
        {
            continue;
        }
        const SeatView view   = seatIn(car, {.x = 0.0, .z = 0.0, .eyeM = 0.0});
        const Vec3d    left   = glm::cross(view.up, view.forward);
        const Vec3d    from   = feet - view.eye;
        const double   side   = doorSideOf(car);
        const double   out    = glm::dot(from, left) * side;
        const double   along  = glm::dot(from, view.forward);
        const double   height = glm::dot(from, view.up);
        const double   inward = -glm::dot(glm::normalize(wish), left) * side;
        if (out < kWallM || out > kReachM || height < -1.2 || height > 0.3 || inward < 0.35 ||
            std::abs(along - nearestDoor(car, along)) > kDoorHalfM + kDoorSlackM)
        {
            continue;
        }
        Passenger someone;
        someone.place_     = {.line  = car.line,
                              .train = static_cast<int>(car.train),
                              .car   = static_cast<int>(car.car),
                              .x     = out * side,
                              .z     = along};
        someone.eyeHeight_ = eyeHeight;
        someone.groundM_   = height;
        // Their eyes stay where they are, and settle from there.
        someone.eyeLagM_    = height - someone.footing(car);
        someone.place_.eyeM = height + eyeHeight;
        return someone;
    }
    return std::nullopt;
}

double Passenger::footing(const Tram& car) const
{
    const double out = place_.x * doorSideOf(car);
    return groundM_ * glm::smoothstep(kFootInM, kFootUpM, out);
}

void Passenger::putEye(const Vec3d& eye)
{
    place_.x    = eye.x;
    place_.eyeM = eye.y;
    place_.z    = eye.z;
}

void Passenger::step(const MoveIntent& intent, const LookRig& look, const Tram& car,
                     const PlayerSettings& settings, double dt)
{
    if (!(dt > 0.0) || outside_)
    {
        return;
    }
    if (move_)
    {
        Move& move = *move_;
        move.sinceS += dt;
        putEye(glm::mix(move.from, move.to, glm::smoothstep(0.0, kSitS, move.sinceS)));
        if (move.sinceS >= kSitS)
        {
            seated_ = move.sits;
            move_.reset();
        }
        return;
    }
    const Vec3d wish = wishOf(intent, look);
    if (seated_)
    {
        if (glm::length(wish) > 0.0)
        {
            getUp(settings);
        }
        return;
    }

    const double tall = intent.crouch ? settings.crouchHeight : settings.eyeHeight;
    eyeHeight_ += (tall - eyeHeight_) * (1.0 - std::exp(-dt / settings.crouchTime));
    const double   onFeet = intent.fast ? kAisleRunMS : settings.walkSpeed;
    const double   speed  = intent.crouch ? settings.crouchSpeed : onFeet;
    const SeatView view   = seatIn(car, place_);
    Vec2d          wanted =
        Vec2d(glm::dot(wish, glm::cross(view.up, view.forward)), glm::dot(wish, view.forward)) *
        speed;
    // Whoever walks down a car keeps to the aisle, though they look out of the windows as they go,
    // and does not end up between the seats.
    if (std::abs(place_.x) <= kWallM && std::abs(wanted.y) > kAlongShare * glm::length(wanted))
    {
        wanted.x = std::clamp(-place_.x * kToAislePerS, -speed, speed);
    }
    velocity_ += (wanted - velocity_) * (1.0 - std::exp(-dt / settings.responseTime));

    const Vec2d  before = Vec2d(place_.x, place_.z);
    const double far    = glm::length(velocity_) * dt;
    const int    pieces = std::max(1, static_cast<int>(std::ceil(far / kStepM)));
    for (int i = 0; i < pieces && !outside_; ++i)
    {
        walk(velocity_ * (dt / pieces), car, dt / pieces);
    }
    velocity_ = (Vec2d(place_.x, place_.z) - before) / dt;
    eyeLagM_ *= std::exp(-dt / kEyeSettleS);
    place_.eyeM = footing(car) + eyeLagM_ + eyeHeight_;
}

void Passenger::walk(const Vec2d& by, const Tram& car, double dt)
{
    const double turn   = turnOf(car);
    const double side   = doorSideOf(car);
    const double before = place_.x * side;
    const double door   = nearestDoor(car, place_.z);
    const bool   open   = side != 0.0 && car.doorsOpen >= kPassable;
    const bool   inside = before <= kWallM + 1e-9;
    Vec2d        at     = Vec2d(place_.x, place_.z) + by;
    double       out    = at.x * side;
    if ((open && std::max(before, out) > kWallM &&
         std::abs(at.y - door) <= kDoorHalfM + kDoorSlackM) ||
        (side != 0.0 && !inside))
    {
        // In the doorway: in line with it first, then through.
        const double off  = at.y - door;
        const double over = std::abs(off) - kDoorClearM;
        if (over > 0.0)
        {
            at.y -= std::copysign(std::min(over, kLineUpMS * dt), off);
            if (over > kLineUpMS * dt)
            {
                out = inside ? std::min(out, kWallM) : std::max(out, std::min(before, kAgainstM));
            }
        }
        if (!open)
        {
            // The doors are closing: out of their way, to whichever side is nearer.
            out = before > kOverSillM ? before + (kHurryMS * dt)
                                      : std::max(before - (kHurryMS * dt), kWallM);
        }
        place_.x = out * side;
        place_.z = at.y;
        outside_ = out > kOutM;
        if (out > kWallM)
        {
            return;
        }
        at.x = place_.x;
    }
    const Vec2d room = roomAt(car.kind == CarKind::DRIVING, at * turn) * turn;
    place_.x         = room.x;
    place_.z         = room.y;
}

bool Passenger::sitOrStand(const Tram& car, const LookRig& look, const PlayerSettings& settings)
{
    if (move_)
    {
        return true;
    }
    if (seated_)
    {
        getUp(settings);
        return true;
    }
    if (std::abs(place_.x) > kWallM + 1e-9)
    {
        return false;
    }
    // The one they are looking at, of those within reach.
    const double   turn = turnOf(car);
    const SeatView view = seatIn(car, place_);
    const Vec3d    gaze = look.horizontalForward();
    const Vec2d    here(place_.x, place_.z);
    const Vec2d    ahead(glm::dot(gaze, glm::cross(view.up, view.forward)),
                         glm::dot(gaze, view.forward));
    const Vec2d    wanted  = here + (ahead * 0.45);
    double         nearest = std::numeric_limits<double>::infinity();
    Vec2d          seat(0.0);
    for (const car_layout::SeatRow& row : car_layout::seats(car.kind == CarKind::DRIVING))
    {
        for (const double across : car_layout::kSeatsAcrossM)
        {
            for (const double way : {-1.0, 1.0})
            {
                const Vec2d  at = Vec2d(way * across, row.back + (row.facing * kSeatHeadM)) * turn;
                const double away = glm::distance(at, wanted);
                if (glm::distance(at, here) < kSitReachM && away < nearest)
                {
                    nearest = away;
                    seat    = at;
                }
            }
        }
    }
    if (!std::isfinite(nearest))
    {
        return false;
    }
    velocity_ = Vec2d(0.0);
    eyeLagM_  = 0.0;
    move_     = Move{.from = eye(), .to = Vec3d(seat.x, kSeatEyeM, seat.y), .sits = true};
    return true;
}

void Passenger::getUp(const PlayerSettings& settings)
{
    // Into the aisle, which is clear all along the car.
    velocity_  = Vec2d(0.0);
    eyeHeight_ = settings.eyeHeight;
    move_      = Move{.from = eye(), .to = Vec3d(0.0, eyeHeight_, place_.z), .sits = false};
}

}  // namespace StarshipSimulator
