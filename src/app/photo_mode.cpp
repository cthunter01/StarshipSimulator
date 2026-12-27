#include "photo_mode.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include "Application.h"
#include "SdlInput.h"
#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/lens.h"
#include "StarshipSimulator/core/log.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/PlayerController.h"
#include "StarshipSimulator/core/scenario/postcard.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/utf8_path.h"
#include "StarshipSimulator/physics/PhysicsWorld.h"
#include "StarshipSimulator/render/LightQuality.h"
#include "app_paths.h"
#include "hud.h"

// Photo mode: the world held still while the camera goes free, pictures made of many exposures, and
// the postcards that bring one back to them.
namespace StarshipSimulator
{

namespace
{

constexpr double kLookSensitivity = 0.0022;  // radians per pixel, through a normal lens
constexpr double kNormalFovDeg    = 70.0;    // a longer lens turns more slowly
constexpr double kZoomStep        = 1.06;    // focal length per scroll step
constexpr double kRollRate        = degreesToRadians(18.0);  // per second
constexpr double kMomentStepS     = 0.25;                    // comma and period
constexpr double kEyeClearanceM   = 0.12;  // the lens may come this near the ground or the water
constexpr double kStillMS         = 0.002;
constexpr double kHourS           = 3600.0;  // when animationSeconds starts again

/// The same file, byte for byte.
bool sameContents(const std::filesystem::path& a, const std::filesystem::path& b)
{
    const auto read = [](const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    };
    std::error_code error;
    return std::filesystem::exists(a, error) && std::filesystem::exists(b, error) &&
           read(a) == read(b);
}

/// How a postcard names a habitat file, so that it is found on another machine too: one of the
/// program's own or a saved one by its folder and name, any other by its whole path.
std::string habitatFileName(const std::filesystem::path& file)
{
    const std::filesystem::path own = std::filesystem::path("presets") / file.filename();
    if (sameContents(file, dataDirectory() / own))
    {
        return utf8String(own.generic_u8string());
    }
    const std::filesystem::path saved = std::filesystem::path("habitats") / file.filename();
    if (sameContents(file, userDirectory() / saved))
    {
        return utf8String(saved.generic_u8string());
    }
    std::error_code             error;
    const std::filesystem::path whole = std::filesystem::absolute(file, error);
    return utf8String((error ? file : whole).generic_u8string());
}

/// Where that habitat file is here: as it says, beside the postcard, or among the program's own
/// and the saved ones.
std::optional<std::filesystem::path> findHabitatFile(const std::string&           name,
                                                     const std::filesystem::path& postcard)
{
    const std::filesystem::path file = pathFromUtf8(name);
    for (const std::filesystem::path& path :
         {postcard.parent_path() / file, dataDirectory() / file, userDirectory() / file, file,
          dataDirectory() / "presets" / file.filename()})
    {
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error))
        {
            return path;
        }
    }
    return std::nullopt;
}

}  // namespace

std::optional<Postcard> openPostcard(AppOptions& options)
{
    if (!options.postcardPath)
    {
        return std::nullopt;
    }
    auto card = loadPostcard(*options.postcardPath);
    if (!card)
    {
        throw std::runtime_error(card.error().describe());
    }
    if (!options.scenarioPath)
    {
        options.scenarioPath = findHabitatFile(card->habitatFile, *options.postcardPath);
        if (!options.scenarioPath)
        {
            throw std::runtime_error(std::format(
                "the postcard is from {}, whose file {} is not here (--scenario FILE says where)",
                card->habitatTitle, card->habitatFile));
        }
    }
    if (!options.windowSize && card->width > 0 && card->height > 0)
    {
        options.windowSize = WindowSize{.width = card->width, .height = card->height};
    }
    return *card;
}

// ---- In and out --------------------------------------------------------------------------------

bool Application::worldHeld() const
{
    // Star trails take time to draw, so a long exposure lets the world run. While a picture is
    // being laid together nothing may move, or it would leave ghosts.
    return photo_ != nullptr &&
           (photo_->taking.has_value() || (hudSettings_.photoHold && !hudSettings_.trails));
}

