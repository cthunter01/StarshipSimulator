#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_video.h>

#include "SdlInput.h"
#include "StarshipSimulator/audio/AudioDevice.h"
#include "StarshipSimulator/core/SimClock.h"
#include "StarshipSimulator/core/almanac.h"
#include "StarshipSimulator/core/app_options.h"
#include "StarshipSimulator/core/astro/astro_time.h"
#include "StarshipSimulator/core/astro/ephemeris.h"
#include "StarshipSimulator/core/astro/sky_objects.h"
#include "StarshipSimulator/core/astro/star_catalog.h"
#include "StarshipSimulator/core/audio/Recordings.h"
#include "StarshipSimulator/core/camera.h"
#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/habitat/metrics.h"
#include "StarshipSimulator/core/habitat/weather.h"
#include "StarshipSimulator/core/journey.h"
#include "StarshipSimulator/core/physics/Passenger.h"
#include "StarshipSimulator/core/physics/PlayerController.h"
#include "StarshipSimulator/core/physics/RotatingFrame.h"
#include "StarshipSimulator/core/procgen/TerrainLod.h"
#include "StarshipSimulator/core/procgen/birds.h"
#include "StarshipSimulator/core/procgen/buildings.h"
#include "StarshipSimulator/core/procgen/clouds.h"
#include "StarshipSimulator/core/procgen/habitat_mesher.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/people.h"
#include "StarshipSimulator/core/procgen/props.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"
#include "StarshipSimulator/core/procgen/transit.h"
#include "StarshipSimulator/core/procgen/trees.h"
#include "StarshipSimulator/core/scenario/postcard.h"
#include "StarshipSimulator/core/scenario/scenario.h"
#include "StarshipSimulator/core/tour.h"
#include "StarshipSimulator/physics/PhysicsWorld.h"
#include "StarshipSimulator/render/GpuBirds.h"
#include "StarshipSimulator/render/GpuDevice.h"
#include "StarshipSimulator/render/GpuGroundCover.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/GpuPeople.h"
#include "StarshipSimulator/render/GpuProps.h"
#include "StarshipSimulator/render/GpuSettlements.h"
#include "StarshipSimulator/render/GpuTransit.h"
#include "StarshipSimulator/render/GpuTrees.h"
#include "StarshipSimulator/render/GpuWorld.h"
#include "StarshipSimulator/render/ImGuiLayer.h"
#include "StarshipSimulator/render/Renderer.h"
#include "StarshipSimulator/render/passes/MarkerPass.h"
#include "hud.h"
#include "photo_mode.h"
#include "route_benchmark.h"
#include "sky_loader.h"

struct ImDrawData;

namespace StarshipSimulator
{

/// SDL_Init / SDL_Quit for the lifetime of the application.
class SdlContext
{
public:
    SdlContext();
    ~SdlContext();
    SdlContext(const SdlContext&)            = delete;
    SdlContext& operator=(const SdlContext&) = delete;
    SdlContext(SdlContext&&)                 = delete;
    SdlContext& operator=(SdlContext&&)      = delete;
};

/// A habitat generated on the CPU (possibly on a worker thread), ready to upload.
struct GeneratedWorld
{
    std::shared_ptr<const HabitatGeometry> geometry;
    HabitatMeshes                          meshes;
    CpuMesh                                hull;  // seen from outside, for the partner cylinder
    std::shared_ptr<TerrainGrid>           terrain;
    std::optional<TerrainLod>              lod;
    std::shared_ptr<TreeLayer>             trees;
    Settlements                            settlements;
    std::vector<SettlementMesh>            settlementMeshes;
    CloudMap                               clouds;
    std::vector<TramLine>                  tramLines;
    std::vector<TrackChunk>                track;
    std::unique_ptr<PhysicsWorld>          physics;
    std::string                            error;
    double                                 seconds = 0.0;
};

/// The latest ball thrown by the player: its predicted path, and the same throw without spin. (The
/// ball itself is a prop in the physics world.)
struct ThrownBall
{
    std::vector<Vec3d> path;
    std::vector<Vec3d> ghostPath;
    ThrowReport        report;
};

/// Frame times collected while flying the benchmark tour.
struct Benchmark
{
    std::vector<std::string> views;  // the views to measure, by name
    std::size_t              view        = 0;
    double                   viewSeconds = 0.0;
    std::vector<double>      frameMs;
    std::vector<double>      viewMs;          // this view's frames
    double                   worstMs  = 0.0;  // of a crossing's frames, and when it came
    double                   worstAtS = 0.0;
};

/// The postcard --postcard names, if there is one; the habitat it is from and the size of its
/// picture become the options, where they do not say otherwise. Throws std::runtime_error when it
/// cannot be read.
[[nodiscard]] std::optional<Postcard> openPostcard(AppOptions& options);

/// The StarshipSimulator application: window, GPU, habitat, player, HUD.
// There is one of these: its members go by what they are about and by what must outlive what, not
// by size. NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
class Application
{
public:
    explicit Application(AppOptions options);

