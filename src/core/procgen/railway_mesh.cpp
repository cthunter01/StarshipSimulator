#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/MeshWriter.h"
#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/procgen/rail_station.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/track_details.h"
#include "StarshipSimulator/core/procgen/transit.h"

// The meshes of a drawn railway: the track three times over (stones and sleepers, a drawn strip, a
// line), its viaducts and girders, and the masts and wires over it. Heights are measured from the
// rail head and distances across from the track's middle, positive to the left of the way it runs.
namespace StarshipSimulator
{

namespace
{

using Strip   = MeshWriter::Strip;
using Station = MeshWriter::Station;
using namespace transit_material;  // NOLINT(google-build-using-namespace): the names, just here

constexpr std::size_t kChunkPoints = 30;  // of track to a chunk: about 120 m
// Where one level of detail gives way to the next.
constexpr double kCloseM      = 260.0;   // sleepers, stones, a rail's true shape
constexpr double kMiddleM     = 1300.0;  // sleepers drawn on, masts as lines
constexpr double kEverywhereM = 1e9;
constexpr double kWiresM      = 420.0;
constexpr double kRolledM     = 60.0;    // the stones that have rolled off the bed
constexpr double kBridgeM     = 1700.0;  // a bridge with all its mouldings

// The masonry's mouldings.
constexpr double kStringTopM   = -0.50;  // the string course under the parapet
constexpr double kStringUnderM = -0.74;
constexpr double kParapetM     = 0.12;  // the parapet's top, under its coping
constexpr double kParapetInM   = 1.74;
constexpr double kAbutmentM    = 7.0;   // how far it runs back into the bank
constexpr double kPierTaper    = 0.03;  // a pier's sides lean in this much for each metre up
constexpr double kPierFootM    = 1.8;   // how far they go into the ground
constexpr double kRingM        = 0.52;  // an arch's ring of voussoirs
constexpr double kRingProudM   = 0.05;

// The overhead line.
constexpr double kMastStepM   = 46.0;
constexpr double kMastOutM    = 2.75;
constexpr double kMastTopM    = 6.6;
constexpr double kCarrierM    = 6.15;  // the wire that carries the contact wire, at the masts
constexpr double kCarrierSagM = 0.55;
constexpr double kStaggerM    = 0.2;  // the contact wire zigzags, to wear the pantographs evenly

/// One railway's track points with their frames, and what lies under each.
struct Way
{
    const TramLine*        line;
    std::vector<RailFrame> frames;

    explicit Way(const TramLine& of) : line(&of)
    {
        frames.reserve(of.track.size());
        for (const TrackPoint& point : of.track)
        {
            frames.push_back(railFrameAt(of, point.alongM));
        }
        frames.back() = frames.front();
    }

    /// The bridge a place on the line lies on, if any.
    [[nodiscard]] const RailBridge* bridgeAt(double alongM) const
    {
        for (const RailBridge& bridge : line->bridges)
        {
            const double into = alongM - bridge.fromM;
            const double span = bridge.toM - bridge.fromM;
            if ((into >= 0.0 && into <= span) ||
                (into + line->lengthM >= 0.0 && into + line->lengthM <= span))
            {
                return &bridge;
            }
        }
        return nullptr;
    }

