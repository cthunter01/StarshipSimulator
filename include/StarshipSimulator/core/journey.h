#pragma once

#include <optional>
#include <vector>

#include "StarshipSimulator/core/math.h"

// The guided crossing: from standing on one shore, up past the clouds and the axis, down to stand
// on the shore overhead and look back. It is one long movement with no cuts, no sudden rolls and
// no moment when up and down change places: what was overhead comes nearer until it is the ground.
namespace StarshipSimulator
{

/// One end of a journey: where the traveller stands, what they look at while standing there, and
/// the landmark they look up at from the far side and fly toward.
struct JourneyEnd
{
    Vec3d eye{0.0};
    Vec3d forward{0.0, 1.0, 0.0};  // the view on arriving or before leaving (a direction)
    Vec3d landmark{0.0};           // a point on the ground (or the water)
};

/// The tube of a torus, where there is no way across the middle.
struct JourneyTube
{
    double centreRadiusM = 0.0;  // of its middle line, round the axis
    double tubeRadiusM   = 0.0;
};

/// How long each part takes (s); a short crossing takes a little less than its time here.
struct JourneyPace
{
    double lookS     = 11.0;  // on the first shore, looking along it
    double tiltS     = 8.5;   // looking up
    double wonderS   = 5.0;   // at what is there
    double crossingS = 38.0;
    double arriveS   = 4.0;  // on the far shore, looking over the water
    double lookBackS = 8.5;  // turning up to where it started
    double stayS     = 8.0;
};

struct JourneyPose
{
    Vec3d  eye{0.0};
    Quatd  orientation{1.0, 0.0, 0.0, 0.0};  // camera to world
    double fovDeg = 50.0;
};

class Journey
{
public:
    /// With a tube the way goes along inside it instead of over the axis.
    Journey(const JourneyEnd& from, const JourneyEnd& to, const JourneyPace& pace = {},
            const std::optional<JourneyTube>& tube = {});

    [[nodiscard]] double      lengthS() const;
    [[nodiscard]] JourneyPose at(double seconds) const;

private:
    std::vector<JourneyPose> poses_;  // evenly spaced in time, already smoothed
};

}  // namespace StarshipSimulator