    /// Runs until the window closes (or a capture/benchmark finishes). Returns the exit code.
    int run();

private:
    struct WindowDeleter
    {
        void operator()(SDL_Window* window) const noexcept;
    };

    /// How a frame is drawn, and what becomes of its picture if one is wanted.
    struct FramePlan
    {
        FrameOptions options;
        glm::uvec2   pictureSize{0U};    // before it is enlarged
        int          exposures = 1;      // that make up the picture
        bool         byCapture = false;  // asked for on the command line: then the program ends
    };

    // What the command line asks for
    void startSound();
    void goWhereAsked();

    // Habitats
    void adoptWorld(GeneratedWorld world, bool placeAtStart);
    void startGeneration(const HabitatSpec& spec, bool placeAtStart);
    void pollGeneration();
    void loadScenarioFile(const std::filesystem::path& path);
    void editScenarioFile(const std::filesystem::path& path);
    void buildDraft();
    void saveDraft();
    void refreshScenarioList();
    void placeAtStart();
    void applyView(std::string_view name);
    /// Goes to one of the scenario's bookmarks: its place, lens, hour and weather.
    void                 applyBookmark(const Bookmark& mark);
    void                 say(std::string_view caption);  // at the foot of the view
    void                 holdWeather(std::string_view name);
    void                 applyWaterView(std::string_view name);
    void                 applyTownView(std::string_view name);
    [[nodiscard]] double openAhead(const SurfaceSpot& spot, double yawDeg);
    /// Where round a town's square there is the most to see, beginning on the side `away` points
    /// to.
    [[nodiscard]] Vec2d openestOnSquare(const Settlement& place, const Vec2d& square,
                                        const Vec2d& away);
    void                applyTransitView(std::string_view name);
    /// The line the views of the tramway are of, with stops; null when there is none.
    [[nodiscard]] const TramLine* lineToView(bool endcap) const;
    void                          boardTrain();
    /// Goes in at an open door, for whoever walks up to it from the platform.
    void stepAboard(const MoveIntent& intent);
    /// Out of the train where it is, beside its car; or, having walked out, onto the platform.
    void leaveTrain();
    void rideTrain(const MoveIntent& intent, double realSeconds);
    /// Says when the next train comes to a platform one walks onto, and that it is there.
    void watchPlatform();
    void walkTo(double z, double theta, double yawDeg, double pitchDeg);
    /// The eye of someone standing there, on the ground as it is drawn and collided with.
    [[nodiscard]] Vec3d  standingEye(const SurfaceSpot& spot) const;
    void                 flyTo(const Vec3d& eye, double yawDeg, double pitchDeg);
    [[nodiscard]] int    startValley() const;
    [[nodiscard]] double startViewZ() const;
    /// On the start band: `aheadM` along it and `asideM` across it from the start.
    [[nodiscard]] SurfaceSpot startSpot(double aheadM, double asideM) const;
    /// The yaw (degrees) facing a heading on the start band's plan (from its +y toward its +x).
    [[nodiscard]] double bandYaw(double headingDeg) const;
    /// The views that differ in a sphere; false for the others.
    bool applySphereView(std::string_view name);
    /// The views that differ in a torus; false for the others.
    bool applyTorusView(std::string_view name);
    /// The views that differ on a band running round the axis; false for the others.
    bool applyRoundView(std::string_view name);
    /// The nearest angle from `theta` (going spinward) where the ground at z is open: no town, no
    /// wood, no water.
    [[nodiscard]] double openAround(double z, double theta) const;
    void                 applyCameraPose(const CameraPose& pose);

