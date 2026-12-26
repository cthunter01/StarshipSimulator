#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "StarshipSimulator/core/PictureStack.h"
#include "StarshipSimulator/core/SimClock.h"
#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/journey.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/Passenger.h"
#include "StarshipSimulator/core/physics/PlayerController.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/physics/PhysicsWorld.h"
#include "hud.h"

// Photo mode's own state (Application's photo mode functions are in photo_mode.cpp).
namespace StarshipSimulator
{

/// Everything that leaving photo mode puts back: where you were, what you were doing and when.
struct BeforePhoto
{
    PlayerController           player;
    LookRig                    look;
    double                     viewRoll = 0.0;
    SimClock                   clock;
    astro::SimTime             simTime;
    double                     spinPhase        = 0.0;
    double                     animationSeconds = 0.0;
    double                     gustDriftM       = 0.0;
    double                     flockDriftM      = 0.0;
    gpu::CloudSettings         clouds;
    HudSettings                hud;
    float                      normalFovDeg = 70.0F;
    std::vector<PropState>     props;
    std::optional<Passenger>   aboard;
    double                     seatHeading = 0.0;
    std::optional<std::size_t> touring;
    double                     tourSeconds = 0.0;
    std::optional<Journey>     journey;
    double                     journeySeconds = 0.0;
    JourneyPose                journeyPose;
};

/// A picture being taken: several exposures of the same still scene, one a frame.
struct PictureTaking
{
    PictureStack          stack;
    std::vector<Vec2d>    offsets;  // where in a pixel each looks
    std::size_t           next = 0;
    std::filesystem::path path;
    glm::uvec2            size{0U};  // of the window when it began
    int                   scale = 1;
    bool byCapture              = false;  // asked for on the command line: then the program ends
};

/// Where a long exposure looks from. It starts again when this changes: the lens was moved, and
/// what it had gathered from elsewhere would lie over the picture like a ghost.
struct ExposureView
{
    Vec3d position{0.0};
    Quatd orientation{1.0, 0.0, 0.0, 0.0};
    float fovDeg = 0.0F;

    bool operator==(const ExposureView&) const = default;
};

struct PhotoMode
{
    BeforePhoto before;
    // Exactly the way the camera points. It is worked out anew only when the camera moves, so that
    // a postcard's view is the same to the last bit.
    Quatd                        orientation{1.0, 0.0, 0.0, 0.0};
    double                       rollRad = 0.0;
    double                       momentS = 0.0;  // how far the held moment has been shifted (s)
    std::optional<PictureTaking> taking;
    ExposureView                 exposedFrom;  // of the long exposure, while there is one
};

}  // namespace StarshipSimulator
