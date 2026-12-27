#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "StarshipSimulator/core/habitat/HabitatGeometry.h"
#include "StarshipSimulator/core/habitat/land_layout.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/settlements.h"
#include "StarshipSimulator/core/procgen/terrain_grid.h"

// The tramway: one line down each valley, calling at the towns, on a track that follows the ground
// and crosses the river on a low viaduct; where the land runs around the axis instead, one line
// once round it; and in a torus a lift up each spoke to the hub. Where the trams are follows from
// the clock, like the weather and the birds, so nothing has to be simulated or saved. A habitat
// whose file draws a railway (RailwaySpec) gets that instead of the loop: see railway.h.
namespace StarshipSimulator
{

/// A stop: a platform beside the track, named after the place it serves.
struct TramStop
{
    std::string name;
    double      alongM = 0.0;  // how far along the line it is
    Vec3d       position{0.0};
    double      dwellS = 14.0;  // how long a tram waits there
};

/// A point on the track: where the rails run, how high they sit, and whether the ground is under
/// them at all.
struct TrackPoint
{
    Vec3d  position{0.0};  // on the rail head
    double alongM = 0.0;
    double railHeightM =
        0.0;  // of the rail head above the meridian profile (radius = profile - it)
    double aboveGroundM = 0.0;    // how far the formation stands above the land as it was found
    bool   carried      = false;  // on a trestle or a viaduct, with nothing but air underneath
    double planM = 0.0;  // where on the line's own plan: z down a valley, metres round a loop
    Vec2d  plan{0.0};    // on a drawn railway: where on the band's plan, y never wrapping
};

enum class LineKind : std::uint8_t
{
    VALLEY,  // a tramway down the valley floor, calling at the towns
    ENDCAP,  // a funicular up the endcap's ramp to the hub, where there is no gravity left (on a
             // sphere, up the polar slope to the window's rim)
    LOOP,    // a line that runs back into itself, always one way: a tramway once round the axis, or
             // a railway drawn in the habitat's file
    SPOKE,   // a lift in a torus, from the floor up through the tube and a spoke to the hub
};

/// How a drawn railway gets over water, or over ground too far below it to bank up to.
enum class BridgeKind : std::uint8_t
{
    VIADUCT,  // round masonry arches on piers
    GIRDER,   // a steel span between stone abutments, over a stream
};

struct RailBridge
{
    BridgeKind kind   = BridgeKind::VIADUCT;
    double     fromM  = 0.0;  // along the line, from abutment to abutment
    double     toM    = 0.0;
    int        spans  = 1;
    bool       wet    = false;  // it stands in water ...
    double     waterM = 0.0;    // ... whose surface is this far above the meridian profile
};

/// A platform beside a drawn railway, its edge following the track, and what stands on it.
struct RailPlatform
{
    double      alongM   = 0.0;  // of its middle
    double      lengthM  = 60.0;
    double      side     = 1.0;    // +1: left of the way the trains go, -1: right
    bool        building = false;  // a station house, rather than only a shelter
    std::string name;              // on its boards
};

/// One line of a drawn railway's timetable: when a train's middle is where, and how fast. Between
/// two knots it speeds up or slows down evenly.
struct TimetableKnot
{
    double timeS   = 0.0;  // since the start of the lap
    double alongM  = 0.0;
    double speedMS = 0.0;
};

/// One line, running the length of a valley (or up an endcap) and back, or round a loop.
struct TramLine
{
    LineKind kind    = LineKind::VALLEY;
    int      valley  = 0;    // the band of land it serves
    double   theta   = 0.0;  // the line runs along the axis at this angle (a loop: where it starts)
    double   z       = 0.0;  // a loop runs around the axis at this z
    double   radiusM = 1.0;  // of the floor it runs on, for arc lengths
    std::vector<TrackPoint> track;  // evenly spaced along the line
    std::vector<TramStop>   stops;
    double                  lengthM     = 0.0;
    double                  topSpeed    = 16.0;  // m/s between stops
    double                  lineSpeedMS = 19.0;  // a drawn railway: what it was laid out for
    int                     trams       = 3;     // sharing the line, spread over the timetable
    double                  journeyS    = 0.0;   // one end to the other, stops included
    // A funicular's stations: at the foot, and at the top.
    std::string footName   = "the valley";
    std::string summitName = "the hub";