    /// The ground's height under the track there, from the rail head (negative).
    [[nodiscard]] double groundAt(double alongM) const
    {
        double where     = std::fmod(alongM, line->lengthM);
        where            = where < 0.0 ? where + line->lengthM : where;
        const auto after = std::ranges::lower_bound(line->track, where, {}, &TrackPoint::alongM);
        const TrackPoint& point = after == line->track.end() ? line->track.back() : *after;
        return -kFormationDropM - point.aboveGroundM;
    }
};

/// The stations of points `from` to `to` (inclusive), every `every`th and the last. Their way along
/// the line is counted from `zeroM`.
std::vector<Station> pathOver(const Way& way, std::size_t from, std::size_t to, std::size_t every,
                              double zeroM)
{
    std::vector<Station> path;
    for (std::size_t i = from; i <= to; i = i == to ? to + 1 : std::min(i + every, to))
    {
        const RailFrame& frame = way.frames[i];
        path.push_back({.position = frame.position,
                        .side     = frame.side,
                        .up       = frame.up,
                        .along    = way.line->track[i].alongM - zeroM});
    }
    return path;
}

/// A strip of a profile facing one way.
Strip flat(const Vec2d& a, const Vec2d& b, const Vec2d& normal, double va, double vb,
           std::uint32_t material)
{
    return {.a        = a,
            .b        = b,
            .normalA  = normal,
            .normalB  = normal,
            .va       = va,
            .vb       = vb,
            .material = material};
}

/// A rail as a plain bar, for farther off: `middle` is where, `rail` which of the two (-1 or +1).
void addPlainRail(std::vector<Strip>& profile, double middle, double rail)
{
    constexpr double kHead = 0.034;
    profile.push_back(flat(Vec2d(middle - kHead, 0.0), Vec2d(middle + kHead, 0.0), Vec2d(0.0, 1.0),
                           -kHead * rail, kHead * rail, kRailHead));
    for (const double way : {-1.0, 1.0})
    {
        const double x = middle + (way * kHead);
        profile.push_back(flat(Vec2d(x, kSleeperTopM), Vec2d(x, 0.0), Vec2d(way, 0.0), kSleeperTopM,
                               0.0, kRailSide));
    }
}

/// The profile of the two rails: their true shape, or a plain bar for farther off. The head's v is
/// how far across it a point is, outward from its middle; the sides' the height.
void addRails(std::vector<Strip>& profile, bool trueShape)
{
    for (const double rail : {-1.0, 1.0})
    {
        const double middle = 0.5 * kRailGaugeM * rail;
        const auto   at     = [middle](double x, double y) { return Vec2d(middle + x, y); };
        if (!trueShape)
        {
            addPlainRail(profile, middle, rail);
            continue;
        }
        for (const double way : {-1.0, 1.0})
        {
            // Down one side: the crown, its rounded corner, the head's side and underside, the
            // web, and the foot with its edge.
            struct Point
            {
                double x;
                double y;
                double nx;
                double ny;
            };
            constexpr std::array<Point, 10> kShape{
                {{.x = 0.0, .y = 0.0, .nx = 0.0, .ny = 1.0},
                 {.x = 0.021, .y = -0.0008, .nx = 0.12, .ny = 0.99},
                 {.x = 0.030, .y = -0.005, .nx = 0.70, .ny = 0.71},
                 {.x = 0.0345, .y = -0.013, .nx = 1.0, .ny = 0.05},
                 {.x = 0.0345, .y = -0.030, .nx = 1.0, .ny = -0.10},
                 {.x = 0.009, .y = -0.043, .nx = 0.75, .ny = -0.66},
                 {.x = 0.0075, .y = -0.085, .nx = 1.0, .ny = 0.0},
                 {.x = 0.0115, .y = -0.124, .nx = 0.85, .ny = 0.53},
                 {.x = 0.054, .y = -0.139, .nx = 0.25, .ny = 0.97},
                 {.x = 0.054, .y = -0.151, .nx = 1.0, .ny = 0.0}}};
            for (std::size_t k = 0; k + 1 < kShape.size(); ++k)
            {
                const Point& a    = kShape.at(k);
                const Point& b    = kShape.at(k + 1);
                const bool   head = k < 3;
                // The foot's edge is sharp; everything above it is rolled round.
                const Vec2d in = k + 2 == kShape.size() ? Vec2d(b.nx, b.ny) : Vec2d(a.nx, a.ny);
                profile.push_back({.a        = at(way * a.x, a.y),
                                   .b        = at(way * b.x, b.y),
                                   .normalA  = glm::normalize(Vec2d(way * in.x, in.y)),
                                   .normalB  = glm::normalize(Vec2d(way * b.nx, b.ny)),
                                   .va       = head ? way * a.x * rail : a.y,
                                   .vb       = head ? way * b.x * rail : b.y,
                                   .material = head ? kRailHead : kRailSide});
            }
        }
    }
}

/// The bed under them: stones on the ground, or a trough of them between a viaduct's parapets.
void addBed(std::vector<Strip>& profile, bool heaped, std::uint32_t material)
{
    const double half = heaped ? kBedHalfM : kParapetInM;
    profile.push_back(flat(Vec2d(-half, kStonesTopM), Vec2d(half, kStonesTopM), Vec2d(0.0, 1.0),
                           -half, half, material));
}

/// A bed's shoulder, cut across at one place along the line: from the edge of the sleepers' stones
/// down to the ground and out over it.
struct ShoulderCut
{
    double                alongM = 0.0;  // counted from the stretch's zeroM, as in pathOver
    std::array<Vec3d, 4>  points{};
    std::array<Vec3d, 4>  normals{};
    std::array<double, 4> v{};
    // Where the strip of rolled stones starts: a little up the slope, and just over the ground.
    Vec3d rolls{0.0};
};

/// `loose` is how much the heap differs here from one tipped by the book, 0 to 1.
ShoulderCut cutShoulder(const Way& way, double side, double along, double zeroM, double loose)
{
    const RailFrame            frame = railFrameAt(*way.line, along);
    const double               out   = loose * ((0.050 * std::sin((along * 2.9) + (side * 1.3))) +
                                                (0.035 * std::sin((along * 7.7) + (side * 4.1))));
    const double               sag   = loose * 0.022 * std::sin((along * 4.3) + (side * 2.2));
    const std::array<Vec2d, 4> points{Vec2d(kBedHalfM, kStonesTopM),
                                      Vec2d(kBedHalfM + 0.16, kStonesTopM - 0.045 + sag),
                                      Vec2d(kBedToeM + out, -kFormationDropM - 0.03),
                                      Vec2d(kBedToeM + 0.42, -kFormationDropM + 0.010)};
    const std::array<Vec2d, 4> facing{Vec2d(0.12, 1.0), Vec2d(0.42, 1.0), Vec2d(0.60, 1.0),
                                      Vec2d(0.40, 1.0)};
    ShoulderCut                cut{.alongM = along - zeroM};
    cut.rolls = frame.at(side * (kBedToeM - 0.14 + out), -kFormationDropM + 0.030);
    for (std::size_t p = 0; p < points.size(); ++p)
    {
        cut.points.at(p) = frame.at(side * points.at(p).x, points.at(p).y);
        cut.normals.at(p) =
            glm::normalize((frame.side * (side * facing.at(p).x)) + (frame.up * facing.at(p).y));
        cut.v.at(p) =
            p == 0 ? side * kBedHalfM
                   : cut.v.at(p - 1) + (side * glm::distance(points.at(p), points.at(p - 1)));
    }
    return cut;
}

/// The shoulders of a heaped bed, which round over and run down into the ground. Close by, no two
/// sleepers' worth of them were tipped alike; and what has rolled off onto the level ground is a
/// strip of its own, `rolled`, where the shader leaves only a stone here and there. The way along
/// the line is counted from `zeroM`, as in pathOver.
void addShoulders(MeshWriter& mesh, MeshWriter* rolled, const Way& way, double from, double to,
                  double zeroM)
{
    const bool   closeBy = rolled != nullptr;
    const double step    = closeBy ? kSleeperStepM : 4.0;
    const int    pieces  = std::max(1, static_cast<int>(std::lround((to - from) / step)));
    // The strip between points `p` and `p` + 1 of two cuts, starting from a and b.
    const auto strip = [](MeshWriter& into, const ShoulderCut& last, const ShoulderCut& here,
                          std::size_t p, const Vec3d& a, const Vec3d& b) {
        into.smoothQuad(
            {a, b, here.points.at(p + 1), last.points.at(p + 1)},
            {last.normals.at(p), here.normals.at(p), here.normals.at(p + 1),
             last.normals.at(p + 1)},
            {Vec2d(last.alongM, last.v.at(p)), Vec2d(here.alongM, here.v.at(p)),
             Vec2d(here.alongM, here.v.at(p + 1)), Vec2d(last.alongM, last.v.at(p + 1))},
            kStones);
    };
    for (const double side : {-1.0, 1.0})
    {
        ShoulderCut last = cutShoulder(way, side, from, zeroM, 0.0);
        for (int k = 1; k <= pieces; ++k)
        {
            const double along = std::lerp(from, to, static_cast<double>(k) / pieces);
            // Nothing loose at the ends of a piece, so that it meets the next.
            const double      loose = closeBy && k < pieces ? 1.0 : 0.0;
            const ShoulderCut here  = cutShoulder(way, side, along, zeroM, loose);
            for (const std::size_t p : {0U, 1U})
            {
                strip(mesh, last, here, p, last.points.at(p), here.points.at(p));
            }
            if (rolled != nullptr)
            {
                strip(*rolled, last, here, 2, last.rolls, here.rolls);
            }
            last = here;
        }
    }
}

void addSleepers(MeshWriter& mesh, const Way& way, double from, double to)
{
    for (auto k = static_cast<std::int64_t>(std::ceil(from / kSleeperStepM));
         static_cast<double>(k) * kSleeperStepM < to; ++k)
    {
        const RailFrame frame = railFrameAt(*way.line, static_cast<double>(k) * kSleeperStepM);
        // None lies quite like the next.
        const double skew = 0.02 * std::sin(static_cast<double>(k) * 12.9898);
        const double sunk = 0.006 * std::sin(static_cast<double>(k) * 78.233);
        const Vec3d  side = glm::normalize(frame.side + (frame.ahead * skew));
        const Vec3d  over = glm::cross(side, frame.up);
        mesh.box(frame.at(0.015 * std::sin(static_cast<double>(k) * 37.7),
                          kSleeperTopM - 0.08 - std::abs(sunk)),
                 side * 0.94, frame.up * 0.08, over * 0.12, kSleeper);
    }
}

/// Where the sleepers of a stretch go, for the ones near the eye to be drawn one by one.
void listSleepers(std::vector<TrackSpot>& spots, const Way& way, const Vec3d& origin, double from,
                  double to, std::uint32_t lies)
{
    for (auto k = static_cast<std::int64_t>(std::ceil(from / kSleeperStepM));
         static_cast<double>(k) * kSleeperStepM < to; ++k)
    {
        const RailFrame frame = railFrameAt(*way.line, static_cast<double>(k) * kSleeperStepM);
        const Quatd     turn  = glm::normalize(
            glm::quat_cast(Mat3d(glm::cross(frame.up, frame.ahead), frame.up, frame.ahead)));
        spots.push_back({.position = Vec3f(frame.position - origin),
                         .number   = static_cast<std::uint32_t>(k),
                         .rotation = {static_cast<float>(turn.x), static_cast<float>(turn.y),
                                      static_cast<float>(turn.z), static_cast<float>(turn.w)},
                         .lies     = lies | (k % kRailSleepers == 0 ? TrackSpot::kJoint : 0U)});
    }
}

/// What the track lies on along one stretch.
enum class Under : std::uint8_t
{
    GROUND,
    ARCHES,
    GIRDER,
};

Under underAt(const Way& way, std::size_t segment)
{
    const double middle =
        0.5 * (way.line->track[segment].alongM + way.line->track[segment + 1].alongM);
    const RailBridge* bridge = way.bridgeAt(middle);
    if (bridge == nullptr)
    {
        return Under::GROUND;
    }
    return bridge->kind == BridgeKind::VIADUCT ? Under::ARCHES : Under::GIRDER;
}

/// Calls `draw(from, to, under)` for each run of points with the same thing under them.
template <typename Draw>
void forEachRun(const Way& way, std::size_t from, std::size_t to, Draw draw)
{
    std::size_t start = from;
    while (start < to)
    {
        const Under under = underAt(way, start);
        std::size_t end   = start + 1;
        while (end < to && underAt(way, end) == under)
        {
            ++end;
        }
        draw(start, end, under);
        start = end;
    }
}

/// Finishes a chunk: every level of detail of a stretch is measured from the same middle, so
/// exactly one of them is drawn.
void close(std::vector<TrackChunk>& chunks, MeshWriter& mesh, const Vec3d& origin,
           const Vec3d& middle, double nearM, double farM, bool wires = false)
{
    if (mesh.mesh().indices.empty())
    {
        return;
    }
    TrackChunk chunk;
    chunk.origin = origin;
    chunk.mesh   = mesh.take();
    chunk.centre = middle - origin;
    for (const Vertex& vertex : chunk.mesh.vertices)
    {
        chunk.radius = std::max(chunk.radius, glm::distance(Vec3d(vertex.position), chunk.centre));
    }
    chunk.nearM = nearM;
    chunk.farM  = farM;
    chunk.wires = wires;
    chunks.push_back(std::move(chunk));
}

// ---- The track ----------------------------------------------------------------------------------

void addTrack(std::vector<TrackChunk>& chunks, const Way& way, std::size_t from, std::size_t to)
{
    const Vec3d            origin = way.frames[(from + to) / 2].position;
    MeshWriter             close0(origin);
    MeshWriter             middle(origin);
    MeshWriter             far(origin);
    MeshWriter             rolled(origin);
    std::vector<TrackSpot> sleepers;
    const double           repeats = std::floor(way.line->track[from].alongM / kTrackRepeatM);
    const double           zeroM   = repeats * kTrackRepeatM;
    const std::size_t      first   = chunks.size();
    forEachRun(way, from, to, [&](std::size_t a, std::size_t b, Under under) {
        const std::vector<Station> path = pathOver(way, a, b, 1, zeroM);
        std::vector<Strip>         fine;
        std::vector<Strip>         plain;
        if (under != Under::GIRDER)
        {
            addBed(fine, under == Under::GROUND, kStones);
            addBed(plain, under == Under::GROUND, kTrackBed);
        }
        addRails(fine, true);
        addRails(plain, false);
        close0.sweep(path, fine);
        middle.sweep(path, plain);
        const double  start = way.line->track[a].alongM;
        const double  end   = way.line->track[b].alongM;
        std::uint32_t lies  = under == Under::GIRDER ? 0U : TrackSpot::kStones;
        lies |= under == Under::GROUND ? TrackSpot::kShoulders : 0U;
        listSleepers(sleepers, way, origin, start, end, lies);
        if (under == Under::GROUND)
        {
            addShoulders(close0, &rolled, way, start, end, zeroM);
            addShoulders(middle, nullptr, way, start, end, zeroM);
        }
        if (under == Under::GIRDER)
        {
            addSleepers(middle, way, start, end);
        }
        const std::vector<Strip> line{
            flat(Vec2d(-2.0, -0.1), Vec2d(2.0, -0.1), Vec2d(0.0, 1.0), -2.0, 2.0, kTrackFar),
            flat(Vec2d(2.0, -0.1), Vec2d(2.6, -1.4), glm::normalize(Vec2d(1.0, 0.6)), 2.0, 3.4,
                 kTrackFar),
            flat(Vec2d(-2.0, -0.1), Vec2d(-2.6, -1.4), glm::normalize(Vec2d(-1.0, 0.6)), 2.0, 3.4,
                 kTrackFar)};
        far.sweep(pathOver(way, a, b, 3, zeroM), line);
    });
    close(chunks, close0, origin, origin, 0.0, kCloseM);
    chunks.back().sleepers = std::move(sleepers);
    if (!rolled.mesh().indices.empty())
    {
        close(chunks, rolled, origin, origin, 0.0, kRolledM);
        chunks.back().scatter = true;
    }
    close(chunks, middle, origin, origin, kCloseM, kMiddleM);
    close(chunks, far, origin, origin, kMiddleM, kEverywhereM);
    for (std::size_t k = first; k < chunks.size(); ++k)
    {
        chunks[k].repeats = static_cast<std::uint32_t>(repeats);
    }
}

// ---- Masonry ------------------------------------------------------------------------------------

/// Builds one bridge's stonework. Faces take their courses from how high they are above the water
/// (or the ground at the lowest pier), so the courses run level from pier to pier.
class Mason
{
public:
    Mason(MeshWriter& mesh, const Way& way, const RailBridge& bridge)
      : mesh_(&mesh), way_(&way), datum_(way.line->radiusM - bridge.waterM)
    {
    }

