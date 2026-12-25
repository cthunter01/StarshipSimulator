#pragma once

#include <optional>
#include <string>

namespace StarshipSimulator
{

/// What nvidia-smi says about the graphics card this program is on, for the benchmark. SDL_GPU has
/// no way to ask the driver how much memory is in use, so on a machine without nvidia-smi there is
/// nothing to report, rather than a guess.
struct GraphicsCardState
{
    std::optional<double> ownMb;   // held by this program (nvidia-smi pmon)
    std::optional<double> usedMb;  // in use on the card, by everything on it
    std::optional<double> totalMb;
    std::string           running;  // its clock, power and temperature, in words
};

[[nodiscard]] GraphicsCardState graphicsCardState(const std::string& deviceName);

}  // namespace StarshipSimulator