void Application::enterPhotoMode()
{
    const Camera now  = camera();
    auto         mode = std::make_unique<PhotoMode>();
    mode->before      = {.player           = player_,
                         .look             = look_,
                         .viewRoll         = viewRoll_,
                         .clock            = clock_,
                         .simTime          = simTime_,
                         .spinPhase        = spinPhase_,
                         .animationSeconds = animationSeconds_,
                         .gustDriftM       = gustDriftM_,
                         .flockDriftM      = flockDriftM_,
                         .clouds           = cloudSettings_,
                         .hud              = hudSettings_,
                         .normalFovDeg     = normalFovDeg_,
                         .props            = {physics_->props().begin(), physics_->props().end()},
                         .aboard           = aboard_,
                         .seatHeading      = seatHeading_,
                         .touring          = touring_,
                         .tourSeconds      = tourSeconds_,
                         .journey          = std::move(journey_),
                         .journeySeconds   = journeySeconds_,
                         .journeyPose      = journeyPose_};
    journey_.reset();
    touring_.reset();
    aboard_.reset();
    tourCaption_.clear();

    // The camera takes over from the body: it goes anywhere in the air, slowly, through anything.
    player_.setMover(nullptr);
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(now.position);
    player_.settings.fastMultiplier = 8.0;
    player_.settings.responseTime   = 0.18;
    faceExactly(now.orientation);
    mode->orientation = now.orientation;
    mode->rollRad     = viewRoll_;
    viewRoll_         = 0.0;
    photo_            = std::move(mode);

    hudSettings_.photoMode    = true;
    hudSettings_.photoHold    = true;
    hudSettings_.photoPanel   = true;
    hudSettings_.photoMomentS = 0.0F;
    hudSettings_.photoRollDeg = static_cast<float>(radiansToDegrees(photo_->rollRad));
    hudSettings_.trails       = false;
    status_.clear();
}

void Application::leavePhotoMode()
{
    if (!photo_)
    {
        return;
    }
    BeforePhoto       before = std::move(photo_->before);
    const HudSettings now    = hudSettings_;
    photo_.reset();

    player_           = before.player;
    look_             = before.look;
    viewRoll_         = before.viewRoll;
    clock_            = before.clock;
    simTime_          = before.simTime;
    spinPhase_        = before.spinPhase;
    animationSeconds_ = before.animationSeconds;
    gustDriftM_       = before.gustDriftM;
    flockDriftM_      = before.flockDriftM;
    cloudSettings_    = before.clouds;
    normalFovDeg_     = before.normalFovDeg;
    aboard_           = before.aboard;
    seatHeading_      = before.seatHeading;
    touring_          = before.touring;
    tourSeconds_      = before.tourSeconds;
    journey_          = std::move(before.journey);
    journeySeconds_   = before.journeySeconds;
    journeyPose_      = before.journeyPose;
    // How one likes to take pictures is kept for the next one; everything else is as it was.
    hudSettings_                = before.hud;
    hudSettings_.captureScale   = now.captureScale;
    hudSettings_.photoExposures = now.photoExposures;
    hudSettings_.photoSpeedMS   = now.photoSpeedMS;
    hudSettings_.photoThirds    = now.photoThirds;
    hudSettings_.photoMode      = false;
    hudSettings_.trails         = false;
    // Whatever rolled on while the world was let run goes back too.
    const std::span<const PropState> props = physics_->props();
    for (std::size_t i = 0; i < std::min(props.size(), before.props.size()); ++i)
    {
        const PropState& was = before.props[i];
        if (was.position != props[i].position || was.orientation != props[i].orientation)
        {
            physics_->placeProp(i, was.position, was.orientation,
                                was.awake ? was.velocity : Vec3d(0.0));
        }
    }
    status_ = "Back to where you were, and when";
}

// ---- The camera --------------------------------------------------------------------------------

double Application::pictureAspect() const
{
    const glm::uvec2 size = photoSize();
    return size.y > 0 ? static_cast<double>(size.x) / static_cast<double>(size.y) : 1.0;
}

