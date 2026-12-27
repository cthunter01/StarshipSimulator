#include "StarshipSimulator/core/audio/Recordings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <future>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#define STB_VORBIS_HEADER_ONLY
#define STB_VORBIS_NO_STDIO
// NOLINTNEXTLINE(bugprone-suspicious-include): the library is one file, and this is its header
#include <stb_vorbis.c>

#include "StarshipSimulator/core/assets/assets.h"
#include "StarshipSimulator/core/utf8_path.h"

namespace StarshipSimulator::audio
{

namespace
{

constexpr std::array<std::string_view, kBedCount> kBedFiles{
    "breeze.ogg", "leaves.ogg", "stream.ogg", "shore.ogg", "rain.ogg", "crickets.ogg", "town.ogg"};

std::expected<Recording, std::string> loadRecording(const std::filesystem::path& file)
{
    const auto bytes = assets::readFile(file);
    if (!bytes)
    {
        return std::unexpected(bytes.error());
    }
    auto recording = decodeVorbis(*bytes);
    if (!recording)
    {
        return std::unexpected(std::format("{}: {}", utf8String(file), recording.error()));
    }
    return recording;
}

/// The songs in a folder by kind of bird: "robin_1.ogg" and "robin_2.ogg" are both robins.
std::map<std::string, std::vector<std::filesystem::path>> birdFiles(
    const std::filesystem::path& folder)
{
    std::map<std::string, std::vector<std::filesystem::path>> kinds;
    std::error_code                                           error;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error))
    {
        if (entry.path().extension() == ".ogg")
        {
            const std::string name = utf8String(entry.path().stem());
            kinds[name.substr(0, name.find_last_not_of("0123456789") + 1)].push_back(entry.path());
        }
    }
    for (auto& [kind, files] : kinds)
    {
        std::ranges::sort(files);  // a folder has no order of its own
    }
    return kinds;
}

}  // namespace

double Recording::at(double frame, int channel) const
{
    const auto        step  = static_cast<std::size_t>(channels);
    const auto        c     = static_cast<std::size_t>(std::min(channel, channels - 1));
    const auto        i     = static_cast<std::size_t>(frame);
    const std::size_t next  = std::min(i + 1, frames() - 1);
    const double      here  = samples[(i * step) + c];
    const double      there = samples[(next * step) + c];
    return std::lerp(here, there, frame - static_cast<double>(i)) / 32768.0;
}

std::string_view bedFile(Bed bed)
{
    return kBedFiles.at(static_cast<std::size_t>(bed));
}

std::expected<Recording, std::string> decodeVorbis(std::span<const std::byte> bytes)
{
    if (bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        return std::unexpected(std::string("not an Ogg Vorbis file"));
    }
    int       channels = 0;
    int       rate     = 0;
    short*    decoded  = nullptr;
    const int frames =
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): it takes unsigned chars
        stb_vorbis_decode_memory(reinterpret_cast<const unsigned char*>(bytes.data()),
                                 static_cast<int>(bytes.size()), &channels, &rate, &decoded);
    const std::unique_ptr<short, decltype(&std::free)> owner(decoded, &std::free);
    if (frames <= 0 || channels < 1 || rate < 1 || decoded == nullptr)
    {
        return std::unexpected(std::string("not an Ogg Vorbis file"));
    }
    const std::span<const short> all(
        decoded, static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels));
    Recording recording;
    recording.channels   = channels;
    recording.sampleRate = rate;
    recording.samples.assign(all.begin(), all.end());
    return recording;
}

Recordings loadRecordings(const std::filesystem::path& folder)
{
    // Each file on its own thread: together they are minutes of sound.
    using Pending    = std::future<std::expected<Recording, std::string>>;
    const auto start = [](const std::filesystem::path& file) {
        return std::async(std::launch::async, loadRecording, file);
    };
    std::vector<Pending> beds;
    beds.reserve(kBedCount);
    for (const std::string_view file : kBedFiles)
    {
        beds.push_back(start(folder / file));
    }
    std::vector<std::vector<Pending>> birds;
    for (const auto& [kind, files] : birdFiles(folder / "birds"))
    {
        std::vector<Pending>& songs = birds.emplace_back();
        std::ranges::transform(files, std::back_inserter(songs), start);
    }

    Recordings all;
    for (std::size_t i = 0; i < kBedCount; ++i)
    {
        if (auto bed = beds[i].get())
        {
            all.beds.at(i) = std::move(*bed);
        }
        else
        {
            all.problems.push_back(std::move(bed.error()));
        }
    }
    for (std::vector<Pending>& songs : birds)
    {
        std::vector<Recording> kind;
        for (Pending& pending : songs)
        {
            if (auto song = pending.get())
            {
                kind.push_back(std::move(*song));
            }
            else
            {
                all.problems.push_back(std::move(song.error()));
            }
        }
        if (!kind.empty())
        {
            all.birds.push_back(std::move(kind));
        }
    }
    if (birds.empty())
    {
        all.problems.push_back(std::format("no birds in {}", utf8String(folder / "birds")));
    }
    return all;
}

}  // namespace StarshipSimulator::audio
