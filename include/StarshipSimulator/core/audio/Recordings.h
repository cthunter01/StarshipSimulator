#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The recordings the soundscape is mixed from: wind, water, rain and birds from real places (see
// data/CREDITS.md), as Ogg Vorbis files. Decoded whole, so the audio thread only ever copies.
namespace StarshipSimulator::audio
{

/// A decoded recording: 16-bit samples, interleaved if it is in stereo.
struct Recording
{
    std::vector<std::int16_t> samples;
    int                       channels   = 1;
    int                       sampleRate = 48000;

    [[nodiscard]] std::size_t frames() const
    {
        return samples.size() / static_cast<std::size_t>(channels);
    }
    [[nodiscard]] double seconds() const { return static_cast<double>(frames()) / sampleRate; }
    /// The sound at a moment between two samples, -1..1. `frame` must be inside the recording.
    [[nodiscard]] double at(double frame, int channel) const;
};

/// The sounds that lie under everything, played round and round.
enum class Bed : std::uint8_t
{
    BREEZE,
    LEAVES,
    STREAM,
    SHORE,  // a lake lapping at its edge
    RAIN,
    CRICKETS,
    TOWN,  // people talking in the street, too far off to follow
};
inline constexpr std::size_t kBedCount = 7;

/// The file a bed is in, without its folder.
[[nodiscard]] std::string_view bedFile(Bed bed);

/// Every recording there is. A bed that could not be read is empty, and is not heard.
struct Recordings
{
    std::array<Recording, kBedCount>    beds;
    std::vector<std::vector<Recording>> birds;  // each kind's songs
    std::vector<std::string>            problems;

    [[nodiscard]] const Recording& bed(Bed which) const
    {
        return beds.at(static_cast<std::size_t>(which));
    }
};

/// Decodes an Ogg Vorbis file.
[[nodiscard]] std::expected<Recording, std::string> decodeVorbis(std::span<const std::byte> bytes);

/// Reads the beds in `folder` and the songs in its "birds" folder, where the files of one kind of
/// bird differ only in the number at the end of their names.
[[nodiscard]] Recordings loadRecordings(const std::filesystem::path& folder);

}  // namespace StarshipSimulator::audio
