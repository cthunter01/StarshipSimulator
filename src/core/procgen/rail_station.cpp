#include "StarshipSimulator/core/procgen/rail_station.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/even_steps.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/core/physics/colliders.h"
#include "StarshipSimulator/core/procgen/MeshWriter.h"
#include "StarshipSimulator/core/procgen/railway.h"
#include "StarshipSimulator/core/procgen/transit.h"

namespace StarshipSimulator
{

namespace
{

using namespace transit_material;  // NOLINT(google-build-using-namespace): the names, just here

// The station house: a low chalet along the back of the platform, its roof reaching out over it.
constexpr double kHouseLengthM = 13.0;
constexpr double kHouseDepthM  = 6.0;
constexpr double kWallM        = 3.15;
constexpr double kRoofPitch    = 0.34;  // up for each metre in
constexpr double kEavesM       = 2.35;  // how far the roof reaches over the platform
constexpr double kBackEavesM   = 0.9;
constexpr double kGableEavesM  = 1.0;
constexpr double kPlinthM      = 0.55;

/// The strokes of the capitals on a grid four wide and six high: runs of points as pairs of digits,
/// x then y, parted by bars.
constexpr std::array<std::string_view, 26> kStrokes{
    "002640|1232",                // A
    "00063645443303|3342413000",  // B
    "4536160501103041",           // C
    "00062644422000",             // D
    "46060040|0333",              // E
    "460600|0333",                // F
    "45361605011030414323",       // G
    "0600|4640|0343",             // H
    "2620",                       // I
    "4641301001",                 // J
    "0600|4602|1340",             // K
    "060040",                     // L
    "0006234640",                 // M
    "00064046",                   // N
    "163645413010010516",         // O
    "00063645443303",             // P
    "163645413010010516|2240",    // Q
    "00063645443303|2340",        // R
    "453616050413334241301001",   // S
    "0646|2620",                  // T
    "060110304146",               // U
    "062046",                     // V
    "0610233046",                 // W
    "0046|0640",                  // X
    "062346|2320",                // Y
    "06460040",                   // Z
};

/// How far the pen moves on after a letter, in grid units.
double advanceOf(char letter)
{
    if (letter == 'I')
    {
        return 2.8;
    }
    return letter == ' ' ? 3.0 : 5.5;
}

/// A platform's own frame: `at(a, d, y)` is `a` metres along the track from its middle, `d` in from
/// its edge and `y` above its paving, following the track's curve.
struct Stand
{
    const TramLine*     line;
    const RailPlatform* platform;

    [[nodiscard]] Vec3d at(double a, double d, double y) const
    {
        return railFrameAt(*line, platform->alongM + a)
            .at(platform->side * (kPlatformEdgeM + d), kPlatformRiseM + y);
    }
};

/// What stands on it is square, so it has a straight frame of its own: x along the track, y up, z
/// in from the platform's edge.
struct Plot
{
    Vec3d origin{0.0};
    Vec3d x{1.0, 0.0, 0.0};
    Vec3d y{0.0, 1.0, 0.0};
    Vec3d z{0.0, 0.0, 1.0};