    // A railway drawn in the habitat's file (a LOOP whose z changes on the way round). The rest is
    // empty for every other line.
    bool                       drawn        = false;
    int                        carsPerTrain = 1;
    LandBand                   band;  // whose plan the route is drawn on
    std::vector<RailBridge>    bridges;
    std::vector<RailPlatform>  platforms;
    std::vector<TimetableKnot> timetable;     // one lap (journeyS) for every train
    double                     phaseS = 0.0;  // how far into its lap the first train starts,
    double passesAtS  = -1.0;  // so that it passes here this long after the visit starts
    double showAlongM = 0.0;   // (along the line; negative: whenever it is due)
    // The track's segments by where they lie along the band, to find the ones near a point.
    std::vector<std::vector<std::uint32_t>> cells;
    double                                  cellM = 32.0;
};

/// What a car is, and so which mesh it is drawn with.
enum class CarKind : std::uint8_t
{
    TRAM,     // a single car with a nose at each end
    LIFT,     // a lift's cabin, going up and down: forward is round the axis
    DRIVING,  // the first or last car of a train: its cab faces `forward`
    COACH,    // a car in the middle of one
};

/// Where a tram is now.
struct Tram
{
    std::size_t line = 0;
    Vec3d       position{0.0};  // on the track, under the middle of the car
    Vec3d       forward{0.0, 0.0, 1.0};
    double      speedMS = 0.0;
    double      alongM  = 0.0;
    bool        atStop  = false;
    std::size_t stop    = 0;      // which one, when stopped
    bool        lift    = false;  // a lift's cabin, going up and down: forward is round the axis

    // A car of a train on a drawn railway stands on two bogies, each on the track where it is.
    CarKind              kind  = CarKind::TRAM;
    std::uint32_t        train = 0;      // which of the line's trains
    std::uint32_t        car   = 0;      // from the front
    bool                 last  = false;  // the driving car at the back: `forward` is its cab's way,
                                         // against the way it is going, and its lamps are red
    std::array<Vec3d, 2> bogies{Vec3d(0.0), Vec3d(0.0)};  // on the rail head: front, back
    std::array<Vec3d, 2> bogiesForward{Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, 1.0)};
    double               doorsOpen = 0.0;  // at a platform: 0 shut, 1 open all the way
    double               doorSide  = 0.0;  // which of them: +1 left of `forward`, -1 right of it
};

/// Plans where the habitat's lines run: a tramway down each valley, and a funicular from the foot
/// of the antisunward endcap's ramp up to the hub at the axis; or a loop round a band of land. The
/// alignment is smoothed into something that could be built -- as straight as it can be while
/// keeping its cuttings shallow -- so it does not follow every bump in the ground. Deterministic;
/// the stops come later.
[[nodiscard]] std::vector<TramLine> planTramLines(const HabitatGeometry& geometry,
                                                  const TerrainGrid&     grid);

/// Cuts and fills the land along the lines so the track lies on it: the corridor is graded to the
/// alignment and blended back into the natural ground at its edges, and the woods are cleared from
/// it. Where the ground falls too far below the alignment it is left alone and the track is carried
/// on a trestle instead. Call it before planning anything else that stands on the ground.
void gradeForTrack(TerrainGrid& grid, const std::vector<TramLine>& lines);

/// Adds the stops: every town a valley line passes and halts in between, stations at the ends of a
/// funicular and halts at the terraces on the way.
void addTramStops(std::vector<TramLine>& lines, const Settlements& settlements);

/// How far a point on the floor is from the edge of what the lines have laid on it, their beds of
/// stones (`bedM` to each side) and the railways' platforms (m, negative on it), if that is within
/// `reachM`; farther off, any distance beyond that. Nothing grows there.
[[nodiscard]] double trackbedDistance(const std::vector<TramLine>& lines, double z, double theta,
                                      double bedM, double reachM);

/// Whether a point on the floor is within `clearM` of a line's track: where trees are kept off
/// and the ground is levelled for the formation.
[[nodiscard]] bool nearTrack(const std::vector<TramLine>& lines, double z, double theta,
                             double clearM);