void Application::shiftMoment(double seconds)
{
    simTime_          = simTime_.plusSeconds(seconds);
    animationSeconds_ = std::fmod(animationSeconds_ + seconds + kHourS, kHourS);
    spinPhase_        = std::fmod(spinPhase_ + (geometry_->omega() * seconds), 2.0 * kPi);
    updateWeather(seconds);  // the clouds and the gusts blow on, or back
    photo_->momentS += seconds;
}

void Application::movePhotoCamera(const InputFrame& input, double realSeconds)
{
    PhotoMode& photo = *photo_;
    const bool moving =
        input.move.forward != 0.0 || input.move.right != 0.0 || input.move.up != 0.0;
    bool changed = false;
    if (moving || glm::length(player_.velocity()) > kStillMS)
    {
        const Vec3d  eye   = player_.eyePosition();
        const double depth = geometry_->waterDepth(eye.z, HabitatGeometry::angleOf(eye));
        // As near the ground as a lens gets, and never under water.
        player_.settings.eyeHeight = std::max(depth, 0.0) + kEyeClearanceM;
        player_.settings.flySpeed  = static_cast<double>(hudSettings_.photoSpeedMS);
        player_.step(input.move, look_, *geometry_, std::min(realSeconds, 0.1));
        followUp();
        photo.rollRad += std::exchange(viewRoll_, 0.0);
        changed = true;
    }
    else
    {
        player_.teleport(player_.eyePosition());  // quite still
    }
    if (input.lookDelta != Vec2d(0.0))
    {
        // Right on the screen is right, however the camera is held; a long lens turns gently.
        const double c = std::cos(photo.rollRad);
        const double s = std::sin(photo.rollRad);
        const Vec2d  turn =
            Vec2d((c * input.lookDelta.x) + (s * input.lookDelta.y),
                  (c * input.lookDelta.y) - (s * input.lookDelta.x)) *
            (kLookSensitivity *
             std::min(1.0, static_cast<double>(hudSettings_.fieldOfViewDeg) / kNormalFovDeg));
        look_.applyLook(-turn.x, -turn.y);
        changed = true;
    }
    const double shown = degreesToRadians(static_cast<double>(hudSettings_.photoRollDeg));
    if (input.levelCamera)
    {
        photo.rollRad = 0.0;
        changed       = true;
    }
    else if (input.roll != 0.0)
    {
        photo.rollRad =
            std::remainder(photo.rollRad - (input.roll * kRollRate * realSeconds), 2.0 * kPi);
        changed = true;
    }
    else if (std::abs(shown - photo.rollRad) > 1e-6 && !changed)
    {
        photo.rollRad = shown;  // the slider was moved
        changed       = true;
    }
    if (changed)
    {
        photo.orientation =
            look_.orientation() * glm::angleAxis(photo.rollRad, Vec3d(0.0, 0.0, 1.0));
        hudSettings_.photoRollDeg = static_cast<float>(radiansToDegrees(photo.rollRad));
        // Said again by the slider, the angle is a rounded one: hold on to that.
        photo.rollRad = degreesToRadians(static_cast<double>(hudSettings_.photoRollDeg));
    }
    if (input.wheel != 0.0)
    {
        const double aspect = pictureAspect();
        const double mm = focalLengthMm(static_cast<double>(hudSettings_.fieldOfViewDeg), aspect) *
                          std::pow(kZoomStep, input.wheel);
        hudSettings_.fieldOfViewDeg = static_cast<float>(
            verticalFovDeg(std::clamp(mm, kShortestLensMm, kLongestLensMm), aspect));
    }
}