    [[nodiscard]] Vec3d place(double alongM, double x, double y) const
    {
        return railFrameAt(*way_->line, alongM).at(x, y);
    }
    [[nodiscard]] double heightOf(const Vec3d& p) const { return datum_ - std::hypot(p.x, p.y); }

    void face(const std::array<Vec3d, 4>& corners, const Vec3d& normal,
              const std::array<double, 4>& u, std::uint32_t material = kMasonry)
    {
        mesh_->quad(corners, normal,
                    {Vec2d(u[0], heightOf(corners[0])), Vec2d(u[1], heightOf(corners[1])),
                     Vec2d(u[2], heightOf(corners[2])), Vec2d(u[3], heightOf(corners[3]))},
                    material);
    }

    /// A wall along one side of the line, between two heights at each end.
    void wall(double from, double to, double x, const Vec2d& bottom, double top)
    {
        const Vec3d a   = place(from, x, bottom.x);
        const Vec3d b   = place(to, x, bottom.y);
        const Vec3d c   = place(to, x, top);
        const Vec3d d   = place(from, x, top);
        const Vec3d out = railFrameAt(*way_->line, 0.5 * (from + to)).side * (x > 0.0 ? 1.0 : -1.0);
        face({a, b, c, d}, out, {from, to, to, from});
    }