/// The trams of every line at a moment (`seconds` is wall-clock time, like the spin).
[[nodiscard]] std::vector<Tram> tramsAt(const std::vector<TramLine>& lines, double seconds);

/// Where a tram is when it has travelled `alongM` down a line (on a loop, as far round as that is).
[[nodiscard]] TrackPoint pointAlong(const TramLine& line, double alongM);

/// A sleeper of a drawn railway's track: where one goes, and what lies round it (track_details.h).
struct TrackSpot
{
    // Bits of `lies`:
    static constexpr std::uint32_t kStones    = 1;  // stones between it and the next
    static constexpr std::uint32_t kShoulders = 2;  // and heaped at its ends, down to the ground
    static constexpr std::uint32_t kJoint     = 4;  // the rails are joined between it and the next

    Vec3f position{0.0F};      // the middle of the track at the rail head, from the chunk's origin
    std::uint32_t number = 0;  // along the line
    Vec4f         rotation{0.0F, 0.0F, 0.0F, 1.0F};  // quaternion (x, y, z, w)
    std::uint32_t lies = 0;
};

/// The track's mesh, in chunks: rails, sleepers, ballast, and piers where it crosses water. Each
/// chunk's vertices are relative to its own origin. A drawn railway has the same stretch several
/// times over, in less detail for farther away; each is drawn between two distances from its
/// centre.
struct TrackChunk
{
    Vec3d   origin{0.0};
    CpuMesh mesh;
    Vec3d   centre{0.0};  // of its bounding sphere, relative to the origin
    double  radius  = 0.0;
    double  nearM   = 0.0;
    double  farM    = 2500.0;
    bool    wires   = false;  // drawn by the wire pass, and throws no shadow
    bool    scatter = false;  // stones lying about on the ground: a strip that throws no shadow
    // How many whole kTrackRepeatM (track_details.h) have been taken off the way along the line
    // that its uv holds: ten kilometres out a float has not the digits left for a stone.
    std::uint32_t          repeats = 0;
    std::vector<TrackSpot> sleepers;  // drawn apart from the mesh, a mesh for all of them
};

/// Whether a chunk is drawn from `awayM` to its middle, with nothing drawn beyond `rangeM`. One
/// that is the only one of its stretch is there as long as any of it is in range; levels of detail
/// take over from one another at their common middle. Whatever stands on a chunk goes by this too,
/// or there would be stretches of it without.
[[nodiscard]] bool trackShows(double nearM, double farM, double radius, bool wires, double awayM,
                              double rangeM);

[[nodiscard]] std::vector<TrackChunk> buildTrackMeshes(const std::vector<TramLine>& lines);

/// How big a tram car is: its body, for the physics that carries you when you ride on one.
inline constexpr double kTramBodyHeightM = 3.1;
inline constexpr double kTramBodyLengthM = 12.4;
inline constexpr double kTramBodyWidthM  = 2.5;

/// One tram car, 12 m long, facing +z with its floor at y = 0 and its middle at x = 0.
[[nodiscard]] CpuMesh buildTramMesh();

/// How big a lift's cabin is: its floor square, and its height inside.
inline constexpr double kLiftCabinM       = 4.0;
inline constexpr double kLiftCabinHeightM = 3.0;

/// A lift's cabin: a floor, glass sides at +-x and a roof, open at both ends (+-z) where you walk
/// in; its floor at y = 0.
[[nodiscard]] CpuMesh buildLiftMesh();

