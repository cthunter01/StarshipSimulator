#include "StarshipSimulator/core/audio/Soundscape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <numbers>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include "StarshipSimulator/core/audio/Recordings.h"

namespace
{

using StarshipSimulator::audio::Bed;
using StarshipSimulator::audio::decodeVorbis;
using StarshipSimulator::audio::kBedCount;
using StarshipSimulator::audio::loadRecordings;
using StarshipSimulator::audio::Recording;
using StarshipSimulator::audio::Recordings;
using StarshipSimulator::audio::Sound;
using StarshipSimulator::audio::SoundMix;
using StarshipSimulator::audio::Soundscape;

constexpr int         kRate   = 48000;
constexpr std::size_t kSecond = std::size_t{2} * kRate;  // of samples, left and right

/// Renders `seconds` of sound and returns it (interleaved stereo).
std::vector<float> listen(Soundscape& soundscape, double seconds)
{
    std::vector<float> samples(static_cast<std::size_t>(seconds * kRate) * 2);
    // In device-sized chunks, as SDL asks for them.
    for (std::size_t at = 0; at < samples.size(); at += 1024)
    {
        const std::size_t count = std::min<std::size_t>(1024, samples.size() - at);
        soundscape.render(std::span(samples).subspan(at, count));
    }
    return samples;
}

double rms(const std::vector<float>& samples, std::size_t from = 0)
{
    double sum = 0.0;
    for (std::size_t i = from; i < samples.size(); ++i)
    {
        sum += static_cast<double>(samples[i]) * static_cast<double>(samples[i]);
    }
    return std::sqrt(sum / static_cast<double>(samples.size() - from));
}

double peak(const std::vector<float>& samples)
{
    float most = 0.0F;
    for (const float s : samples)
    {
        most = std::max(most, std::abs(s));
    }
    return static_cast<double>(most);
}

/// The recordings that come with the program, read once.
const std::shared_ptr<const Recordings>& recordings()
{
    static const auto kAll = std::make_shared<const Recordings>(
        loadRecordings(std::filesystem::path(STARSHIPSIMULATOR_DATA_DIR) / "sounds"));
    return kAll;
}

/// A soundscape with its recordings, playing `mix`.
Soundscape playing(const SoundMix& mix, std::uint64_t seed = 7)
{
    Soundscape soundscape(kRate, seed);
    soundscape.setRecordings(recordings());
    soundscape.setMix(mix);
    return soundscape;
}

/// How loud a mix is once it has faded in.
double levelOf(const SoundMix& mix, double seconds = 3.0)
{
    Soundscape               soundscape = playing(mix);
    const std::vector<float> samples    = listen(soundscape, seconds);
    return rms(samples, samples.size() / 2);
}

double decibels(double ratio)
{
    return 20.0 * std::log10(ratio);
}

/// What is left of a sound above a pitch: the hiss of it.
std::vector<float> above(const std::vector<float>& samples, double hz)
{
    const double          keep = std::exp(-2.0 * std::numbers::pi * hz / kRate);
    std::vector<float>    out(samples.size());
    std::array<double, 4> low{};  // twice over, for each ear
    for (std::size_t i = 0; i < samples.size(); ++i)
    {
        auto left = static_cast<double>(samples[i]);
        for (std::size_t pass = 0; pass < 2; ++pass)
        {
            double& state = low.at((2 * pass) + (i % 2));
            state         = std::lerp(left, state, keep);
            left -= state;
        }
        out[i] = static_cast<float>(left);
    }
    return out;
}

/// The loudness of one ear.
double ear(const std::vector<float>& samples, std::size_t which)
{
    double sum = 0.0;
    for (std::size_t i = which; i < samples.size(); i += 2)
    {
        sum += static_cast<double>(samples[i]) * static_cast<double>(samples[i]);
    }
    return std::sqrt(2.0 * sum / static_cast<double>(samples.size()));
}

/// The start of a habitat's day by a lake or a stream, with a light wind.
constexpr SoundMix kFairDay{
    .wind = 0.17, .windSpeedMS = 2.0, .leaves = 0.3, .stream = 0.7, .shore = 0.3, .birds = 0.6};

// ---- The recordings ----

TEST(Recordings, AllOfThemCanBeRead)
{
    const Recordings& all = *recordings();
    EXPECT_TRUE(all.problems.empty()) << all.problems.front();
    for (std::size_t i = 0; i < kBedCount; ++i)
    {
        const Recording& bed = all.beds.at(i);
        EXPECT_EQ(bed.channels, 2) << bedFile(static_cast<Bed>(i));
        EXPECT_GT(bed.seconds(), 30.0) << bedFile(static_cast<Bed>(i));
    }
    EXPECT_GE(all.birds.size(), 8U);
    for (const std::vector<Recording>& kind : all.birds)
    {
        EXPECT_GE(kind.size(), 2U);  // a bird does not sing the same thing over and over
        for (const Recording& song : kind)
        {
            EXPECT_EQ(song.channels, 1);
            EXPECT_GT(song.seconds(), 0.8);
            EXPECT_LT(song.seconds(), 6.0);
        }
    }
}

TEST(Recordings, WhatIsMissingIsSaidAndNotHeard)
{
    const auto none = std::make_shared<const Recordings>(loadRecordings("/nowhere/that/there/is"));
    EXPECT_EQ(none->problems.size(), kBedCount + 1);
    Soundscape soundscape(kRate, 1);
    soundscape.setRecordings(none);
    soundscape.setMix(kFairDay);
    EXPECT_LT(peak(listen(soundscape, 1.0)), 1e-6);
}

TEST(Recordings, NonsenseIsRefused)
{
    const std::vector<std::byte> nonsense(4096, std::byte{0x5A});
    EXPECT_FALSE(decodeVorbis(nonsense).has_value());
    EXPECT_FALSE(decodeVorbis({}).has_value());
}

// ---- The mix ----

TEST(Soundscape, IsSilentWithNothingToPlay)
{
    Soundscape quiet = playing(SoundMix{});
    EXPECT_LT(peak(listen(quiet, 0.5)), 1e-6);

    Soundscape without(kRate, 1);  // before its recordings have been read
    without.setMix(kFairDay);
    EXPECT_LT(peak(listen(without, 0.5)), 1e-6);
}

TEST(Soundscape, EachBedIsAudibleAndNoneIsLoud)
{
    const std::array<SoundMix, 7> beds{{{.wind = 1.0, .windSpeedMS = 12.0},
                                        {.leaves = 1.0},
                                        {.stream = 1.0},
                                        {.shore = 1.0},
                                        {.rain = 1.0},
                                        {.town = 1.0},
                                        {.birds = 1.0, .night = 1.0}}};
    for (const SoundMix& bed : beds)
    {
        const double level = levelOf(bed);
        EXPECT_GT(level, 0.002);
        EXPECT_LT(level, 0.12);
    }
    // Everything at once stays well under full scale.
    Soundscape               all     = playing({.wind        = 1.0,
                                                .windSpeedMS = 15.0,
                                                .leaves      = 1.0,
                                                .stream      = 1.0,
                                                .shore       = 1.0,
                                                .rain        = 1.0,
                                                .town        = 1.0,
                                                .birds       = 1.0});
    const std::vector<float> samples = listen(all, 4.0);
    EXPECT_TRUE(std::ranges::all_of(samples, [](float s) { return std::isfinite(s); }));
    EXPECT_LT(rms(samples), 0.2);
    EXPECT_LT(peak(samples), 0.95);
}

TEST(Soundscape, TheWindDoesNotHiss)
{
    // Even a gale, and the rush of flying fast, is a low sound: what there is of it over 3 kHz is
    // a small part of the whole.
    for (const double speed : {2.0, 12.0, 25.0})
    {
        Soundscape               wind = playing({.wind = 0.8, .windSpeedMS = speed});
        const std::vector<float> all  = listen(wind, 6.0);
        EXPECT_LT(decibels(rms(above(all, 3000.0)) / rms(all)), -18.0) << speed << " m/s";
    }
}

TEST(Soundscape, BirdsStandClearOfTheWindAndTheWater)
{
    const auto loudestTenths = [](SoundMix mix) {
        Soundscape               soundscape = playing(mix);
        const std::vector<float> samples    = above(listen(soundscape, 20.0), 1000.0);
        std::vector<double>      levels;
        constexpr std::size_t    kTenth = kSecond / 10;
        for (std::size_t at = kSecond; at + kTenth <= samples.size(); at += kTenth)
        {
            levels.push_back(rms(
                std::vector<float>(samples.begin() + static_cast<std::ptrdiff_t>(at),
                                   samples.begin() + static_cast<std::ptrdiff_t>(at + kTenth))));
        }
        std::ranges::sort(levels);
        return levels[levels.size() * 9 / 10];
    };
    SoundMix without  = kFairDay;
    without.birdLevel = 0.0;
    SoundMix alone    = kFairDay;
    alone.wind = alone.leaves = alone.stream = alone.shore = 0.0;
    EXPECT_GT(decibels(loudestTenths(alone) / loudestTenths(without)), 8.0);
}

TEST(Soundscape, ABedGoesOnPastItsEndWithoutAGap)
{
    // Longer than any recording is, in tenths of a second: none much quieter than the usual, and
    // no jump from one sample to the next.
    Soundscape               leaves  = playing({.leaves = 1.0});
    const std::vector<float> samples = listen(leaves, 75.0);
    const double             usual   = rms(samples, kSecond);
    constexpr std::size_t    kTenth  = kSecond / 10;
    float                    jump    = 0.0F;
    for (std::size_t at = 2 * kSecond; at + kTenth <= samples.size(); at += kTenth)
    {
        const std::vector<float> tenth(samples.begin() + static_cast<std::ptrdiff_t>(at),
                                       samples.begin() + static_cast<std::ptrdiff_t>(at + kTenth));
        ASSERT_GT(rms(tenth), 0.35 * usual) << static_cast<double>(at) / (2.0 * kRate) << " s in";
        for (std::size_t i = 2; i < tenth.size(); ++i)
        {
            jump = std::max(jump, std::abs(tenth[i] - tenth[i - 2]));
        }
    }
    EXPECT_LT(static_cast<double>(jump), 3.0 * usual);
}

TEST(Soundscape, GlidesToANewMixWithoutAJump)
{
    Soundscape               soundscape = playing({.stream = 1.0}, 3);
    const std::vector<float> samples    = listen(soundscape, 2.0);
    // The first milliseconds are much quieter than a moment later: it fades in.
    const std::vector<float> start(samples.begin(), samples.begin() + 960);  // 10 ms
    const std::vector<float> later(samples.end() - 9600, samples.end());     // the last 100 ms
    EXPECT_LT(rms(start), 0.25 * rms(later));
}

TEST(Soundscape, IsTheSameEveryTimeFromOneSeed)
{
    const auto from = [](std::uint64_t seed) {
        Soundscape soundscape = playing(kFairDay, seed);
        return listen(soundscape, 1.0);
    };
    EXPECT_EQ(from(11), from(11));
    EXPECT_NE(from(11), from(12));
}

TEST(Soundscape, BirdsSingByDayAndCricketsAtNight)
{
    const auto song = [](double birds, double night) {
        Soundscape soundscape = playing({.birds = birds, .night = night}, 5);
        return listen(soundscape, 8.0);
    };
    EXPECT_GT(peak(song(1.0, 0.0)), 0.05);
    EXPECT_LT(peak(song(0.0, 0.0)), 1e-6);
    // Songs come and go; crickets keep on.
    const auto quietestSecond = [](const std::vector<float>& samples) {
        double least = 1.0;
        for (std::size_t at = kSecond; at + (kSecond / 4) <= samples.size(); at += kSecond / 4)
        {
            least = std::min(
                least, rms(std::vector<float>(
                           samples.begin() + static_cast<std::ptrdiff_t>(at),
                           samples.begin() + static_cast<std::ptrdiff_t>(at + (kSecond / 4)))));
        }
        return least;
    };
    EXPECT_GT(quietestSecond(song(1.0, 1.0)), 0.001);
    EXPECT_LT(quietestSecond(song(0.2, 0.0)), 0.001);
}

TEST(Soundscape, TurningRoundChangesTheEarABirdIsIn)
{
    // The same birds from the same seed, faced one way and then the other.
    const auto balance = [](double facing) {
        Soundscape               birds = playing({.birds = 0.15, .facing = facing}, 21);
        const std::vector<float> song  = listen(birds, 12.0);
        return decibels(ear(song, 1) / ear(song, 0));
    };
    const double there = balance(0.4);
    const double back  = balance(0.4 + std::numbers::pi);
    EXPECT_GT(std::abs(there), 1.0);
    EXPECT_NEAR(there, -back, 0.5);
}

TEST(Soundscape, WallsKeepMostOfItOut)
{
    SoundMix     mix     = kFairDay;
    const double outside = levelOf(mix);
    mix.inside           = 1.0;
    EXPECT_LT(decibels(levelOf(mix) / outside), -5.0);
}

TEST(Soundscape, AFootstepIsShortAndSharp)
{
    Soundscape steps(kRate, 9);
    steps.setMix(SoundMix{});
    steps.play(Sound::FOOTSTEP);
    const std::vector<float> samples = listen(steps, 0.3);
    const std::vector<float> knock(samples.begin(), samples.begin() + 4800);  // the first 50 ms
    const std::vector<float> after(samples.begin() + 19200, samples.end());   // after 200 ms
    EXPECT_GT(peak(knock), 0.02);
    EXPECT_LT(peak(after), 1e-6);  // gone
}

TEST(Soundscape, TheSlidersScaleWhatTheySay)
{
    const auto with = [](double master, double wind, double birds) {
        return levelOf({.wind        = 0.6,
                        .windSpeedMS = 3.0,
                        .windLevel   = wind,
                        .birdLevel   = birds,
                        .master      = master});
    };
    const double full = with(1.0, 1.0, 1.0);
    EXPECT_NEAR(with(0.5, 1.0, 1.0) / full, 0.5, 0.05);
    EXPECT_NEAR(with(1.0, 0.5, 1.0) / full, 0.5, 0.05);
    EXPECT_NEAR(with(1.0, 1.0, 0.5) / full, 1.0, 0.01);  // the wind is not a bird
    EXPECT_LT(with(0.0, 1.0, 1.0), 0.01 * full);
}

}  // namespace