    /// A pier's shaft, its foot in the ground, leaning in a little all the way up.
    void pier(double alongM, double halfLengthM, double halfAcross, double top, double foot)
    {
        const RailFrame frame = railFrameAt(*way_->line, alongM);
        const double    lean  = kPierTaper * (top - foot);
        const auto      at    = [&](double a, double x, bool low) {
            const double more = low ? lean : 0.0;
            return frame.at(x * (halfAcross + more), low ? foot : top) +
                   (frame.ahead * (a * (halfLengthM + more)));
        };
        for (const double way : {-1.0, 1.0})
        {
            face({at(-1.0, way, true), at(1.0, way, true), at(1.0, way, false),
                  at(-1.0, way, false)},
                 frame.side * way,
                 {alongM - halfLengthM, alongM + halfLengthM, alongM + halfLengthM,
                  alongM - halfLengthM});
            face({at(way, -1.0, true), at(way, 1.0, true), at(way, 1.0, false),
                  at(way, -1.0, false)},
                 frame.ahead * way, {-halfAcross, halfAcross, halfAcross, -halfAcross});
        }
    }

    /// The pointed noses that part the water at either side of a pier's foot.
    void cutwaters(double alongM, double halfLengthM, double halfAcross, double top, double foot)
    {
        const RailFrame frame = railFrameAt(*way_->line, alongM);
        const double    half  = halfLengthM + 0.08;
        for (const double way : {-1.0, 1.0})
        {
            const auto at = [&](double a, double out, double y) {
                return frame.at(way * (halfAcross + out), y) + (frame.ahead * a);
            };
            for (const double end : {-1.0, 1.0})
            {
                const Vec3d normal =
                    glm::normalize((frame.side * way * half) + (frame.ahead * end * 1.05));
                face({at(end * half, 0.0, foot), at(0.0, 1.05, foot), at(0.0, 1.05, top),
                      at(end * half, 0.0, top)},
                     normal, {0.0, 1.4, 1.4, 0.0});
                const Vec3d a = at(end * half, 0.0, top);
                const Vec3d b = at(0.0, 1.05, top);
                const Vec3d c = at(0.0, 0.0, top + 0.55);
                Vec3d       n = glm::normalize(glm::cross(b - a, c - a));
                n             = glm::dot(n, frame.up) < 0.0 ? -n : n;
                mesh_->triangle({a, b, c}, n, {Vec2d(0.0, 0.0), Vec2d(1.4, 0.0), Vec2d(0.7, 0.8)},
                                kCoping);
            }
        }
    }

    /// One round arch from pier to pier, both its faces up to the string course.
    void arch(double from, double to, double springFrom, double springTo, int pieces)
    {
        const double radius = 0.5 * (to - from);
        const double middle = 0.5 * (from + to);
        const double half   = kViaductHalfM + kRingProudM;
        const auto   along  = [&](int k, double r) {
            return middle - (r * std::cos(kPi * k / pieces));
        };
        const auto up = [&](int k, double r) {
            const double t = std::clamp((along(k, radius) - from) / (to - from), 0.0, 1.0);
            return std::lerp(springFrom, springTo, t) + (r * std::sin(kPi * k / pieces));
        };
        for (int k = 0; k < pieces; ++k)
        {
            const double a = along(k, radius);
            const double b = along(k + 1, radius);
            // The barrel, seen from underneath.
            const std::array<Vec3d, 4> soffit{
                place(a, -half, up(k, radius)), place(b, -half, up(k + 1, radius)),
                place(b, half, up(k + 1, radius)), place(a, half, up(k, radius))};
            const RailFrame here   = railFrameAt(*way_->line, middle);
            const auto      inward = [&](int at) {
                return glm::normalize((here.ahead * std::cos(kPi * at / pieces)) -
                                      (here.up * std::sin(kPi * at / pieces)));
            };
            const double u0 = radius * kPi * k / pieces;
            const double u1 = radius * kPi * (k + 1) / pieces;
            mesh_->smoothQuad(
                soffit, {inward(k), inward(k + 1), inward(k + 1), inward(k)},
                {Vec2d(u0, -half), Vec2d(u1, -half), Vec2d(u1, half), Vec2d(u0, half)},
                kArchSoffit);
            for (const double way : {-1.0, 1.0})
            {
                wall(a, b, way * kViaductHalfM, Vec2d(up(k, radius), up(k + 1, radius)),
                     kStringUnderM);
                // The ring, standing a little proud of the wall.
                const double outer = radius + kRingM;
                const Vec3d  p0    = place(a, way * half, up(k, radius));
                const Vec3d  p1    = place(b, way * half, up(k + 1, radius));
                const Vec3d  p2    = place(along(k + 1, outer), way * half, up(k + 1, outer));
                const Vec3d  p3    = place(along(k, outer), way * half, up(k, outer));
                mesh_->quad({p0, p1, p2, p3}, here.side * way,
                            {Vec2d(u0, 0.0), Vec2d(u1, 0.0), Vec2d(u1, kRingM), Vec2d(u0, kRingM)},
                            kVoussoir);
                const Vec3d back2 =
                    place(along(k + 1, outer), way * kViaductHalfM, up(k + 1, outer));
                const Vec3d back3 = place(along(k, outer), way * kViaductHalfM, up(k, outer));
                mesh_->smoothQuad(
                    {p3, p2, back2, back3},
                    {-inward(k), -inward(k + 1), -inward(k + 1), -inward(k)},
                    {Vec2d(u0, 0.0), Vec2d(u1, 0.0), Vec2d(u1, 0.05), Vec2d(u0, 0.05)}, kVoussoir);
            }
        }
    }

