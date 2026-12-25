#include "gpu_memory.h"

#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_process.h>
#include <SDL3/SDL_stdinc.h>

#include "StarshipSimulator/core/frame_times.h"
#include "StarshipSimulator/core/parse_number.h"

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace StarshipSimulator
{

namespace
{

long long ownProcess()
{
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

/// What a command prints, or nothing when it cannot be run or fails.
std::optional<std::string> outputOf(std::vector<const char*> command)
{
    command.push_back(nullptr);
    SDL_Process* process = SDL_CreateProcess(command.data(), true);
    if (process == nullptr)
    {
        return std::nullopt;
    }
    std::size_t                size = 0;
    int                        code = -1;
    void*                      data = SDL_ReadProcess(process, &size, &code);
    std::optional<std::string> text;
    if (data != nullptr && code == 0)
    {
        text.emplace(static_cast<const char*>(data), size);
    }
    SDL_free(data);
    SDL_DestroyProcess(process);
    return text;
}

/// The parts of "a, b, c", without the spaces round them.
std::vector<std::string_view> fields(std::string_view line)
{
    std::vector<std::string_view> parts;
    while (true)
    {
        const std::size_t comma = line.find(',');
        std::string_view  part  = line.substr(0, comma);
        while (!part.empty() && (part.front() == ' ' || part.front() == '\n'))
        {
            part.remove_prefix(1);
        }
        while (!part.empty() && (part.back() == ' ' || part.back() == '\r'))
        {
            part.remove_suffix(1);
        }
        parts.push_back(part);
        if (comma == std::string_view::npos)
        {
            return parts;
        }
        line.remove_prefix(comma + 1);
    }
}

}  // namespace

GraphicsCardState graphicsCardState(const std::string& deviceName)
{
    GraphicsCardState state;
    if (const auto list = outputOf({"nvidia-smi", "pmon", "-c", "1", "-s", "m"}))
    {
        const double held = graphicsMemoryOf(*list, ownProcess());
        if (held >= 0.0)
        {
            state.ownMb = held;
        }
    }
    const auto cards = outputOf({"nvidia-smi",
                                 "--query-gpu=name,memory.used,memory.total,clocks.gr,power.draw,"
                                 "temperature.gpu",
                                 "--format=csv,noheader,nounits"});
    if (!cards)
    {
        return state;
    }
    // Of several cards of the same name there is no telling which one this is: then it is left out.
    int              alike = 0;
    std::string_view rest  = *cards;
    while (!rest.empty())
    {
        const std::size_t end  = rest.find('\n');
        const auto        card = fields(rest.substr(0, end));
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        if (card.size() < 6 || card[0] != deviceName)
        {
            continue;
        }
        ++alike;
        state.usedMb  = parseDouble(card[1]);
        state.totalMb = parseDouble(card[2]);
        state.running = std::format("{} MHz, {} W, {} C", card[3], card[4], card[5]);
    }
    if (alike > 1)
    {
        state.usedMb.reset();
        state.totalMb.reset();
        state.running.clear();
    }
    return state;
}

}  // namespace StarshipSimulator
