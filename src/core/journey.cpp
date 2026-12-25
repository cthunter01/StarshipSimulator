#include "StarshipSimulator/core/journey.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator
{

namespace
{

constexpr double kPosesPerSecond = 30.0;
constexpr double kSmoothingS     = 0.55;    // standard deviation of the final smoothing
constexpr double kClimbM         = 0.62;    // of the way to the axis: how straight up it starts
constexpr double kOffAxisM       = 380.0;   // passes this far to one side of the axis
constexpr double kOffAxisShare   = 0.2;     // or this share of the way to it, in a small habitat
constexpr double kFullCrossingM  = 3900.0;  // a crossing shorter than this takes less time ...
constexpr double kPaceExponent   = 0.15;    // ... though not much less
// Along a torus's tube: how far in from its middle line, toward the hub, and to one side of it, in
// tube radii: over the trees and past the spokes.
constexpr double kTubeRise = 0.22;
constexpr double kTubeSide = 0.36;
// Flying low over the landmark the view would whip round after it: it falls behind a little
// instead, and catches up while landing.
constexpr double kQuickestSwing = degreesToRadians(33.0) / kPosesPerSecond;
constexpr double kLookFovDeg    = 50.0;
constexpr double kFlyFovDeg     = 58.0;
constexpr double kBackFovDeg    = 38.0;  // a longer lens, for the place one came from

double ease(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * t * ((t * ((t * 6.0) - 15.0)) + 10.0);
}

/// The camera looking along `forward` with the top of the picture as near `up` as it can be.
Quatd facing(const Vec3d& forward, const Vec3d& up)
{
    const Vec3d f     = glm::normalize(forward);
    const Vec3d right = glm::normalize(glm::cross(f, up));
    return glm::normalize(glm::quat_cast(Mat3d(right, glm::cross(right, f), -f)));
}

Vec3d topOf(const Quatd& orientation)
{
    return orientation * Vec3d(0.0, 1.0, 0.0);
}

/// Turns an orientation the shortest way to look along `forward`, by `most` radians at most, adding
/// no roll of its own.
Quatd swungTo(const Quatd& orientation, const Vec3d& forward, double most)
{
    const Vec3d  from = orientation * Vec3d(0.0, 0.0, -1.0);
    const Vec3d  to   = glm::normalize(forward);
    const Vec3d  axis = glm::cross(from, to);
    const double sine = glm::length(axis);
    if (sine < 1e-9)
    {
        return orientation;
    }
    const double angle = std::min(std::atan2(sine, glm::dot(from, to)), most);
    return glm::normalize(glm::angleAxis(angle, axis / sine) * orientation);
}

/// The roll about the view that would bring the top of the picture to `up`.
double rollTo(const Quatd& orientation, const Vec3d& up)
{
    const Vec3d forward = orientation * Vec3d(0.0, 0.0, -1.0);
    const Vec3d top     = topOf(orientation);
    const Vec3d wanted  = topOf(facing(forward, up));
    return std::atan2(glm::dot(glm::cross(top, wanted), forward), glm::dot(top, wanted));
}

Vec3d bezier(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d, double t)
{
    const double s = 1.0 - t;
    return (a * (s * s * s)) + (b * (3.0 * s * s * t)) + (c * (3.0 * s * t * t)) +
           (d * (t * t * t));
}

/// Points along a way, `way(t)` for t from 0 to 1, evenly spaced in time: easing away, and slowing
/// down again to land.
template <typename Way>
std::vector<Vec3d> easedAlong(const Way& way, int steps)
{
    constexpr int       kFine = 2000;
    std::vector<double> along(kFine + 1, 0.0);
    Vec3d               last = way(0.0);
    for (int i = 1; i <= kFine; ++i)
    {
        const Vec3d here = way(static_cast<double>(i) / kFine);
        along[static_cast<std::size_t>(i)] =
            along[static_cast<std::size_t>(i - 1)] + glm::distance(here, last);
        last = here;
    }
    std::vector<Vec3d> path;
    path.reserve(static_cast<std::size_t>(steps) + 1);
    std::size_t k = 0;
    for (int i = 0; i <= steps; ++i)
    {
        const double wanted = ease(static_cast<double>(i) / steps) * along.back();
        while (k + 1 < along.size() - 1 && along[k + 1] < wanted)
        {
            ++k;
        }
        const double span = along[k + 1] - along[k];
        const double f    = span > 0.0 ? (wanted - along[k]) / span : 0.0;
        path.push_back(way((static_cast<double>(k) + f) / kFine));
    }
    return path;
}

/// Round a torus from one shore to the other, the shorter way: up from the ground, along under the
/// ceiling to one side of the spokes, and down.
std::vector<Vec3d> tubePath(const JourneyEnd& from, const JourneyEnd& to, const JourneyTube& tube,
                            int steps)
{
    const double theta0 = HabitatGeometry::angleOf(from.eye);
    const double round  = std::remainder(HabitatGeometry::angleOf(to.eye) - theta0, 2.0 * kPi);
    const double r0     = std::hypot(from.eye.x, from.eye.y);
    const double r1     = std::hypot(to.eye.x, to.eye.y);
    const double high   = tube.centreRadiusM - (kTubeRise * tube.tubeRadiusM);
    const double side   = (from.eye.z + to.eye.z < 0.0 ? -kTubeSide : kTubeSide) * tube.tubeRadiusM;
    return easedAlong(
        [&](double t) {
            const double up    = ease(t / 0.36) * ease((1.0 - t) / 0.36);
            const double theta = theta0 + (round * t);
            const double r     = std::lerp(std::lerp(r0, r1, t), high, up);
            const double z     = std::lerp(std::lerp(from.eye.z, to.eye.z, ease(t)), side, up);
            return Vec3d(r * std::cos(theta), r * std::sin(theta), z);
        },
        steps);
}

/// The crossing itself, over the axis from one side of the habitat to the other.
std::vector<Vec3d> crossingPath(const JourneyEnd& from, const JourneyEnd& to, int steps)
{
    const Vec3d  upA    = HabitatGeometry::localUp(from.eye);
    const Vec3d  upB    = HabitatGeometry::localUp(to.eye);
    const double reachA = std::hypot(from.eye.x, from.eye.y);
    const double reachB = std::hypot(to.eye.x, to.eye.y);
    // To one side of the axis, so the walls stand all round instead of spinning about a point: the
    // side the straight line between the shores already passes on, or else the one looked toward.
    Vec3d        side  = glm::cross(upA, Vec3d(0.0, 0.0, 1.0));
    const Vec3d  chord = to.eye - from.eye;
    const double flat  = (chord.x * chord.x) + (chord.y * chord.y);
    const double nearT =
        flat > 0.0 ? -((from.eye.x * chord.x) + (from.eye.y * chord.y)) / flat : 0.0;
    const Vec3d passes = Vec3d(from.eye.x + (chord.x * nearT), from.eye.y + (chord.y * nearT), 0.0);
    const Vec3d toward = glm::length(passes) > 1.0 ? passes : from.forward;
    side               = glm::dot(side, toward) > 0.0 ? side : -side;
    const double off   = std::min(kOffAxisM, kOffAxisShare * std::min(reachA, reachB));
    const Vec3d  a     = from.eye;
    const Vec3d  b     = a + (upA * (kClimbM * reachA)) + (side * off);
    const Vec3d  d     = to.eye;
    const Vec3d  c     = d + (upB * (kClimbM * reachB)) + (side * off);

    return easedAlong([&](double t) { return bezier(a, b, c, d, t); }, steps);
}

/// Smooths out every remaining corner in time.
std::vector<JourneyPose> smoothed(const std::vector<JourneyPose>& poses)
{
    const int           reach = static_cast<int>(std::ceil(3.0 * kSmoothingS * kPosesPerSecond));
    std::vector<double> weights;
    for (int k = -reach; k <= reach; ++k)
    {
        const double t = k / (kSmoothingS * kPosesPerSecond);
        weights.push_back(std::exp(-0.5 * t * t));
    }
    std::vector<JourneyPose> result;
    result.reserve(poses.size());
    const int count = static_cast<int>(poses.size());
    for (int i = 0; i < count; ++i)
    {
        const Quatd& here = poses[static_cast<std::size_t>(i)].orientation;
        Vec3d        eye(0.0);
        Quatd        turn(0.0, 0.0, 0.0, 0.0);
        double       fov = 0.0;
        double       sum = 0.0;
        for (int k = -reach; k <= reach; ++k)
        {
            const JourneyPose& near =
                poses[static_cast<std::size_t>(std::clamp(i + k, 0, count - 1))];
            const double w    = weights[static_cast<std::size_t>(k + reach)];
            const double sign = glm::dot(near.orientation, here) < 0.0 ? -1.0 : 1.0;
            eye += near.eye * w;
            turn = turn + (near.orientation * (w * sign));
            fov += near.fovDeg * w;
            sum += w;
        }
        result.push_back(
            {.eye = eye / sum, .orientation = glm::normalize(turn), .fovDeg = fov / sum});
    }
    return result;
}

}  // namespace

Journey::Journey(const JourneyEnd& from, const JourneyEnd& to, const JourneyPace& pace,
                 const std::optional<JourneyTube>& tube)
{
    std::vector<JourneyPose> poses;
    const auto               steps = [](double seconds) {
        return std::max(static_cast<int>(std::lround(seconds * kPosesPerSecond)), 1);
    };
    const auto hold = [&](const JourneyPose& pose, double seconds) {
        poses.insert(poses.end(), static_cast<std::size_t>(steps(seconds)), pose);
    };
    const auto turn = [&](const JourneyPose& start, const JourneyPose& end, double seconds) {
        const int count = steps(seconds);
        for (int i = 1; i <= count; ++i)
        {
            const double t = ease(static_cast<double>(i) / count);
            poses.push_back({.eye         = start.eye,
                             .orientation = glm::slerp(start.orientation, end.orientation, t),
                             .fovDeg      = std::lerp(start.fovDeg, end.fovDeg, t)});
        }
    };
    const Vec3d upA = HabitatGeometry::localUp(from.eye);
    const Vec3d upB = HabitatGeometry::localUp(to.eye);

    const JourneyPose standing{
        .eye = from.eye, .orientation = facing(from.forward, upA), .fovDeg = kLookFovDeg};
    const JourneyPose lookingUp{
        .eye = from.eye, .orientation = facing(to.landmark - from.eye, upA), .fovDeg = kFlyFovDeg};
    hold(standing, pace.lookS);
    turn(standing, lookingUp, pace.tiltS);
    hold(lookingUp, pace.wonderS);

    // Across, watching the far landmark all the way: the view only ever swings, so the picture
    // cannot spin. The roll left over at the far end is spread along the whole way.
    const double shorter = std::min(glm::distance(from.eye, to.eye) / kFullCrossingM, 1.0);
    const int    count   = steps(pace.crossingS * std::pow(shorter, kPaceExponent));
    const std::vector<Vec3d> path =
        tube ? tubePath(from, to, *tube, count) : crossingPath(from, to, count);
    std::vector<Quatd> views{lookingUp.orientation};
    for (int i = 1; i <= count; ++i)
    {
        const Vec3d& eye = path[static_cast<std::size_t>(i)];
        views.push_back(swungTo(views.back(), to.landmark - eye, kQuickestSwing));
    }
    const double roll = rollTo(views.back(), upB);
    for (int i = 1; i <= count; ++i)
    {
        const auto   k       = static_cast<std::size_t>(i);
        const double t       = static_cast<double>(i) / count;
        const Vec3d  forward = views[k] * Vec3d(0.0, 0.0, -1.0);
        poses.push_back(
            {.eye         = path[k],
             .orientation = glm::normalize(glm::angleAxis(roll * ease(t), forward) * views[k]),
             .fovDeg      = std::lerp(kFlyFovDeg, kLookFovDeg, ease((t - 0.7) / 0.3))});
    }

    // Standing on the far shore: over the water, then up at where it all began.
    const JourneyPose arrived{
        .eye = to.eye, .orientation = facing(to.landmark - to.eye, upB), .fovDeg = kLookFovDeg};
    const JourneyPose lookingBack{
        .eye = to.eye, .orientation = facing(from.landmark - to.eye, upB), .fovDeg = kBackFovDeg};
    hold(arrived, pace.arriveS);
    turn(arrived, lookingBack, pace.lookBackS);
    hold(lookingBack, pace.stayS);
    poses_ = smoothed(poses);
}

double Journey::lengthS() const
{
    return static_cast<double>(poses_.size() - 1) / kPosesPerSecond;
}

JourneyPose Journey::at(double seconds) const
{
    const double       last = static_cast<double>(poses_.size() - 1);
    const double       x    = std::clamp(seconds * kPosesPerSecond, 0.0, last);
    const auto         i    = static_cast<std::size_t>(std::min(std::floor(x), last - 1.0));
    const double       f    = x - static_cast<double>(i);
    const JourneyPose& a    = poses_[i];
    const JourneyPose& b    = poses_[i + 1];
    return {.eye         = glm::mix(a.eye, b.eye, f),
            .orientation = glm::normalize(glm::slerp(a.orientation, b.orientation, f)),
            .fovDeg      = std::lerp(a.fovDeg, b.fovDeg, f)};
}

}  // namespace StarshipSimulator