    // The sky and the clock
    void startSkyLoad();
    void pollSky();
    void adoptSky(SkyData data);
    void advanceClock(double realSeconds);
    void updateSky();
    /// Where this habitat points its spin axis.
    [[nodiscard]] astro::SpinAxis spinAxis() const;
    void                          updateWeather(double realSeconds);
    /// Goes to this moment of the visit: the timetables run by it, and the gusts have come as far
    /// as this wind would have carried them, so that a view shows the same thing each time.
    void                          setVisitSeconds(double seconds);
    void                          updateSound(double realSeconds);
    [[nodiscard]] audio::SoundMix soundMix() const;
    void                          setTime(astro::SimTime time);
    void                          stepTimeScale(int steps);
    void                          identify();
    void                          lookAtBody(astro::Body body);
    void                          lookAtPartner();
    /// Looks out through a glass end cap, for a habitat whose axis does not point at the Sun.
    void lookThroughEnd(Vec3d directionEqj, std::string_view name);
    /// Looks out through a torus's ceiling, across the wheel.
    void                       lookThroughCeiling(Vec3d directionEqj, std::string_view name);
    void                       lookAtName(std::string_view name);
    void                       lookOut(Vec3d directionEqj, std::string_view name);
    [[nodiscard]] double       mirrorAngle() const;  // radians
    [[nodiscard]] double       autoExposure() const;
    [[nodiscard]] EyeSettings  eyeSettings() const;
    [[nodiscard]] SkyModel     skyModel() const;
    [[nodiscard]] AlmanacState almanacState() const;
    /// How big a picture taken now would come out, in pixels.
    [[nodiscard]] glm::uvec2            photoSize() const;
    [[nodiscard]] std::vector<TourName> tourNames() const;
    /// Sets off across the habitat, `seconds` into the scenario's journey; stops wherever it is.
    void startJourney(double seconds);
    void stepJourney(double realSeconds);
    void stopJourney();
    /// Points the view as `orientation` does, keeping whatever roll that takes to ease away.
    void faceExactly(const Quatd& orientation);
    /// Keeps the look rig's up in step with where the player is.
    void                                  followUp();
    void                                  startTour(std::size_t which);
    void                                  stepTour(double realSeconds);
    [[nodiscard]] std::optional<SkyLabel> skyLabel() const;
    [[nodiscard]] std::vector<BodyDraw>   bodyDraws(const gpu::LightingSettings& lighting) const;

    // Photo mode (photo_mode.cpp)
    void enterPhotoMode();
    /// Puts back everything as it was on entering: the place, the lens, the moment.
    void leavePhotoMode();
    /// Whether everything but the camera stands still.
    [[nodiscard]] bool worldHeld() const;
    void applyPhotoInput(const InputFrame& input, const HudActions& actions, double realSeconds);
    void movePhotoCamera(const InputFrame& input, double realSeconds);
    /// Moves the held moment forward or back.
    void shiftMoment(double seconds);
    void takePicture(const std::filesystem::path& path, bool byCapture);
    void pictureTaken();  // one of its exposures, if one is being taken
    /// The picture being taken; null between pictures.
    [[nodiscard]] PictureTaking* pictureUnderWay();
    [[nodiscard]] Postcard       postcard(const glm::uvec2& size, int scale, int exposures) const;
    void writePostcard(const std::filesystem::path& picture, const glm::uvec2& size, int scale,
                       int exposures);
    void applyPostcard(const Postcard& card);
    [[nodiscard]] double     pictureAspect() const;
    [[nodiscard]] glm::uvec2 windowSize() const;  // of the picture before it is enlarged

    // Frames
    void                      updateStats(double realSeconds);
    [[nodiscard]] HudActions  drawUi();
    void                      applyInput(const InputFrame& input, const HudActions& actions);
    void                      applyPanelInput(const InputFrame& input, const HudActions& actions);
    void                      applyTourInput(const InputFrame& input, const HudActions& actions);
    void                      applyHabitatActions(const HudActions& actions);
    void                      applyMoveInput(const InputFrame& input, const HudActions& actions);
    void                      applySkyInput(const InputFrame& input, const HudActions& actions);
    void                      simulate(const MoveIntent& intent, double realSeconds);
    void                      throwBall();
    void                      kick();
    void                      sitOrStand(Passenger& passenger);
    [[nodiscard]] std::string placeName() const;
    [[nodiscard]] std::vector<Marker> markers() const;
    [[nodiscard]] Camera              camera() const;
    /// One frame; an exit code when it was the last.
    [[nodiscard]] std::optional<int> runFrame(int frame, const InputFrame& input,
                                              double wallSeconds);
    void                             reportWhereabouts() const;
    [[nodiscard]] FramePlan          planFrame(int frame, bool screenshotRequested, ImDrawData* ui);
    void                             planExposure(FrameOptions& options);
    void                             placeWhatMoves();
    [[nodiscard]] std::optional<int> render(int frame, bool screenshotRequested, ImDrawData* ui);
    [[nodiscard]] std::optional<int> pictureSaved(
        const FramePlan& plan, const std::expected<std::filesystem::path, std::string>& picture);
    void                             startBenchmark();
    [[nodiscard]] std::optional<int> stepBenchmark(double realSeconds);
    [[nodiscard]] std::optional<int> stepCrossingBenchmark(Benchmark& benchmark,
                                                           double     realSeconds);

    // Benchmark routes (route_benchmark.cpp)
    void startRoute(const BenchmarkRoute& route);
    void arriveAtLeg(RouteRun& run, const RouteLeg& leg);
    void aimAlongRoute(const RouteRun& run, const RouteLeg& leg, const RouteMoment& moment);
    [[nodiscard]] std::optional<int> stepRoute(RouteRun& run, double wallSeconds);
    void                             reportRoute(const RouteRun& run);