void Application::applyPhotoInput(const InputFrame& input, const HudActions& actions,
                                  double realSeconds)
{
    if (photo_->taking)
    {
        if (input.screenshot || actions.screenshot || input.togglePhoto || actions.leavePhoto)
        {
            photo_->taking.reset();
            status_ = "The picture was not taken";
        }
        return;  // nobody touches the camera while the shutter is open
    }
    if (input.togglePhoto || actions.leavePhoto)
    {
        leavePhotoMode();
        return;
    }
    if (input.toggleHud)
    {
        hudSettings_.photoPanel = !hudSettings_.photoPanel;
    }
    if (input.togglePause)
    {
        hudSettings_.photoHold = !hudSettings_.photoHold;
    }
    if (input.longExposure)
    {
        hudSettings_.trails      = !hudSettings_.trails;
        hudSettings_.trailsReset = true;
    }
    if (!worldHeld())
    {
        photo_->momentS           = 0.0;  // wherever it is stopped next is the new moment
        hudSettings_.photoMomentS = 0.0F;
    }
    else
    {
        hudSettings_.photoMomentS += static_cast<float>(kMomentStepS * input.timeSteps);
        const auto wanted = static_cast<double>(hudSettings_.photoMomentS);
        if (wanted != photo_->momentS)
        {
            shiftMoment(wanted - photo_->momentS);
            photo_->momentS = wanted;
        }
    }
    if (input.bookmark && static_cast<std::size_t>(*input.bookmark) < scenario_.bookmarks.size())
    {
        player_.settings.eyeHeight = photo_->before.player.settings.eyeHeight;  // standing there
        applyBookmark(scenario_.bookmarks[static_cast<std::size_t>(*input.bookmark)]);
        player_.setLocomotion(Locomotion::FLY);
        player_.teleport(player_.eyePosition());  // the lens goes by its own clearance from here
        photo_->rollRad           = 0.0;
        photo_->orientation       = look_.orientation();
        photo_->momentS           = 0.0;
        hudSettings_.photoRollDeg = 0.0F;
        hudSettings_.photoMomentS = 0.0F;
        status_.clear();
    }
    if (input.reloadShaders)
    {
        const auto reloaded = renderer_.reloadShaders();
        status_             = reloaded ? std::string("Shaders reloaded")
                                       : "Shader reload failed:\n" + reloaded.error();
    }
    movePhotoCamera(input, realSeconds);
}

// ---- Pictures ----------------------------------------------------------------------------------

void Application::takePicture(const std::filesystem::path& path, bool byCapture)
{
    const int scale =
        byCapture && options_.captureScale ? *options_.captureScale : hudSettings_.captureScale;
    const glm::uvec2 size = windowSize();
    photo_->taking.emplace(
        PictureTaking{.stack     = {},
                      .offsets   = subpixelOffsets(std::clamp(hudSettings_.photoExposures, 1, 256)),
                      .path      = path,
                      .size      = size,
                      .scale     = std::clamp(scale, 1, 4),
                      .byCapture = byCapture});
}

void Application::pictureTaken()
{
    PictureTaking* const taking = pictureUnderWay();
    if (taking != nullptr && ++taking->next >= taking->offsets.size())
    {
        photo_->taking.reset();
    }
}

