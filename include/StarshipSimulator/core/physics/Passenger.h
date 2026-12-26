#pragma once

#include <optional>
#include <span>

#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/PlayerController.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator
{

/// Someone aboard a train, on their feet or in a seat. Where they are is measured in their car, so
/// they go where it goes; they walk between its seats, and in and out at its doors while those are
/// open. Every length is in the car as the train goes: x to its left, z ahead (TrainSeat).
class Passenger
{
public:
    /// In a seat already, wherever the train is.
    [[nodiscard]] static Passenger inSeat(const TrainSeat& seat);

    /// Whoever walks up to an open door from the platform and means to go in. `feet` is where they
    /// stand, `wish` where they want to go (any length), `eyeHeight` how tall they are at present.
    [[nodiscard]] static std::optional<Passenger> steppingIn(std::span<const Tram> trams,
                                                             const Vec3d& feet, const Vec3d& wish,
                                                             double eyeHeight);

    /// Walks, or is carried where they sit; asking to move gets them up. `car` is the one they are
    /// in (carOf).
    void step(const MoveIntent& intent, const LookRig& look, const Tram& car,
              const PlayerSettings& settings, double dt);

    /// Sits down in the nearest seat, or gets up. False if there is no seat within reach.
    bool sitOrStand(const Tram& car, const LookRig& look, const PlayerSettings& settings);

    /// Where their eyes are in the car.
    [[nodiscard]] const TrainSeat& place() const { return place_; }
    [[nodiscard]] bool             seated() const { return seated_; }
    /// Out at a door and on the platform: no passenger any longer.
    [[nodiscard]] bool outside() const { return outside_; }
    /// How fast they walk, in the car (m/s).
    [[nodiscard]] double speed() const { return glm::length(velocity_); }
    /// How high their eyes are above their feet.
    [[nodiscard]] double eyeHeight() const { return eyeHeight_; }

private:
    /// Sitting down or getting up: from one place to another, in a moment.
    struct Move
    {
        Vec3d  from{0.0};
        Vec3d  to{0.0};
        double sinceS = 0.0;
        bool   sits   = false;
    };

    [[nodiscard]] Vec3d eye() const { return {place_.x, place_.eyeM, place_.z}; }
    void                putEye(const Vec3d& eye);
    void                getUp(const PlayerSettings& settings);
    void                walk(const Vec2d& by, const Tram& car, double dt);
    /// How high the floor or the step under their feet is above the car's floor.
    [[nodiscard]] double footing(const Tram& car) const;

    TrainSeat           place_;
    Vec2d               velocity_{0.0};  // left, ahead
    double              eyeHeight_ = 1.7;
    double              groundM_   = 0.0;  // the platform they came from, against the car's floor
    double              eyeLagM_   = 0.0;  // how far their eyes have yet to follow their feet up
    bool                seated_    = false;
    bool                outside_   = false;
    std::optional<Move> move_;
};

}  // namespace StarshipSimulator