    AppOptions                                 options_;
    std::optional<Postcard>                    postcard_;  // to go to when the habitat is ready
    SdlContext                                 sdl_;
    std::unique_ptr<SDL_Window, WindowDeleter> window_;
    GpuDevice                                  device_;
    ImGuiLayer                                 imgui_;
    Renderer                                   renderer_;
    SdlInput                                   input_;

    Scenario                             scenario_;
    std::optional<std::filesystem::path> habitatFile_;  // it was read from; none: made here
    // Whether scenario_ is the world around you: not while it is being generated, nor when that
    // came to nothing.
    bool                                   scenarioIsHere_ = false;
    std::shared_ptr<const HabitatGeometry> geometry_;
    std::unique_ptr<GpuWorld>              world_;
    std::unique_ptr<GpuLandscape>          landscape_;
    std::unique_ptr<GpuGroundCover>        groundCover_;
    std::unique_ptr<GpuTrees>              trees_;
    std::shared_ptr<const TerrainGrid>     terrain_;
    std::shared_ptr<const Settlements>     settlements_;
    std::unique_ptr<GpuSettlements>        gpuSettlements_;
    std::unique_ptr<GpuProps>              gpuProps_;
    std::unique_ptr<GpuBirds>              gpuBirds_;
    std::unique_ptr<GpuPeople>             gpuPeople_;
    std::unique_ptr<GpuTransit>            gpuTransit_;
    std::unique_ptr<PhysicsWorld>          physics_;
    std::vector<std::size_t>               thrown_;     // props: the balls thrown, oldest first
    std::vector<PropPlacement>             propPoses_;  // where the props are, for drawing
    std::vector<Bird>                      birdPoses_;
    std::vector<Person>                    peoplePoses_;
    std::vector<TramLine>                  tramLines_;
    std::optional<Passenger>               aboard_;               // a train, on foot or in a seat
    std::optional<OnPlatform>              platform_;             // stood on, when last looked
    bool                                   trainIsIn_   = false;  // with its doors open, there
    double                                 seatHeading_ = 0.0;  // the way its car faced last frame
    std::vector<Tram>                      trams_;
    HabitatMetrics                         metrics_;
    std::future<GeneratedWorld>            pending_;
    bool                                   placeWhenReady_ = false;

    std::future<SkyData>              pendingSky_;
    std::optional<astro::StarCatalog> catalog_;
    std::string                       skyStatus_;
    astro::SimTime                    simTime_;
    astro::SkyState                   sky_;
    Mat3d                             habitatFromSky_{1.0};  // EQJ -> the spinning habitat frame
    std::optional<astro::Identified>  identified_;
    std::optional<std::string>        pendingLookAt_;  // a star to look at once the catalog loads
    double                            identifiedAge_ = 0.0;  // seconds since it was named

    PlayerController          player_;
    LookRig                   look_;
    SimClock                  clock_;
    double                    spinPhase_        = 0.0;
    double                    animationSeconds_ = 0.0;  // wall clock, for ripples, rain and birds
    double                    gustDriftM_       = 0.0;  // how far the wind has carried the gusts
    double                    flockDriftM_      = 0.0;  // and the birds, which in still air stay
    std::optional<ThrownBall> ball_;
    Weather                   weather_;
    std::unique_ptr<AudioDevice>   audio_;  // null when silent
    std::future<audio::Recordings> pendingRecordings_;
    double                         stride_ = 0.0;  // metres walked since the last footstep
    gpu::CloudSettings             cloudSettings_;
    std::optional<Benchmark>       benchmark_;
    std::optional<RouteRun>        route_;  // a benchmark along a route instead
    std::vector<Tour>              tours_;
    std::optional<std::size_t>     touring_;  // which tour is running
    double                         tourSeconds_ = 0.0;
    std::string                    tourCaption_;
    double                         tourFade_ = 0.0;
    std::optional<Journey>         journey_;  // the guided crossing, while it is under way
    double                         journeySeconds_ = 0.0;
    JourneyPose                    journeyPose_;
    std::unique_ptr<PhotoMode>     photo_;              // while in photo mode
    int                            capturesTaken_ = 0;  // of --capture's pictures
    double                         viewRoll_ = 0.0;  // of the camera (radians), always easing to 0
    double                         frameSeconds_ = 0.0;  // real time since the last frame

    HudSettings   hudSettings_;
    EditorState   editor_;
    bool          showHud_ = true;
    std::string   caption_;                 // at the foot of the view while the HUD is hidden
    double        captionSeconds_ = 0.0;    // how much longer it stays
    float         normalFovDeg_   = 70.0F;  // what the binoculars go back to
    std::string   status_;
    double        fps_            = 0.0;
    double        frameMs_        = 0.0;
    std::uint32_t chunksDrawn_    = 0;
    std::uint64_t trianglesDrawn_ = 0;
};

}  // namespace StarshipSimulator
