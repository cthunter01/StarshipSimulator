#pragma once

#include <cstdint>
#include <vector>

#include "StarshipSimulator/core/procgen/mesh.h"
#include "StarshipSimulator/core/quality_level.h"

// What a drawn railway's track is made of, for someone crouching beside it: the crushed stone as a
// relief that repeats, loose stones lying on it, and the sleepers with what holds the rails down.
// Each mesh is one sleeper's worth of track, in the track's own frame: +x to the left, y up from
// the rail head, +z the way the trains go, with the sleeper at the origin. They are drawn once for
// every sleeper near the eye (TrackSpot), instead of being part of the track's own mesh.
namespace StarshipSimulator
{

inline constexpr double kSleeperStepM = 0.65;
inline constexpr double kSleeperTopM  = -0.155;  // from the rail head
inline constexpr double kStonesTopM   = -0.182;  // the highest stones between the sleepers
inline constexpr double kBedHalfM     = 1.30;    // where its shoulder begins ...
inline constexpr double kBedToeM      = 2.02;    // ... and where that meets the level ground
inline constexpr int    kRailSleepers = 28;      // to a length of rail: every so many, a joint
/// Sleepers, rail joints and the stones' relief all begin again together every so many sleepers, so
/// a stretch of track may count its metres from any whole number of these (TrackChunk::repeats).
inline constexpr int    kRepeatSleepers = 224;
inline constexpr double kTrackRepeatM   = kRepeatSleepers * kSleeperStepM;

/// The stones' relief: a square that repeats, seen from above. Each pixel is four bytes: how far
/// the stone there leans along x and y (128 is not at all), its height and a number of its own.
struct StoneRelief
{
    std::uint32_t             size = 0;
    std::vector<std::uint8_t> pixels;
};
inline constexpr double kStoneTileM   = 1.6;    // across
inline constexpr double kStoneReliefM = 0.050;  // from the lowest to the highest

/// How far from the eye the small things of the track are drawn (m). What sinks out of sight before
/// it is left out is told its reach with each instance (transit.vert), so nothing pops.
struct TrackReach
{
    double sleeperShapeM = 45.0;  // a sleeper's true shape
    double fasteningsM   = 24.0;  // what holds the rails down on it
    double looseStonesM  = 15.0;  // on the bed and beside it
    double trueBogiesM   = 75.0;  // a train's, with their springs, brakes and hoses
};
[[nodiscard]] TrackReach trackReach(QualityLevel level);

/// Heaps angular stones into it, the uppermost showing. The same on every machine.
[[nodiscard]] StoneRelief makeStoneRelief(std::uint32_t size = 1024);
/// The same, made once and kept: the first call takes a tenth of a second or so.
[[nodiscard]] const StoneRelief& stoneRelief();

/// Loose stones on the bed between one sleeper and the next; `variant` picks another scatter.
inline constexpr int  kStoneVariants = 3;
[[nodiscard]] CpuMesh buildCribStones(int variant);
/// Loose stones on the bed's shoulders, and those that have rolled off them onto the ground.
[[nodiscard]] CpuMesh buildShoulderStones(int variant);
/// A concrete sleeper: its true shape, or a plain block for farther off.
[[nodiscard]] CpuMesh buildSleeper(bool trueShape);
/// The plates, clips and screws that hold both rails down on it.
[[nodiscard]] CpuMesh buildFastenings();
/// The bolted plates that join two lengths of rail, halfway to the next sleeper.
[[nodiscard]] CpuMesh buildRailJoint();

}  // namespace StarshipSimulator
