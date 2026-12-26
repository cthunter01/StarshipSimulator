#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/audio/Recordings.h"

// The habitat's soundscape: wind over the fields, leaves, streams, lake shores, rain, birds and the
// murmur of a town, mixed from recordings by what is around the listener. Nothing here touches SDL
// or the audio device: it fills a buffer of frames, which makes it testable.
namespace StarshipSimulator::audio
{

/// How much of each sound the listener should be hearing, 0..1, and what colours them.
struct SoundMix
{
    double wind        = 0.0;  // how much wind, from the weather and how exposed you are
    double windSpeedMS = 0.0;  // faster wind sounds brighter
    double leaves      = 0.0;  // trees close by
    double stream      = 0.0;  // running water close by
    double shore       = 0.0;  // the edge of a lake close by
    double rain        = 0.0;
    double town        = 0.0;  // the murmur of a town
    double birds       = 0.0;  // how many birds sing by day, and crickets at night
    double night       = 0.0;  // 1 once the mirrors are shut
    double inside      = 0.0;  // shut in, behind walls and glass: muffles all but your own steps
    double facing      = 0.0;  // which way you look (radians, growing to the left), to place birds
    double windLevel   = 1.0;  // the sliders: wind and leaves,
    double birdLevel   = 1.0;  // birds,
    double master      = 1.0;  // and everything
};

/// A short sound, started by something happening.
enum class Sound : std::uint8_t
{
    FOOTSTEP,  // walking
    RUN,       // running: heavier
    SPLASH,
    THROW,
    THUD,
};

/// The soundscape. Renders interleaved stereo frames at a fixed sample rate. Until it is given its
/// recordings only the short sounds, which it makes itself, are heard. Not thread-safe: the audio
/// device serialises calls.
class Soundscape
{
public:
    explicit Soundscape(int sampleRate = 48000, std::uint64_t seed = 1975);

    /// What to play from. The same recordings can serve several soundscapes.
    void setRecordings(std::shared_ptr<const Recordings> recordings);

    /// What to play from now on. The renderer glides to it over a few tenths of a second, so
    /// walking in and out of a wood does not click.
    void setMix(const SoundMix& mix);

    /// Starts a one-off sound (level scales it, 0..1).
    void play(Sound sound, double level = 1.0);

    /// Fills `samples` with interleaved stereo frames (its size must be even).
    void render(std::span<float> samples);

    [[nodiscard]] int sampleRate() const { return sampleRate_; }

private:
    using Frame = std::array<double, 2>;  // left and right

    struct Noise
    {
        SplitMix64 rng;
        double     next() { return rng.uniform(-1.0, 1.0); }  // white, -1..1
        double     between(double low, double high) { return rng.uniform(low, high); }
    };

    /// A one-pole filter: low-passes, and its complement high-passes.
    struct OnePole
    {
        double value = 0.0;
        double low(double input, double coefficient);
    };

    /// Where a bed's recording is being played. Toward its end it is faded over into itself at
    /// some other place, so that it never comes round the same way twice.
    struct Loop
    {
        double at     = -1.0;  // frames into the recording; below zero until it is first heard
        double next   = 0.0;   // where it goes on from, once that has started
        bool   fading = false;
    };

    /// A bird on its perch: it stays there for a few songs, then another is heard elsewhere.
    struct Singer
    {
        std::size_t      kind      = 0;
        const Recording* song      = nullptr;  // null between songs
        double           at        = 0.0;      // frames into the song
        double           pace      = 1.0;      // no two birds sing at quite the same pitch
        double           rest      = 0.0;      // seconds until the next song
        double           direction = 0.0;      // radians, growing to the left
        double           loudness  = 0.0;      // by how far off it is
        double           dullness  = 0.0;      // a low-pass's coefficient, also by how far off
        double           pan       = 0.0;      // -1 left .. 1 right
        int              songsLeft = 0;
        OnePole          air;
    };

    /// A footstep or other knock being played now.
    struct Oneshot
    {
        double remaining = 0.0;
        double length    = 0.0;
        double level     = 0.0;
        double toneHz    = 0.0;
        double phase     = 0.0;
        double noisiness = 1.0;
    };

    void                 glide(double amount);
    void                 breathe(double dt);
    [[nodiscard]] Frame  bed(Bed which, double level);
    [[nodiscard]] Frame  beds();
    void                 perch(Singer& singer);
    void                 beginSong(Singer& singer);
    void                 sing(Frame& out, double dt);
    [[nodiscard]] double knocks(double dt);
    [[nodiscard]] double coefficient(double cutoffHz) const;

    int      sampleRate_;
    SoundMix target_;
    SoundMix now_;
    Noise    noise_;

    std::shared_ptr<const Recordings> recordings_;
    std::array<Loop, kBedCount>       loops_{};
    std::array<Singer, 8>             singers_{};
    std::array<Oneshot, 8>            oneshots_{};

    double                 gust_       = 1.0;  // how hard it blows at this moment, about 1
    double                 gustTarget_ = 1.0;
    double                 untilGust_  = 0.0;  // seconds until it turns
    std::array<OnePole, 2> windAir_{};
    std::array<OnePole, 2> walls_{};
    OnePole                stepLow_;
};

}  // namespace StarshipSimulator::audio