    /// The block a bridge's end stands on, running back into the bank.
    void abutment(double alongM, double ahead, double halfAcross, double top, double faceM)
    {
        const double foot = way_->groundAt(alongM) - 2.6;
        const double back = alongM - (ahead * kAbutmentM);
        const double face = alongM + (ahead * faceM);
        for (int k = 0; k < 3; ++k)
        {
            const double a = std::lerp(back, face, k / 3.0);
            const double b = std::lerp(back, face, (k + 1) / 3.0);
            for (const double way : {-1.0, 1.0})
            {
                wall(a, b, way * halfAcross, Vec2d(foot, foot), top);
            }
        }
        const RailFrame frame = railFrameAt(*way_->line, face);
        this->face({frame.at(-halfAcross, foot), frame.at(halfAcross, foot),
                    frame.at(halfAcross, top), frame.at(-halfAcross, top)},
                   frame.ahead * ahead, {-halfAcross, halfAcross, halfAcross, -halfAcross});
    }

    /// A band of dressed stone round a pier, `half` high to each side of `y`.
    void band(double alongM, double halfLengthM, double halfAcross, double y, double half)
    {
        const RailFrame frame = railFrameAt(*way_->line, alongM);
        mesh_->box(frame.at(0.0, y), frame.side * halfAcross, frame.up * half,
                   frame.ahead * halfLengthM, kCoping);
    }

private:
    MeshWriter* mesh_;
    const Way*  way_;
    double      datum_;
};

/// The string course and the parapets, all along a viaduct and its abutments.
void addParapets(MeshWriter& mesh, const Way& way, const RailBridge& bridge, bool mouldings)
{
    std::vector<Station> path;
    const double         from = bridge.fromM - kAbutmentM;
    const double         to   = bridge.toM + kAbutmentM;
    const int steps           = static_cast<int>(std::ceil((to - from) / (mouldings ? 4.0 : 12.0)));
    for (int k = 0; k <= steps; ++k)
    {
        const double    along = std::lerp(from, to, static_cast<double>(k) / steps);
        const RailFrame frame = railFrameAt(*way.line, along);
        const double    lift =
            way.line->radiusM - bridge.waterM - std::hypot(frame.position.x, frame.position.y);
        path.push_back({.position = frame.position,
                        .side     = frame.side,
                        .up       = frame.up,
                        .along    = along,
                        .lift     = lift});
    }
    std::vector<Strip> profile;
    for (const double side : {-1.0, 1.0})
    {
        const auto       at = [side](double x, double y) { return Vec2d(side * x, y); };
        const Vec2d      out(side, 0.0);
        const Vec2d      in(-side, 0.0);
        const Vec2d      up(0.0, 1.0);
        const Vec2d      down(0.0, -1.0);
        constexpr double kBandM   = kViaductHalfM + 0.15;
        constexpr double kCapOutM = kViaductHalfM + 0.09;
        constexpr double kCapInM  = kParapetInM - 0.07;
        constexpr double kCapM    = kParapetM + 0.15;
        if (mouldings)
        {
            profile.push_back(flat(at(kViaductHalfM, kStringUnderM), at(kBandM, kStringUnderM),
                                   down, 0.0, 0.15, kCoping));
            profile.push_back(
                flat(at(kBandM, kStringUnderM), at(kBandM, kStringTopM), out, 0.0, 0.24, kCoping));
            profile.push_back(flat(at(kBandM, kStringTopM), at(kViaductHalfM, kStringTopM), up, 0.0,
                                   0.15, kCoping));
            profile.push_back(flat(at(kViaductHalfM, kParapetM), at(kCapOutM, kParapetM), down, 0.0,
                                   0.09, kCoping));
            profile.push_back(
                flat(at(kCapInM, kParapetM), at(kParapetInM, kParapetM), down, 0.0, 0.07, kCoping));
        }
        else
        {
            profile.push_back(flat(at(kViaductHalfM, kStringUnderM), at(kViaductHalfM, kStringTopM),
                                   out, 0.0, 0.24, kCoping));
        }
        profile.push_back(flat(at(kViaductHalfM, kStringTopM), at(kViaductHalfM, kParapetM), out,
                               kStringTopM, kParapetM, kMasonry));
        profile.push_back(
            flat(at(kCapOutM, kParapetM), at(kCapOutM, kCapM), out, 0.0, 0.15, kCoping));
        profile.push_back(flat(at(kCapOutM, kCapM), at(kCapInM, kCapM), up, 0.0, 0.57, kCoping));
        profile.push_back(flat(at(kCapInM, kCapM), at(kCapInM, kParapetM), in, 0.0, 0.15, kCoping));
        profile.push_back(flat(at(kParapetInM, kParapetM), at(kParapetInM, kStonesTopM - 0.3), in,
                               kParapetM, kStonesTopM - 0.3, kMasonry));
    }
    mesh.sweep(path, profile);
}

void addViaduct(MeshWriter& mesh, const Way& way, const RailBridge& bridge, bool mouldings)
{
    Mason        mason(mesh, way, bridge);
    const double pitch    = (bridge.toM - bridge.fromM) / bridge.spans;
    const double radius   = 0.5 * (pitch - kArchPierM);
    const double spring   = -kArchCrownDropM - radius;  // below the rail there
    const double halfPier = 0.5 * kArchPierM;
    for (int k = 0; k <= bridge.spans; ++k)
    {
        const double along = bridge.fromM + (pitch * k);
        if (k == 0 || k == bridge.spans)
        {
            mason.abutment(along, k == 0 ? 1.0 : -1.0, kViaductHalfM, kStringUnderM, halfPier);
        }
        else
        {
            const double foot = way.groundAt(along) - kPierFootM;
            mason.pier(along, halfPier, kViaductHalfM, spring, std::min(foot, spring - 1.0));
            for (const double side : {-1.0, 1.0})
            {
                mason.wall(along - halfPier, along + halfPier, side * kViaductHalfM,
                           Vec2d(spring, spring), kStringUnderM);
            }
            const double water =
                -mason.heightOf(railFrameAt(*way.line, along).position);  // from the rail head
            if (bridge.wet && mouldings && water > way.groundAt(along))
            {
                mason.cutwaters(along, halfPier, kViaductHalfM,
                                std::min(water + 0.45, spring - 0.6), foot);
            }
        }
        if (mouldings)
        {
            mason.band(along, halfPier + 0.09, kViaductHalfM + 0.09, spring - 0.1, 0.1);
        }
        if (k < bridge.spans)
        {
            mason.arch(along + halfPier, along + pitch - halfPier, spring, spring,
                       mouldings ? 20 : 8);
        }
    }
    addParapets(mesh, way, bridge, mouldings);
}

// ---- Girders ------------------------------------------------------------------------------------

constexpr double kTrussOutM    = 2.05;  // from the middle of the track
constexpr double kTrussBottomM = -0.72;
constexpr double kTrussTopM    = 1.05;

/// One span of a girder bridge, in panels.
struct TrussSpan
{
    RailFrame from;
    RailFrame to;
    int       panels = 4;

