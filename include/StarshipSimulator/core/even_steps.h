#pragma once

#include <algorithm>
#include <cmath>
#include <ranges>

namespace StarshipSimulator
{

/// The numbers from `from` up to but not including `to`, `step` apart. Counted out rather than
/// added up, so the last of them is as good as the first.
[[nodiscard]] inline auto evenSteps(double from, double to, double step)
{
    const int count = std::max(0, static_cast<int>(std::ceil((to - from) / step)));
    return std::views::iota(0, count) |
           std::views::transform([from, step](int i) { return from + (i * step); });
}

}  // namespace StarshipSimulator