Postcard Application::postcard(const glm::uvec2& size, int scale, int exposures) const
{
    const Camera now = camera();
    Postcard     card;
    card.habitatTitle     = scenario_.title;
    card.seed             = scenario_.habitat.terrain.seed;
    card.position         = now.position;
    card.orientation      = now.orientation;
    card.fovDeg           = hudSettings_.fieldOfViewDeg;
    card.time             = simTime_;
    card.animationSeconds = animationSeconds_;
    card.spinPhaseRad     = spinPhase_;
    card.gustDriftM       = gustDriftM_;
    card.flockDriftM      = flockDriftM_;
    card.cloudDriftM      = cloudSettings_.driftM;
    card.cloudTurnRad     = cloudSettings_.turnRad;
    card.mirrorAngleDeg   = hudSettings_.mirrorAngleDeg;
    card.mirrorsFollowDay = hudSettings_.followSchedule;
    card.weatherHeld      = hudSettings_.forceWeather;
    card.cloudCover       = hudSettings_.cloudCover;
    card.rain             = hudSettings_.rain;
    card.wetness          = hudSettings_.wetness;
    card.mist             = hudSettings_.mist;
    card.windMS           = hudSettings_.windSpeedMS;
    card.seasonHeld       = hudSettings_.forceSeason;
    card.season           = hudSettings_.season;
    card.exposure         = hudSettings_.exposure;
    card.autoExposure     = hudSettings_.autoExposure;
    card.haze             = hudSettings_.haze;
    card.starBrightness   = hudSettings_.starBrightness;
    card.milkyWay         = hudSettings_.milkyWay;
    card.grade            = hudSettings_.grade;
    card.quality          = hudSettings_.lightQuality.level;
    card.cornerShade      = hudSettings_.lightQuality.ambientOcclusion;
    card.width            = static_cast<int>(size.x);
    card.height           = static_cast<int>(size.y);
    card.scale            = scale;
    card.exposures        = exposures;
    card.longExposure     = hudSettings_.photoMode && hudSettings_.trails;

    const std::span<const PropState> props = physics_->props();
    for (std::size_t i = 0; i < props.size(); ++i)
    {
        const bool own = settlements_ != nullptr && i < settlements_->props.size();
        if (props[i].removed || (own && props[i].position == settlements_->props[i].position &&
                                 props[i].orientation == settlements_->props[i].orientation))
        {
            continue;
        }
        card.moved.push_back({.index       = i,
                              .kind        = props[i].kind,
                              .position    = props[i].position,
                              .orientation = props[i].orientation,
                              .velocity    = props[i].awake ? props[i].velocity : Vec3d(0.0),
                              .tint        = static_cast<double>(props[i].tint)});
    }

    // The same place on the land's own plan, for a habitat file's list of views.
    const LandBand& band = geometry_->band(startValley());
    const double    turn = band.axis == BandAxis::AROUND ? 90.0 : 0.0;
    const Vec2d     plan = band.toPlan(now.position.z, HabitatGeometry::angleOf(now.position));
    const auto      tidy = [](double value, double per) { return std::round(value * per) / per; };
    const Vec3d     feet = standingEye(band.toSurface(plan)) -
                           (HabitatGeometry::localUp(now.position) * player_.settings.eyeHeight);
    const double    above =
        std::max(std::hypot(feet.x, feet.y) - std::hypot(now.position.x, now.position.y), 0.0);
    const bool standing = std::abs(above - PlayerSettings{}.eyeHeight) < 0.05;
    card.bookmark       = Bookmark{
        .name       = "my_view",
        .caption    = "",
        .band       = std::nullopt,
        .alongM     = tidy(plan.y, 100.0),
        .acrossM    = tidy(plan.x, 100.0),
        .aboveM     = standing ? 0.0 : tidy(above, 100.0),
        .headingDeg = tidy(std::remainder(radiansToDegrees(look_.yaw()) - turn, 360.0), 100.0),
        .pitchDeg   = tidy(radiansToDegrees(look_.pitch()), 100.0),
        .fovDeg     = tidy(static_cast<double>(hudSettings_.fieldOfViewDeg), 100.0),
        .localHour  = tidy(astro::hourOfDay(simTime_, scenario_.sky.utcOffsetHours), 1000.0),
        .weather    = "",
        .visitS     = tidy(animationSeconds_, 100.0)};
    return card;
}

void Application::writePostcard(const std::filesystem::path& picture, const glm::uvec2& size,
                                int scale, int exposures)
{
    if (!scenarioIsHere_)
    {
        // The habitat in the picture is already on its way out, under the next one's sky and day:
        // no file would bring that back, and the next one's would lead somewhere else.
        status_ += ". No postcard: another habitat is taking this one's place";
        log::info("No postcard for it: another habitat is taking this one's place");
        return;
    }
    Postcard card = postcard(size, scale, exposures);
    if (habitatFile_)
    {
        card.habitatFile = habitatFileName(*habitatFile_);
    }
    else
    {
        // A habitat that was built in the editor and is in no file: it goes along with the picture.
        std::filesystem::path beside = picture;
        beside.replace_extension(".habitat.toml");
        if (const auto saved = saveScenario(scenario_, beside); !saved)
        {
            log::error("{}", saved.error());
        }
        card.habitatFile = utf8String(beside.filename());
    }
    std::filesystem::path path = picture;
    path.replace_extension(".toml");
    if (const auto saved = savePostcard(card, path); !saved)
    {
        status_ = saved.error();
        log::error("{}", status_);
        return;
    }
    log::info("Its postcard: --postcard {}", utf8String(path));
}

