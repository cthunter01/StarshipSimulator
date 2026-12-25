#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>

// What a list of frame times amounts to, and whether it says anything about the renderer.
namespace StarshipSimulator
{

struct FrameTimes
{
    std::size_t frames    = 0;
    double      averageMs = 0.0;
    double      medianMs  = 0.0;
    double      p95Ms     = 0.0;  // 95 frames in 100 took no longer than this
    double      p99Ms     = 0.0;
    double      worstMs   = 0.0;
};

/// Percentiles by nearest rank: each is the time of a frame that was really drawn.
[[nodiscard]] FrameTimes summarizeFrameTimes(std::span<const double> frameMs);

/// The share of frames (0..1) that lasted a whole number of the display's refreshes, give or take
/// 4 % of one. Anything drawing freely lands there 8 times in 100; a frame rate held to the display
/// by vsync, or by a compositor that paces windows, nearly always.
[[nodiscard]] double shareOnRefresh(std::span<const double> frameMs, double refreshHz);

/// The graphics memory one process holds (MB, as nvidia-smi counts them), from the output of
/// `nvidia-smi pmon -c 1 -s m`; a negative number when it is not in the list.
[[nodiscard]] double graphicsMemoryOf(std::string_view pmon, long long process);

}  // namespace StarshipSimulator