    [[nodiscard]] Vec3d at(double panel, double x, double y) const
    {
        return glm::mix(from.at(x, y), to.at(x, y), panel / panels);
    }
};

/// The truss at one side of a span: its bottom and top, and the diagonals and posts between them.
void addTruss(MeshWriter& mesh, const TrussSpan& span, double side)
{
    const int panels = span.panels;
    mesh.bar(span.at(0, side, kTrussBottomM), span.at(panels, side, kTrussBottomM), span.from.up,
             Vec2d(0.11, 0.13), kGirder);
    mesh.bar(span.at(0.9, side, kTrussTopM), span.at(panels - 0.9, side, kTrussTopM), span.from.up,
             Vec2d(0.12, 0.11), kGirder);
    for (int p = 0; p < panels; ++p)
    {
        // The diagonals lean toward the middle; the end ones carry the top's ends down.
        const bool   onward = 2 * p < panels;
        const bool   end    = p == 0 || p + 1 == panels;
        const double low    = onward ? p : p + 1.0;
        double       high   = onward ? p + 1.0 : p;
        if (end)
        {
            high = p == 0 ? 0.9 : panels - 0.9;
        }
        mesh.bar(span.at(low, side, kTrussBottomM), span.at(high, side, kTrussTopM), span.from.side,
                 end ? Vec2d(0.11, 0.10) : Vec2d(0.07, 0.05), kGirder);
        if (p > 0)
        {
            mesh.bar(span.at(p, side, kTrussBottomM), span.at(p, side, kTrussTopM), span.from.side,
                     Vec2d(0.06, 0.05), kGirder);
        }
    }
}

/// A pair of trusses with the track between them, on stone abutments (and piers, if it is long).
void addGirder(MeshWriter& mesh, const Way& way, const RailBridge& bridge, bool details)
{
    Mason        mason(mesh, way, bridge);
    const double span = (bridge.toM - bridge.fromM) / bridge.spans;
    for (int k = 0; k <= bridge.spans; ++k)
    {
        const double along = bridge.fromM + (span * k);
        if (k == 0 || k == bridge.spans)
        {
            mason.abutment(along, k == 0 ? 1.0 : -1.0, 2.5, kTrussBottomM - 0.16, 0.5);
        }
        else
        {
            const double foot = way.groundAt(along) - kPierFootM;
            mason.pier(along, 0.7, 2.5, kTrussBottomM - 0.4, foot);
            mason.cutwaters(along, 0.7, 2.5,
                            -mason.heightOf(railFrameAt(*way.line, along).position) + 0.5, foot);
            mason.band(along, 0.85, 2.65, kTrussBottomM - 0.28, 0.13);
        }
    }
    for (int k = 0; k < bridge.spans; ++k)
    {
        const double    a = bridge.fromM + (span * k) + 0.25;
        const double    b = a + span - 0.5;
        const TrussSpan truss{.from   = railFrameAt(*way.line, a),
                              .to     = railFrameAt(*way.line, b),
                              .panels = std::max(4, static_cast<int>(std::round((b - a) / 2.5)))};
        addTruss(mesh, truss, -kTrussOutM);
        addTruss(mesh, truss, kTrussOutM);
        for (int p = 0; p <= truss.panels && details; ++p)
        {
            mesh.bar(truss.at(p, -kTrussOutM, kTrussBottomM + 0.02),
                     truss.at(p, kTrussOutM, kTrussBottomM + 0.02), truss.from.up,
                     Vec2d(0.07, 0.15), kGirder);
        }
        for (const double x : {-0.5, 0.5})
        {
            mesh.bar(truss.at(0, x, -0.42), truss.at(truss.panels, x, -0.42), truss.from.up,
                     Vec2d(0.08, 0.17), kGirder);
        }
    }
}

// ---- The overhead line --------------------------------------------------------------------------

/// Where the masts stand along the line: over a viaduct's piers, and clear of girders. They stand
/// on the right, away from the platforms on the left; opposite a platform on the right.
struct Mast
{
    double alongM = 0.0;
    double side   = -1.0;
    double outM   = kMastOutM;
    bool   bridge = false;
};

std::vector<Mast> placeMasts(const Way& way)
{
    const TramLine&   line = *way.line;
    std::vector<Mast> masts;
    double            along = 5.0;
    while (along < line.lengthM - 12.0)
    {
        Mast mast{.alongM = along};
        if (const RailBridge* bridge = way.bridgeAt(along))
        {
            double into        = along - bridge->fromM;
            into               = into < -1.0 ? into + line.lengthM : into;
            const double pitch = (bridge->toM - bridge->fromM) / bridge->spans;
            const double pier  = std::round(into / pitch) * pitch;
            mast.alongM        = bridge->fromM + pier;
            mast.outM          = kViaductHalfM + 0.32;
            mast.bridge        = true;
            if (bridge->kind == BridgeKind::GIRDER)
            {
                mast.alongM = bridge->toM + 4.0;
                mast.outM   = kMastOutM;
                mast.bridge = false;
            }
        }
        for (const RailPlatform& platform : line.platforms)
        {
            const double away =
                std::abs(std::remainder(mast.alongM - platform.alongM, line.lengthM));
            if (platform.side < 0.0 && away < (0.5 * platform.lengthM) + 6.0)
            {
                mast.side = 1.0;
            }
        }
        if (masts.empty() || mast.alongM > masts.back().alongM + 8.0)
        {
            masts.push_back(mast);
        }
        // Closer together on curves, where the wire has to follow the track in straight pieces.
        const RailFrame here  = railFrameAt(line, along);
        const RailFrame ahead = railFrameAt(line, along + 20.0);
        const double    turn  = std::acos(std::clamp(glm::dot(here.side, ahead.side), -1.0, 1.0));
        along += std::clamp(3.2 / std::max(turn, 1e-3), 24.0, kMastStepM);
    }
    return masts;
}

/// The concrete a mast stands in: its top slopes away to shed the rain, and the mast is held down
/// to it by a plate and four bolts.
void addPlinth(MeshWriter& mesh, const RailFrame& frame, double out)
{
    constexpr double kHalfM  = 0.30;
    constexpr double kTopM   = -0.42;
    constexpr double kSlopeM = 0.055;
    const auto       at      = [&](double x, double y, double z) {
        return frame.at(out + x, y) + (frame.ahead * z);
    };
    mesh.box(at(0.0, kTopM - kSlopeM - 0.33, 0.0), frame.side * kHalfM, frame.up * 0.33,
             frame.ahead * kHalfM, kConcrete);
    constexpr double kPlateM = 0.17;
    const auto       corner  = [&](int k, double half, double y) {
        const double turn = kPi * (0.25 + (0.5 * k));
        return at(half * std::numbers::sqrt2 * std::cos(turn), y,
                  half * std::numbers::sqrt2 * std::sin(turn));
    };
    for (int k = 0; k < 4; ++k)
    {
        const Vec3d a      = corner(k, kHalfM - 0.012, kTopM - kSlopeM);
        const Vec3d b      = corner(k + 1, kHalfM - 0.012, kTopM - kSlopeM);
        const Vec3d c      = corner(k + 1, kPlateM + 0.03, kTopM);
        const Vec3d d      = corner(k, kPlateM + 0.03, kTopM);
        const Vec3d away   = glm::normalize((a + b) * 0.5 - at(0.0, kTopM - kSlopeM, 0.0));
        const Vec3d normal = glm::normalize(frame.up + (away * 0.55));
        mesh.quad({a, b, c, d}, normal,
                  {Vec2d(0.0, 0.0), Vec2d(0.6, 0.0), Vec2d(0.5, 0.12), Vec2d(0.1, 0.12)},
                  kConcrete);
        const double x = (k == 0 || k == 3 ? 1.0 : -1.0) * (kPlateM - 0.04);
        const double z = (k < 2 ? 1.0 : -1.0) * (kPlateM - 0.04);
        mesh.box(at(x, kTopM + 0.034, z), frame.side * 0.017, frame.up * 0.012, frame.ahead * 0.017,
                 kGalvanised);
        mesh.box(at(x, kTopM + 0.050, z), frame.side * 0.009, frame.up * 0.028, frame.ahead * 0.009,
                 kGalvanised);
    }
    mesh.box(at(0.0, kTopM + 0.006, 0.0), frame.side * kPlateM, frame.up * 0.016,
             frame.ahead * kPlateM, kGalvanised);
}

/// A coin somebody has laid on the rail for the trains to flatten, and never found again.
void addCoin(MeshWriter& mesh, const RailFrame& frame, double side)
{
    constexpr int kSides = 18;
    const Vec3d   middle = frame.at(side * ((0.5 * kRailGaugeM) + 0.004), 0.0021);
    const auto    edge   = [&](int k) {
        // Longer the way the wheels went, and not quite evenly.
        const double turn = 2.0 * kPi * k / kSides;
        const double out  = 1.0 + (0.05 * std::sin((3.0 * turn) + 0.7));
        return std::pair(middle + (frame.side * (0.0125 * out * std::cos(turn))) +
                             (frame.ahead * (0.0185 * out * std::sin(turn))) - (frame.up * 0.0012),
                         Vec2d(std::cos(turn), std::sin(turn)));
    };
    for (int k = 0; k < kSides; ++k)
    {
        const auto [a, uvA] = edge(k);
        const auto [b, uvB] = edge(k + 1);
        mesh.triangle({middle, a, b}, frame.up, {Vec2d(0.0), uvA, uvB}, kCoin);
    }
}

void addMast(MeshWriter& mesh, MeshWriter& lines, const Way& way, const Mast& mast, double stagger,
             int number)
{
    const RailFrame frame = railFrameAt(*way.line, mast.alongM);
    const double    out   = mast.side * mast.outM;
    const double    foot  = mast.bridge ? kStringUnderM : -1.4;
    const Vec3d     base  = frame.at(out, foot);
    const Vec3d     top   = frame.at(out, kMastTopM);
    const auto      arm   = [&](double x, double y) { return frame.at(mast.side * x, y); };
    // An H section: two flanges and the web between them.
    for (const double way2 : {-1.0, 1.0})
    {
        mesh.box((base + top) * 0.5 + (frame.side * (way2 * 0.075)), frame.side * 0.007,
                 frame.up * (0.5 * (kMastTopM - foot)), frame.ahead * 0.075, kGalvanised);
    }
    mesh.box((base + top) * 0.5, frame.side * 0.07, frame.up * (0.5 * (kMastTopM - foot)),
             frame.ahead * 0.006, kGalvanised);
    if (mast.bridge)
    {
        mesh.box(frame.at(mast.side * (kViaductHalfM + 0.2), -0.35), frame.side * 0.22,
                 frame.up * 0.12, frame.ahead * 0.14, kGalvanised);
    }
    else
    {
        addPlinth(mesh, frame, out);
    }
    // Its number at the height of the eyes, on a plate to either side: they count along the line.
    for (const double way2 : {-1.0, 1.0})
    {
        const Vec3d  normal = frame.side * way2;
        const Vec3d  right  = glm::cross(-normal, frame.up) * 0.085;
        const Vec3d  middle = frame.at(out + (way2 * 0.0835), 1.12);
        const Vec3d  over   = frame.up * 0.055;
        const double u      = 10.0 * number;
        mesh.quad({middle - right - over, middle + right - over, middle + right + over,
                   middle - right + over},
                  normal, {Vec2d(u, 0.0), Vec2d(u + 9.0, 0.0), Vec2d(u + 9.0, 1.0), Vec2d(u, 1.0)},
                  kNumberPlate);
    }
    if (number % 9 == 4)
    {
        addCoin(mesh, railFrameAt(*way.line, mast.alongM + 0.9), mast.side);
    }
    // The bracket: a tube up to the carrying wire, a stay under it, and the arm that holds the
    // contact wire to one side; an insulator at the root of each.
    const Vec3d carry = arm(0.0, kCarrierM);
    const Vec3d high  = arm(mast.outM - 0.1, kCarrierM + 0.25);
    const Vec3d low   = arm(mast.outM - 0.1, kCarrierM - 0.75);
    const Vec3d knee  = arm(0.95, kCarrierM - 0.12);
    const Vec3d hold  = frame.at(stagger, kContactWireM + 0.05);
    const auto  tube  = [&](const Vec3d& a, const Vec3d& b, double half, std::uint32_t material) {
        mesh.bar(a, b, frame.ahead, Vec2d(half, half), material);
        lines.wire(a, b, half, kGalvanised);
    };
    tube(glm::mix(high, carry, 0.18), carry, 0.022, kGalvanised);
    tube(glm::mix(low, knee, 0.22), knee, 0.022, kGalvanised);
    tube(glm::mix(low, knee, 0.55), arm(0.75, kContactWireM + 0.38), 0.016, kGalvanised);
    tube(arm(0.75, kContactWireM + 0.38), hold, 0.013, kGalvanised);
    mesh.bar(high, glm::mix(high, carry, 0.18), frame.ahead, Vec2d(0.055, 0.055), kInsulator);
    mesh.bar(low, glm::mix(low, knee, 0.22), frame.ahead, Vec2d(0.055, 0.055), kInsulator);
    lines.wire(base, top, 0.075, kGalvanised);
}

void addOverheadLine(std::vector<TrackChunk>& chunks, const Way& way)
{
    const std::vector<Mast> masts     = placeMasts(way);
    constexpr std::size_t   kPerChunk = 3;
    for (std::size_t from = 0; from < masts.size(); from += kPerChunk)
    {
        const std::size_t to     = std::min(from + kPerChunk, masts.size());
        const Vec3d       origin = railFrameAt(*way.line, masts[from].alongM).position;
        const Vec3d       middle =
            railFrameAt(*way.line, 0.5 * (masts[from].alongM + masts[to - 1].alongM)).position;
        MeshWriter solid(origin);
        MeshWriter lines(origin);
        MeshWriter wires(origin);
        for (std::size_t m = from; m < to; ++m)
        {
            const auto staggerOf = [](std::size_t k) {
                return k % 2 == 0 ? kStaggerM : -kStaggerM;
            };
            const Mast&  mast      = masts[m];
            const bool   last      = m + 1 == masts.size();
            const Mast&  next      = masts[last ? 0 : m + 1];
            const double nextAlong = next.alongM + (last ? way.line->lengthM : 0.0);
            addMast(solid, lines, way, mast, staggerOf(m), static_cast<int>(m) + 1);
            // The contact wire runs straight from mast to mast, hung from the carrying wire's sag.
            const RailFrame a     = railFrameAt(*way.line, mast.alongM);
            const RailFrame b     = railFrameAt(*way.line, nextAlong);
            const Vec3d     wireA = a.at(staggerOf(m), kContactWireM);
            const Vec3d     wireB = b.at(staggerOf(last ? 0 : m + 1), kContactWireM);
            const Vec3d     ropeA = a.at(0.0, kCarrierM);
            const Vec3d     ropeB = b.at(0.0, kCarrierM);
            // Over the land's curve a straight wire would sag toward the rails: it is held up.
            const auto rise = [&](double t, const Vec3d& p, double height) {
                const RailFrame here = railFrameAt(*way.line, std::lerp(mast.alongM, nextAlong, t));
                const double    is   = glm::dot(p - here.position, here.up);
                return p + (here.up * (height - is));
            };
            const int pieces   = std::max(4, static_cast<int>((nextAlong - mast.alongM) / 5.5));
            Vec3d     lastWire = wireA;
            Vec3d     lastRope = ropeA;
            for (int k = 1; k <= pieces; ++k)
            {
                const double t    = static_cast<double>(k) / pieces;
                const Vec3d  wire = rise(t, glm::mix(wireA, wireB, t), kContactWireM);
                const Vec3d  rope = rise(t, glm::mix(ropeA, ropeB, t),
                                         kCarrierM - (4.0 * kCarrierSagM * t * (1.0 - t)));
                wires.wire(lastWire, wire, 0.0065, kWire);
                wires.wire(lastRope, rope, 0.0055, kWire);
                if (k < pieces)
                {
                    wires.wire(wire, rope, 0.003, kWire);
                }
                lastWire = wire;
                lastRope = rope;
            }
        }
        close(chunks, solid, origin, middle, 0.0, kCloseM);
        close(chunks, lines, origin, middle, kCloseM, kMiddleM, true);
        close(chunks, wires, origin, middle, 0.0, kWiresM, true);
    }
}

}  // namespace

void addRailwayMeshes(std::vector<TrackChunk>& chunks, const TramLine& line)
{
    if (line.track.size() < 2)
    {
        return;
    }
    // The renderer wants this next, and this is not its thread.
    static_cast<void>(stoneRelief());
    const Way         way(line);
    const std::size_t last = line.track.size() - 1;
    for (std::size_t from = 0; from < last; from += kChunkPoints)
    {
        // The last piece takes in a remainder too short to stand alone.
        const std::size_t to = last - from < kChunkPoints + 8 ? last : from + kChunkPoints;
        addTrack(chunks, way, from, to);
        if (to == last)
        {
            break;
        }
    }
    for (const RailBridge& bridge : line.bridges)
    {
        const Vec3d origin = railFrameAt(line, 0.5 * (bridge.fromM + bridge.toM)).position;
        for (const bool details : {true, false})
        {
            MeshWriter mesh(origin);
            if (bridge.kind == BridgeKind::VIADUCT)
            {
                addViaduct(mesh, way, bridge, details);
            }
            else
            {
                addGirder(mesh, way, bridge, details);
            }
            close(chunks, mesh, origin, origin, details ? 0.0 : kBridgeM,
                  details ? kBridgeM : kEverywhereM);
        }
    }
    addOverheadLine(chunks, way);
    for (const RailPlatform& platform : line.platforms)
    {
        const Vec3d origin = railFrameAt(line, platform.alongM).position;
        MeshWriter  mesh(origin);
        addPlatform(mesh, line, platform);
        close(chunks, mesh, origin, origin, 0.0, kEverywhereM);
    }
}

StaticColliders railwayColliders(const std::vector<TramLine>& lines)
{
    StaticColliders colliders;
    for (const TramLine& line : lines)
    {
        if (!line.drawn || line.track.size() < 2)
        {
            continue;
        }
        const auto slab = [&](double from, double to, double x0, double x1, double y0, double y1) {
            const RailFrame a     = railFrameAt(line, from);
            const RailFrame b     = railFrameAt(line, to);
            const Vec3d     start = a.at(0.5 * (x0 + x1), 0.5 * (y0 + y1));
            const Vec3d     end   = b.at(0.5 * (x0 + x1), 0.5 * (y0 + y1));
            const Vec3d     ahead = glm::normalize(end - start);
            const Vec3d     side  = glm::normalize(glm::cross(a.up + b.up, ahead));
            const Vec3d     up    = glm::cross(ahead, side);
            colliders.boxes.push_back(
                {.centre      = (start + end) * 0.5,
                 .orientation = glm::normalize(glm::quat_cast(Mat3d(side, up, ahead))),
                 .halfExtents = Vec3d(0.5 * (x1 - x0), 0.5 * (y1 - y0),
                                      (0.5 * glm::distance(start, end)) + 0.05)});
        };
        for (const RailBridge& bridge : line.bridges)
        {
            // The deck, and the parapets either side of it.
            const double from  = bridge.fromM - kAbutmentM;
            const double to    = bridge.toM + kAbutmentM;
            const int    steps = static_cast<int>(std::ceil((to - from) / 8.0));
            const double half  = bridge.kind == BridgeKind::VIADUCT ? kViaductHalfM : 2.2;
            for (int k = 0; k < steps; ++k)
            {
                const double a = std::lerp(from, to, static_cast<double>(k) / steps);
                const double b = std::lerp(from, to, static_cast<double>(k + 1) / steps);
                slab(a, b, -half, half, -1.1, kStonesTopM);
                const double wall = bridge.kind == BridgeKind::VIADUCT ? kParapetM + 0.15 : 1.1;
                slab(a, b, half - 0.41, half, kStonesTopM, wall);
                slab(a, b, -half, -half + 0.41, kStonesTopM, wall);
            }
        }
        for (const RailPlatform& platform : line.platforms)
        {
            addPlatformColliders(colliders, line, platform);
        }
    }
    return colliders;
}

}  // namespace StarshipSimulator