/// Goes to a postcard's place and moment, camera in hand. Leaving photo mode then steps out into
/// that place, with the world going on from there.
void Application::applyPostcard(const Postcard& card)
{
    leavePhotoMode();
    if (card.seed != scenario_.habitat.terrain.seed ||
        card.generatorVersion != Scenario::kGeneratorVersion)
    {
        log::warn(
            "The habitat has changed since this postcard was written: it will not look quite "
            "the same");
    }
    journey_.reset();
    touring_.reset();
    aboard_.reset();
    HudSettings& hud       = hudSettings_;
    animationSeconds_      = card.animationSeconds;
    gustDriftM_            = card.gustDriftM;
    flockDriftM_           = card.flockDriftM;
    spinPhase_             = card.spinPhaseRad;
    hud.forceSeason        = card.seasonHeld;
    hud.season             = card.season;
    hud.exposure           = card.exposure;
    hud.autoExposure       = card.autoExposure;
    hud.haze               = card.haze;
    hud.starBrightness     = card.starBrightness;
    hud.milkyWay           = card.milkyWay;
    hud.grade              = card.grade;
    hud.captureScale       = std::clamp(card.scale, 1, 4);
    hud.photoExposures     = std::clamp(card.exposures, 1, 256);
    cloudSettings_.driftM  = card.cloudDriftM;
    cloudSettings_.turnRad = card.cloudTurnRad;
    // What the command line asked for stands: the same picture at another hour, or in finer detail.
    if (!options_.startTime)
    {
        simTime_ = card.time;
    }
    if (!options_.fieldOfViewDeg)
    {
        hud.fieldOfViewDeg = card.fovDeg;
        normalFovDeg_      = card.fovDeg;
    }
    if (!options_.mirrorAngleDeg)
    {
        hud.mirrorAngleDeg = card.mirrorAngleDeg;
        hud.followSchedule = card.mirrorsFollowDay;
    }
    if (!options_.weather)
    {
        hud.forceWeather = card.weatherHeld;
        hud.cloudCover   = card.cloudCover;
        hud.rain         = card.rain;
        hud.wetness      = card.wetness;
        hud.mist         = card.mist;
        hud.windSpeedMS  = card.windMS;
    }
    if (!options_.quality)
    {
        hud.lightQuality                  = LightQuality::forLevel(card.quality);
        hud.lightQuality.ambientOcclusion = card.cornerShade;
    }
    updateWeather(0.0);
    updateSky();
    for (const MovedProp& prop : card.moved)
    {
        if (prop.index < physics_->props().size())
        {
            physics_->placeProp(prop.index, prop.position, prop.orientation, prop.velocity);
            continue;
        }
        thrown_.push_back(physics_->addProp({.kind        = prop.kind,
                                             .position    = prop.position,
                                             .orientation = prop.orientation,
                                             .tint        = static_cast<float>(prop.tint)},
                                            prop.velocity));
    }

    // Taken from where someone stands, or crouches: on foot is how to go on from here.
    const SurfaceSpot spot{.z = card.position.z, .theta = HabitatGeometry::angleOf(card.position)};
    const Vec3d       up = HabitatGeometry::localUp(card.position);
    const double      eyeOver =
        player_.settings.eyeHeight + glm::dot(card.position - standingEye(spot), up);  // the ground
    const bool standing = eyeOver > 0.0 && eyeOver < player_.settings.eyeHeight + 0.5;
    player_.setLocomotion(Locomotion::FLY);
    player_.teleport(card.position);
    faceExactly(card.orientation);
    enterPhotoMode();
    photo_->orientation = card.orientation;
    if (standing)
    {
        photo_->before.player.setLocomotion(Locomotion::WALK);
        photo_->before.player.setLowEye(eyeOver);  // and stands up
    }
    photo_->before.viewRoll = 0.0;
    status_ = card.longExposure ? "Star trails take time to draw: turn on the long exposure again"
                                : "The postcard's place and moment. F2 steps out into it";
}

}  // namespace StarshipSimulator