/// Vertex materials of the transit meshes. shaders/include/railway.glsl has the same list.
namespace transit_material
{
inline constexpr std::uint32_t kBallast  = 0;
inline constexpr std::uint32_t kRail     = 1;
inline constexpr std::uint32_t kPier     = 2;
inline constexpr std::uint32_t kPlatform = 3;
inline constexpr std::uint32_t kBody     = 4;  // the tram's painted sides
inline constexpr std::uint32_t kGlass    = 5;  // its windows
inline constexpr std::uint32_t kRoof     = 6;
inline constexpr std::uint32_t kSkirt    = 7;  // its dark underframe and doors
inline constexpr std::uint32_t kDeck     = 8;  // the girder deck of a trestle or a viaduct

// A drawn railway (railway.h). uv is in metres: along the track, and across or up.
inline constexpr std::uint32_t kStones     = 9;   // crushed stone round the sleepers
inline constexpr std::uint32_t kSleeper    = 10;  // one of them
inline constexpr std::uint32_t kTrackBed   = 11;  // both, drawn on: for a few hundred metres off
inline constexpr std::uint32_t kTrackFar   = 12;  // the whole track as one strip
inline constexpr std::uint32_t kRailHead   = 13;  // polished where the wheels run
inline constexpr std::uint32_t kRailSide   = 14;
inline constexpr std::uint32_t kMasonry    = 15;  // coursed; v is the height above the water
inline constexpr std::uint32_t kVoussoir   = 16;  // an arch's ring: u round it, v out from it
inline constexpr std::uint32_t kArchSoffit = 17;  // its underside: u round it, v across
inline constexpr std::uint32_t kCoping     = 18;  // dressed slabs, along u
inline constexpr std::uint32_t kGirder     = 19;  // painted steel
inline constexpr std::uint32_t kGalvanised = 20;  // masts
inline constexpr std::uint32_t kInsulator  = 21;
inline constexpr std::uint32_t kWire       = 22;  // the wire pass only
inline constexpr std::uint32_t kConcrete   = 23;
// Stations.
inline constexpr std::uint32_t kPaving      = 24;  // a platform: u along it, v in from its edge
inline constexpr std::uint32_t kPlaster     = 25;
inline constexpr std::uint32_t kBoards      = 26;  // upright timber cladding, u across them
inline constexpr std::uint32_t kTimber      = 27;  // beams and benches
inline constexpr std::uint32_t kSlates      = 28;  // u along the eaves, v up the slope
inline constexpr std::uint32_t kPane        = 29;  // a lit room behind glass
inline constexpr std::uint32_t kSignBlue    = 30;
inline constexpr std::uint32_t kLettering   = 31;
inline constexpr std::uint32_t kClockFace   = 32;  // uv from -1 to 1 across the dial
inline constexpr std::uint32_t kLampGlass   = 33;
inline constexpr std::uint32_t kPaintedIron = 34;
// Trains. The shader paints the body from the vertex's place in the car.
inline constexpr std::uint32_t kCarShell    = 40;
inline constexpr std::uint32_t kCarCab      = 41;  // the shell of a driving car's nose
inline constexpr std::uint32_t kCarRoof     = 42;
inline constexpr std::uint32_t kCarUnder    = 43;  // underframe, bogies, couplings
inline constexpr std::uint32_t kCarWheel    = 44;
inline constexpr std::uint32_t kCarKit      = 45;  // light grey boxes on the roof
inline constexpr std::uint32_t kCarFar      = 46;  // the whole car as one box
inline constexpr std::uint32_t kPantograph  = 47;
inline constexpr std::uint32_t kInsideWall  = 48;  // what a passenger sees
inline constexpr std::uint32_t kInsideTrim  = 49;
inline constexpr std::uint32_t kInsideFloor = 50;
inline constexpr std::uint32_t kInsideSeat  = 51;
inline constexpr std::uint32_t kInsideLamp  = 52;
// The track near the eye (track_details.h).
inline constexpr std::uint32_t kLooseStone = 53;  // uv: its own number, its height above the bed
inline constexpr std::uint32_t kFastening  = 54;  // plates, clips and bolts
inline constexpr std::uint32_t kNumberPlate =
    55;  // on a mast: uv.x ten times its number and 0 to 9 across, v 0 to 1 up
// The parts of a train near the eye.
inline constexpr std::uint32_t kCarCase =
    56;                                       // equipment boxes: uv on their faces, from the middle
inline constexpr std::uint32_t kBogie  = 57;  // painted steel, dusty
inline constexpr std::uint32_t kSpring = 58;  // uv.y the height up its coils
inline constexpr std::uint32_t kRubber = 59;  // bellows, hoses, door seals
inline constexpr std::uint32_t kCoin   = 60;  // laid on the rail; uv from its middle, -1 to 1
}  // namespace transit_material

}  // namespace StarshipSimulator
