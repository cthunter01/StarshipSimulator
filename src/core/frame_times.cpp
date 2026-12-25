#include "StarshipSimulator/core/frame_times.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <span>
#include <string_view>
#include <vector>

#include "StarshipSimulator/core/parse_number.h"

namespace StarshipSimulator
{

FrameTimes summarizeFrameTimes(std::span<const double> frameMs)
{
    if (frameMs.empty())
    {
        return {};
    }
    std::vector<double> sorted(frameMs.begin(), frameMs.end());
    std::ranges::sort(sorted);
    const auto count  = static_cast<double>(sorted.size());
    const auto ranked = [&](double share) {
        const auto rank = static_cast<std::size_t>(std::max(std::ceil(share * count), 1.0));
        return sorted[std::min(rank, sorted.size()) - 1];
    };
    return {.frames    = sorted.size(),
            .averageMs = std::accumulate(sorted.begin(), sorted.end(), 0.0) / count,
            .medianMs  = ranked(0.5),
            .p95Ms     = ranked(0.95),
            .p99Ms     = ranked(0.99),
            .worstMs   = sorted.back()};
}

double shareOnRefresh(std::span<const double> frameMs, double refreshHz)
{
    constexpr double kNear = 0.04;
    if (frameMs.empty() || !(refreshHz > 0.0))
    {
        return 0.0;
    }
    const auto on = std::ranges::count_if(frameMs, [&](double ms) {
        const double refreshes = ms * refreshHz / 1000.0;
        return refreshes > 0.5 && std::abs(refreshes - std::round(refreshes)) <= kNear;
    });
    return static_cast<double>(on) / static_cast<double>(frameMs.size());
}

double graphicsMemoryOf(std::string_view pmon, long long process)
{
    // "    0      29718   C+G      8      0    name": the GPU, the process, its kind, its
    // megabytes.
    double held = -1.0;
    while (!pmon.empty())
    {
        const std::size_t      end  = std::min(pmon.find('\n'), pmon.size());
        const std::string_view line = pmon.substr(0, end);
        pmon.remove_prefix(std::min(end + 1, pmon.size()));
        std::vector<std::string_view> words;
        for (std::size_t at = 0; at < line.size();)
        {
            const std::size_t from = line.find_first_not_of(" \t\r", at);
            if (from == std::string_view::npos)
            {
                break;
            }
            at = std::min(line.find_first_of(" \t\r", from), line.size());
            words.push_back(line.substr(from, at - from));
        }
        if (words.size() < 4 || words[0].front() == '#')
        {
            continue;
        }
        const auto id = parseInt(words[1]);
        const auto mb = parseDouble(words[3]);
        if (id && mb && *id == process)
        {
            held = std::max(held, 0.0) + *mb;
        }
    }
    return held;
}

}  // namespace StarshipSimulator