    [[nodiscard]] Vec3d at(double px, double py, double pz) const
    {
        return origin + (x * px) + (y * py) + (z * pz);
    }
};

Plot plotAt(const Stand& stand, double a, double d)
{
    const RailFrame frame = railFrameAt(*stand.line, stand.platform->alongM + a);
    return {.origin = stand.at(a, d, 0.0),
            .x      = frame.ahead,
            .y      = frame.up,
            .z      = frame.side * stand.platform->side};
}

/// A box in a plot, by its middle and half sizes.
void put(MeshWriter& mesh, const Plot& plot, const Vec3d& middle, const Vec3d& half,
         std::uint32_t material)
{
    mesh.box(plot.at(middle.x, middle.y, middle.z), plot.x * half.x, plot.y * half.y,
             plot.z * half.z, material, middle.y);
}

/// An upright rectangle facing -z (the platform) or +z, its uv in metres from its lower left.
void panel(MeshWriter& mesh, const Plot& plot, double x0, double x1, double y0, double y1, double z,
           double facing, std::uint32_t material)
{
    mesh.quad({plot.at(x0, y0, z), plot.at(x1, y0, z), plot.at(x1, y1, z), plot.at(x0, y1, z)},
              plot.z * facing, {Vec2d(x0, y0), Vec2d(x1, y0), Vec2d(x1, y1), Vec2d(x0, y1)},
              material);
}

void addBench(MeshWriter& mesh, const Plot& plot, double x, double z)
{
    for (int k = 0; k < 3; ++k)
    {
        put(mesh, plot, Vec3d(x, 0.45, z - 0.16 + (0.14 * k)), Vec3d(0.85, 0.018, 0.055), kTimber);
    }
    for (int k = 0; k < 2; ++k)
    {
        put(mesh, plot, Vec3d(x, 0.62 + (0.16 * k), z + 0.20 + (0.02 * k)),
            Vec3d(0.85, 0.055, 0.015), kTimber);
    }
    for (const double side : {-0.65, 0.65})
    {
        // Cast iron: two legs, a foot and an arm.
        put(mesh, plot, Vec3d(x + side, 0.21, z - 0.17), Vec3d(0.02, 0.21, 0.018), kPaintedIron);
        put(mesh, plot, Vec3d(x + side, 0.21, z + 0.14), Vec3d(0.02, 0.21, 0.018), kPaintedIron);
        put(mesh, plot, Vec3d(x + side, 0.41, z - 0.02), Vec3d(0.02, 0.015, 0.18), kPaintedIron);
        put(mesh, plot, Vec3d(x + side, 0.63, z - 0.05), Vec3d(0.022, 0.012, 0.18), kPaintedIron);
        put(mesh, plot, Vec3d(x + side, 0.53, z - 0.21), Vec3d(0.018, 0.10, 0.014), kPaintedIron);
        put(mesh, plot, Vec3d(x + side, 0.62, z + 0.23), Vec3d(0.02, 0.22, 0.015), kPaintedIron);
    }
}

void addLamp(MeshWriter& mesh, const Plot& plot)
{
    put(mesh, plot, Vec3d(0.0, 2.0, 0.0), Vec3d(0.045, 2.0, 0.045), kPaintedIron);
    put(mesh, plot, Vec3d(0.0, 0.2, 0.0), Vec3d(0.08, 0.2, 0.08), kPaintedIron);
    put(mesh, plot, Vec3d(0.0, 4.0, -0.45), Vec3d(0.03, 0.03, 0.5), kPaintedIron);
    put(mesh, plot, Vec3d(0.0, 3.96, -0.85), Vec3d(0.11, 0.035, 0.26), kPaintedIron);
    // The light itself, facing down.
    mesh.quad({plot.at(-0.09, 3.92, -1.08), plot.at(0.09, 3.92, -1.08), plot.at(0.09, 3.92, -0.62),
               plot.at(-0.09, 3.92, -0.62)},
              -plot.y, {Vec2d(0.0, 0.0), Vec2d(1.0, 0.0), Vec2d(1.0, 1.0), Vec2d(0.0, 1.0)},
              kLampGlass);
}

/// A name board on two legs, readable from both sides.
void addNameBoard(MeshWriter& mesh, const Plot& plot, const std::string& name)
{
    const double width = std::max(2.4, (0.05 * 5.5 * static_cast<double>(name.size())) + 0.5);
    put(mesh, plot, Vec3d(0.0, 2.25, 0.0), Vec3d(0.5 * width, 0.27, 0.025), kSignBlue);
    for (const double side : {-1.0, 1.0})
    {
        put(mesh, plot, Vec3d(side * ((0.5 * width) - 0.15), 1.2, 0.0), Vec3d(0.035, 1.3, 0.02),
            kPaintedIron);
        addLettering(mesh, name, plot.at(0.0, 2.25, side * 0.03), glm::cross(plot.y, plot.z * side),
                     plot.y, 0.3, kLettering);
    }
}

/// A clock hanging across the platform, with a dial to each way along it.
void addClock(MeshWriter& mesh, const Plot& plot, const Vec3d& middle)
{
    constexpr int    kSides  = 24;
    constexpr double kRadius = 0.36;
    for (const double way : {-1.0, 1.0})
    {
        const auto rim = [&](int k, double radius, double x) {
            const double a = 2.0 * kPi * k / kSides;
            return plot.at(middle.x + (way * x), middle.y + (radius * std::cos(a)),
                           middle.z + (radius * std::sin(a)));
        };
        for (int k = 0; k < kSides; ++k)
        {
            const double a0 = 2.0 * kPi * k / kSides;
            const double a1 = 2.0 * kPi * (k + 1) / kSides;
            // Clockwise as seen by whoever is reading it.
            const double right = glm::dot(glm::cross(plot.y, plot.x * way), plot.z);
            const auto   uv    = [&](double a) { return Vec2d(right * std::sin(a), std::cos(a)); };
            mesh.triangle({plot.at(middle.x + (way * 0.09), middle.y, middle.z),
                           rim(k, kRadius, 0.09), rim(k + 1, kRadius, 0.09)},
                          plot.x * way, {Vec2d(0.0), uv(a0), uv(a1)}, kClockFace);
            mesh.quad({rim(k, kRadius, 0.09), rim(k + 1, kRadius, 0.09), rim(k + 1, kRadius, 0.0),
                       rim(k, kRadius, 0.0)},
                      (plot.y * std::cos(0.5 * (a0 + a1))) + (plot.z * std::sin(0.5 * (a0 + a1))),
                      {Vec2d(0.0), Vec2d(0.0), Vec2d(0.0), Vec2d(0.0)}, kPaintedIron);
        }
    }
    put(mesh, plot, middle + Vec3d(0.0, kRadius + 0.2, 0.0), Vec3d(0.02, 0.2, 0.02), kPaintedIron);
}

/// A window in the front or back wall: a frame, the pane, glazing bars and shutters.
void addWindow(MeshWriter& mesh, const Plot& plot, double x, double z, double facing, bool shutters)
{
    const double out = facing;
    put(mesh, plot, Vec3d(x, 1.65, z), Vec3d(0.62, 0.72, 0.05), kTimber);
    panel(mesh, plot, x - 0.53, x + 0.53, 1.02, 2.28, z + (out * 0.055), facing, kPane);
    put(mesh, plot, Vec3d(x, 1.65, z + (out * 0.06)), Vec3d(0.03, 0.63, 0.015), kLettering);
    put(mesh, plot, Vec3d(x, 1.85, z + (out * 0.06)), Vec3d(0.53, 0.022, 0.015), kLettering);
    put(mesh, plot, Vec3d(x, 0.90, z + (out * 0.08)), Vec3d(0.72, 0.03, 0.10), kCoping);
    if (shutters)
    {
        for (const double side : {-1.0, 1.0})
        {
            put(mesh, plot, Vec3d(x + (side * 0.92), 1.65, z + (out * 0.02)),
                Vec3d(0.27, 0.70, 0.03), kPaintedIron);
        }
    }
}

void addDoor(MeshWriter& mesh, const Plot& plot, double x, double z, double facing)
{
    put(mesh, plot, Vec3d(x, 1.12, z), Vec3d(0.62, 1.12, 0.05), kTimber);
    panel(mesh, plot, x - 0.42, x + 0.42, 1.0, 2.0, z + (facing * 0.055), facing, kPane);
}

void addHouse(MeshWriter& mesh, const Plot& plot, const std::string& name)
{
    constexpr double kHalf  = 0.5 * kHouseLengthM;
    constexpr double kRidge = kWallM + (0.5 * kHouseDepthM * kRoofPitch);
    // Walls: plaster on a stone plinth, boards in the gables.
    // Masonry's uv is its height above the water, which is a long way down from here.
    mesh.box(plot.at(0.0, (0.5 * kPlinthM) - 0.6, 0.5 * kHouseDepthM), plot.x * (kHalf + 0.06),
             plot.y * ((0.5 * kPlinthM) + 0.6), plot.z * ((0.5 * kHouseDepthM) + 0.06), kMasonry,
             5.0);
    panel(mesh, plot, -kHalf, kHalf, kPlinthM, kWallM, 0.0, -1.0, kPlaster);
    panel(mesh, plot, -kHalf, kHalf, kPlinthM, kWallM, kHouseDepthM, 1.0, kPlaster);
    for (const double side : {-1.0, 1.0})
    {
        const auto at = [&](double y, double z) { return plot.at(side * kHalf, y, z); };
        mesh.quad(
            {at(kPlinthM, 0.0), at(kPlinthM, kHouseDepthM), at(2.6, kHouseDepthM), at(2.6, 0.0)},
            plot.x * side,
            {Vec2d(0.0, kPlinthM), Vec2d(kHouseDepthM, kPlinthM), Vec2d(kHouseDepthM, 2.6),
             Vec2d(0.0, 2.6)},
            kPlaster);
        mesh.quad({at(2.6, 0.0), at(2.6, kHouseDepthM), at(kWallM, kHouseDepthM), at(kWallM, 0.0)},
                  plot.x * side,
                  {Vec2d(0.0, 2.6), Vec2d(kHouseDepthM, 2.6), Vec2d(kHouseDepthM, kWallM),
                   Vec2d(0.0, kWallM)},
                  kBoards);
        mesh.triangle(
            {at(kWallM, 0.0), at(kWallM, kHouseDepthM), at(kRidge, 0.5 * kHouseDepthM)},
            plot.x * side,
            {Vec2d(0.0, kWallM), Vec2d(kHouseDepthM, kWallM), Vec2d(0.5 * kHouseDepthM, kRidge)},
            kBoards);
        // Its windows, and the station's name where a train coming in can read it.
        const Plot gable{.origin = plot.at(side * kHalf, 0.0, 0.5 * kHouseDepthM),
                         .x      = plot.z * -side,
                         .y      = plot.y,
                         .z      = plot.x * side};
        addWindow(mesh, gable, -1.4, 0.0, 1.0, true);
        addWindow(mesh, gable, 1.4, 0.0, 1.0, true);
        const double width = std::max(2.2, (0.045 * 5.5 * static_cast<double>(name.size())) + 0.4);
        put(mesh, gable, Vec3d(0.0, 2.95, 0.03), Vec3d(0.5 * width, 0.23, 0.02), kSignBlue);
        addLettering(mesh, name, gable.at(0.0, 2.95, 0.055), glm::cross(gable.y, gable.z), gable.y,
                     0.27, kLettering);
    }
    // The roof: slates above, boards under the eaves, a timber edge.
    const auto roof = [&](double z, double drop) {
        return kWallM + 0.18 - drop +
               (kRoofPitch * ((0.5 * kHouseDepthM) - std::abs(z - (0.5 * kHouseDepthM))));
    };
    constexpr double kOut   = kHalf + kGableEavesM;
    constexpr double kThick = 0.16;
    for (const double way : {-1.0, 1.0})
    {
        const double edge  = way < 0.0 ? -kEavesM : kHouseDepthM + kBackEavesM;
        const double ridge = 0.5 * kHouseDepthM;
        const double run   = std::hypot(1.0, kRoofPitch) * std::abs(edge - ridge);
        const Vec3d  up    = glm::normalize(plot.y + (plot.z * (way * kRoofPitch)));
        mesh.quad({plot.at(-kOut, roof(edge, 0.0), edge), plot.at(kOut, roof(edge, 0.0), edge),
                   plot.at(kOut, roof(ridge, 0.0), ridge), plot.at(-kOut, roof(ridge, 0.0), ridge)},
                  up, {Vec2d(-kOut, 0.0), Vec2d(kOut, 0.0), Vec2d(kOut, run), Vec2d(-kOut, run)},
                  kSlates);
        mesh.quad(
            {plot.at(-kOut, roof(edge, kThick), edge), plot.at(kOut, roof(edge, kThick), edge),
             plot.at(kOut, roof(ridge, kThick), ridge), plot.at(-kOut, roof(ridge, kThick), ridge)},
            -up, {Vec2d(-kOut, 0.0), Vec2d(kOut, 0.0), Vec2d(kOut, run), Vec2d(-kOut, run)},
            kBoards);
        panel(mesh, plot, -kOut, kOut, roof(edge, kThick), roof(edge, 0.0), edge, way, kTimber);
        for (const double side : {-1.0, 1.0})
        {
            mesh.quad({plot.at(side * kOut, roof(edge, kThick), edge),
                       plot.at(side * kOut, roof(ridge, kThick), ridge),
                       plot.at(side * kOut, roof(ridge, 0.0), ridge),
                       plot.at(side * kOut, roof(edge, 0.0), edge)},
                      plot.x * side,
                      {Vec2d(0.0, 0.0), Vec2d(run, 0.0), Vec2d(run, kThick), Vec2d(0.0, kThick)},
                      kTimber);
        }
    }
    // Brackets carry the eaves out over the platform.
    for (int k = 0; k < 5; ++k)
    {
        const double x = -kHalf + 0.5 + (k * (kHouseLengthM - 1.0) / 4.0);
        mesh.bar(plot.at(x, 1.95, 0.02), plot.at(x, roof(-1.7, kThick) - 0.06, -1.7), plot.x,
                 Vec2d(0.06, 0.07), kTimber);
        mesh.bar(plot.at(x, roof(0.0, kThick) - 0.08, 0.0),
                 plot.at(x, roof(-kEavesM + 0.1, kThick) - 0.08, -kEavesM + 0.1), plot.x,
                 Vec2d(0.06, 0.07), kTimber);
    }
    // The front: two doors, windows between them, and benches under the eaves.
    addDoor(mesh, plot, -3.6, 0.0, -1.0);
    addDoor(mesh, plot, 1.2, 0.0, -1.0);
    addWindow(mesh, plot, -5.4, 0.0, -1.0, false);
    addWindow(mesh, plot, -1.7, 0.0, -1.0, false);
    addWindow(mesh, plot, -0.2, 0.0, -1.0, false);
    addWindow(mesh, plot, 3.2, 0.0, -1.0, false);
    addWindow(mesh, plot, 5.2, 0.0, -1.0, false);
    addDoor(mesh, plot, 0.0, kHouseDepthM, 1.0);
    addWindow(mesh, plot, -3.4, kHouseDepthM, 1.0, true);
    addWindow(mesh, plot, 3.4, kHouseDepthM, 1.0, true);
    for (const double x : {-0.95, 4.2})
    {
        addBench(mesh, plot, x, -0.45);
    }
    // A lamp under the eaves at each door, and the chimney.
    for (const double x : {-3.6, 1.2, 5.2})
    {
        put(mesh, plot, Vec3d(x, roof(-1.2, kThick) - 0.08, -1.2), Vec3d(0.35, 0.04, 0.06),
            kLampGlass);
    }
    put(mesh, plot, Vec3d(-2.6, kRidge + 0.35, (0.5 * kHouseDepthM) + 0.9), Vec3d(0.32, 0.75, 0.32),
        kPlaster);
    put(mesh, plot, Vec3d(-2.6, kRidge + 1.15, (0.5 * kHouseDepthM) + 0.9), Vec3d(0.38, 0.05, 0.38),
        kCoping);
    addClock(mesh, plot, Vec3d(3.4, roof(-1.9, kThick) - 0.72, -1.75));
}

/// A wooden shelter for a halt: three walls, a bench and a roof.
void addShelter(MeshWriter& mesh, const Plot& plot)
{
    constexpr double kHalf  = 2.3;
    constexpr double kDeepM = 1.7;
    put(mesh, plot, Vec3d(0.0, 1.15, kDeepM), Vec3d(kHalf, 1.2, 0.04), kBoards);
    for (const double side : {-1.0, 1.0})
    {
        put(mesh, plot, Vec3d(side * kHalf, 1.15, (0.5 * kDeepM) + 0.25),
            Vec3d(0.04, 1.2, (0.5 * kDeepM) - 0.25), kBoards);
        put(mesh, plot, Vec3d(side * kHalf, 1.3, 0.06), Vec3d(0.06, 1.35, 0.06), kTimber);
    }
    const auto   roof  = [](double z) { return 2.72 - (0.16 * z); };
    const double front = -0.55;
    const double back  = kDeepM + 0.3;
    const double out   = kHalf + 0.4;
    const Vec3d  up    = glm::normalize(plot.y + (plot.z * 0.16));
    const auto   sheet = [&](double drop, const Vec3d& normal, std::uint32_t material) {
        mesh.quad(
            {plot.at(-out, roof(front) - drop, front), plot.at(out, roof(front) - drop, front),
             plot.at(out, roof(back) - drop, back), plot.at(-out, roof(back) - drop, back)},
            normal,
            {Vec2d(-out, 0.0), Vec2d(out, 0.0), Vec2d(out, back - front),
             Vec2d(-out, back - front)},
            material);
    };
    sheet(0.0, up, kSlates);
    sheet(0.12, -up, kBoards);
    panel(mesh, plot, -out, out, roof(front) - 0.12, roof(front), front, -1.0, kTimber);
    for (const double side : {-1.0, 1.0})
    {
        mesh.quad({plot.at(side * out, roof(front) - 0.12, front),
                   plot.at(side * out, roof(back) - 0.12, back),
                   plot.at(side * out, roof(back), back), plot.at(side * out, roof(front), front)},
                  plot.x * side,
                  {Vec2d(0.0, 0.0), Vec2d(2.5, 0.0), Vec2d(2.5, 0.12), Vec2d(0.0, 0.12)}, kTimber);
    }
    addBench(mesh, plot, -0.9, kDeepM - 0.4);
    addBench(mesh, plot, 1.0, kDeepM - 0.4);
    put(mesh, plot, Vec3d(0.0, 2.35, 0.9), Vec3d(0.4, 0.03, 0.05), kLampGlass);
}

}  // namespace

double addLettering(MeshWriter& mesh, const std::string& text, const Vec3d& centre,
                    const Vec3d& right, const Vec3d& up, double height, std::uint32_t material)
{
    const double unit  = height / 6.0;
    const double half  = 0.42 * unit;
    double       width = -1.5;
    for (const char c : text)
    {
        width += advanceOf(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    const Vec3d normal = glm::cross(right, up);
    double      pen    = -0.5 * width;
    for (const char c : text)
    {
        const auto letter = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (letter < 'A' || letter > 'Z')
        {
            pen += advanceOf(' ');
            continue;
        }
        const std::string_view strokes = kStrokes.at(static_cast<std::size_t>(letter - 'A'));
        const double           shift   = letter == 'I' ? -1.35 : 0.0;
        for (std::size_t i = 0; i + 3 < strokes.size(); i += strokes[i + 2] == '|' ? 3U : 2U)
        {
            if (strokes[i + 2] == '|')
            {
                continue;
            }
            const auto point = [&](std::size_t at) {
                return Vec2d((strokes[at] - '0') + pen + shift, (strokes[at + 1] - '0') - 3.0) *
                       unit;
            };
            const Vec2d a     = point(i);
            const Vec2d b     = point(i + 2);
            const Vec2d ahead = glm::normalize(b - a) * half;
            const Vec2d side(-ahead.y, ahead.x);
            const auto  on = [&](const Vec2d& p) { return centre + (right * p.x) + (up * p.y); };
            mesh.quad({on(a - ahead - side), on(b + ahead - side), on(b + ahead + side),
                       on(a - ahead + side)},
                      normal, {Vec2d(0.0), Vec2d(1.0, 0.0), Vec2d(1.0), Vec2d(0.0, 1.0)}, material);
        }
        pen += advanceOf(letter);
    }
    return width * unit;
}

void addPlatform(MeshWriter& mesh, const TramLine& line, const RailPlatform& platform)
{
    const Stand  stand{.line = &line, .platform = &platform};
    const double half  = 0.5 * platform.lengthM;
    const int    steps = static_cast<int>(std::ceil(platform.lengthM / 4.0));

    // The slab, following the track.
    std::vector<MeshWriter::Station> path;
    for (int k = 0; k <= steps; ++k)
    {
        const double    a     = std::lerp(-half, half, static_cast<double>(k) / steps);
        const RailFrame frame = railFrameAt(line, platform.alongM + a);
        path.push_back({.position = frame.at(0.0, kPlatformRiseM),
                        .side     = frame.side * platform.side,
                        .up       = frame.up,
                        .along    = a});
    }
    constexpr double                     kFarM = kPlatformEdgeM + kPlatformWidthM;
    const std::vector<MeshWriter::Strip> slab{
        {.a        = Vec2d(kPlatformEdgeM, 0.0),
         .b        = Vec2d(kFarM, 0.0),
         .va       = 0.0,
         .vb       = kPlatformWidthM,
         .material = kPaving},
        {.a        = Vec2d(kPlatformEdgeM, -0.14),
         .b        = Vec2d(kPlatformEdgeM, 0.0),
         .normalA  = Vec2d(-1.0, 0.0),
         .normalB  = Vec2d(-1.0, 0.0),
         .va       = 0.0,
         .vb       = 0.14,
         .material = kCoping},
        {.a        = Vec2d(kPlatformEdgeM + 0.09, -1.3),
         .b        = Vec2d(kPlatformEdgeM + 0.09, -0.14),
         .normalA  = Vec2d(-1.0, 0.0),
         .normalB  = Vec2d(-1.0, 0.0),
         .va       = -1.3,
         .vb       = -0.14,
         .material = kConcrete},
        {.a        = Vec2d(kFarM, -1.3),
         .b        = Vec2d(kFarM, 0.0),
         .normalA  = Vec2d(1.0, 0.0),
         .normalB  = Vec2d(1.0, 0.0),
         .va       = -1.3,
         .vb       = 0.0,
         .material = kConcrete},
    };
    mesh.sweep(path, slab);
    for (const double end : {-1.0, 1.0})
    {
        const Vec3d out = railFrameAt(line, platform.alongM + (end * half)).ahead * end;
        mesh.quad({stand.at(end * half, 0.0, -1.3), stand.at(end * half, kPlatformWidthM, -1.3),
                   stand.at(end * half, kPlatformWidthM, 0.0), stand.at(end * half, 0.0, 0.0)},
                  out,
                  {Vec2d(0.0, -1.3), Vec2d(kPlatformWidthM, -1.3), Vec2d(kPlatformWidthM, 0.0),
                   Vec2d(0.0, 0.0)},
                  kConcrete);
    }

    // Lamps along the back of it, name boards near its ends.
    for (const double a : evenSteps(-half + (0.5 * kPlatformLampM), half, kPlatformLampM))
    {
        if (!platform.building || std::abs(a) > (0.5 * kHouseLengthM) + 1.5)
        {
            addLamp(mesh, plotAt(stand, a, kPlatformWidthM - 0.35));
        }
    }
    for (const double end : {-1.0, 1.0})
    {
        addNameBoard(mesh, plotAt(stand, end * (half - 11.0), kPlatformWidthM - 0.3),
                     platform.name);
        addBench(mesh, plotAt(stand, end * (half - 17.0), kPlatformWidthM - 0.75), 0.0, 0.0);
    }
    if (platform.building)
    {
        // The house stands square behind it, and the ground round it is paved.
        const Plot plot = plotAt(stand, 0.0, kPlatformWidthM + 0.05);
        mesh.quad({plot.at(-11.0, -0.015, -0.2), plot.at(11.0, -0.015, -0.2),
                   plot.at(11.0, -0.015, 8.4), plot.at(-11.0, -0.015, 8.4)},
                  plot.y,
                  {Vec2d(-11.0, 3.4), Vec2d(11.0, 3.4), Vec2d(11.0, 12.0), Vec2d(-11.0, 12.0)},
                  kPaving);
        addHouse(mesh, plot, platform.name);
        return;
    }
    addShelter(mesh, plotAt(stand, 0.0, kPlatformWidthM - 1.55));
    // A fence keeps the cows off.
    const int posts = static_cast<int>(platform.lengthM / 2.4);
    for (int k = 0; k < posts; ++k)
    {
        const double a  = -half + (platform.lengthM * k / posts);
        const double b  = -half + (platform.lengthM * (k + 1) / posts);
        const Plot   at = plotAt(stand, a, kPlatformWidthM + 0.25);
        put(mesh, at, Vec3d(0.0, 0.5, 0.0), Vec3d(0.05, 0.6, 0.05), kTimber);
        for (const double y : {0.45, 0.9})
        {
            mesh.bar(stand.at(a, kPlatformWidthM + 0.25, y), stand.at(b, kPlatformWidthM + 0.25, y),
                     at.y, Vec2d(0.02, 0.045), kTimber);
        }
    }
}

void addPlatformColliders(StaticColliders& colliders, const TramLine& line,
                          const RailPlatform& platform)
{
    const Stand  stand{.line = &line, .platform = &platform};
    const double half  = 0.5 * platform.lengthM;
    const int    steps = static_cast<int>(std::ceil(platform.lengthM / 8.0));
    const auto   solid = [&](const Plot& plot, const Vec3d& middle, const Vec3d& size) {
        // Right-handed whichever side of the track the platform is on.
        const Vec3d z = glm::cross(plot.x, plot.y);
        colliders.boxes.push_back(
            {.centre      = plot.at(middle.x, middle.y, middle.z),
             .orientation = glm::normalize(glm::quat_cast(Mat3d(plot.x, plot.y, z))),
             .halfExtents = size});
    };
    for (int k = 0; k < steps; ++k)
    {
        const double a = std::lerp(-half, half, (k + 0.5) / steps);
        solid(plotAt(stand, a, 0.5 * kPlatformWidthM), Vec3d(0.0, -0.6, 0.0),
              Vec3d((half / steps) + 0.1, 0.6, 0.5 * kPlatformWidthM));
    }
    if (platform.building)
    {
        solid(plotAt(stand, 0.0, kPlatformWidthM + 0.05), Vec3d(0.0, 2.0, 0.5 * kHouseDepthM),
              Vec3d(0.5 * kHouseLengthM, 2.2, 0.5 * kHouseDepthM));
        return;
    }
    solid(plotAt(stand, 0.0, kPlatformWidthM - 1.55), Vec3d(0.0, 1.2, 1.7), Vec3d(2.3, 1.3, 0.06));
}

}  // namespace StarshipSimulator
