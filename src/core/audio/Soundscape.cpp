#include "StarshipSimulator/core/audio/Soundscape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <tuple>
#include <utility>

#include "StarshipSimulator/core/SplitMix64.h"
#include "StarshipSimulator/core/audio/Recordings.h"
#include "StarshipSimulator/core/math.h"

namespace StarshipSimulator::audio
{

namespace
{

constexpr double kGlideSeconds = 0.25;  // how quickly the mix follows the listener
constexpr double kFadeSeconds  = 4.0;   // how long a bed takes to go over into itself

double glideTowards(double from, double to, double amount)
{
    return from + ((to - from) * amount);
}

double fromDecibels(double decibels)
{
    return std::pow(10.0, decibels / 20.0);
}

// The levels, in decibels. Every bed's file has been brought to -26 dB (A-weighted, as the ear
// hears it) and every bird's to -20, so these say how loud each is at its fullest, compared with
// the others. The birds are to stand well clear of the wind and the water: those are a background.
constexpr double kBreezeDb  = -1.0;
constexpr double kLeafDb    = -7.0;
constexpr double kStreamDb  = -10.0;
constexpr double kShoreDb   = -9.0;
constexpr double kRainDb    = -2.0;
constexpr double kCricketDb = -15.0;
constexpr double kTownDb    = -11.0;
constexpr double kSongDb    = -1.0;  // of a bird as near as they come

constexpr double kStepGain = 0.3;

// Birds: how near and how far they perch (m).
constexpr double kNearestM  = 12.0;
constexpr double kFarthestM = 70.0;

}  // namespace

double Soundscape::OnePole::low(double input, double coefficient)
{
    value += coefficient * (input - value);
    return value;
}

Soundscape::Soundscape(int sampleRate, std::uint64_t seed)
  : sampleRate_(std::max(8000, sampleRate)), noise_{SplitMix64(hashSeed(seed, 0xA0D10))}
{
}

void Soundscape::setRecordings(std::shared_ptr<const Recordings> recordings)
{
    recordings_ = std::move(recordings);
    loops_      = {};
    singers_    = {};
    if (recordings_ == nullptr || recordings_->birds.empty())
    {
        return;
    }
    for (Singer& singer : singers_)
    {
        perch(singer);
        singer.rest = noise_.between(0.3, 5.0);
    }
}

void Soundscape::setMix(const SoundMix& mix)
{
    target_ = mix;
}

void Soundscape::play(Sound sound, double level)
{
    const auto free =
        std::ranges::find_if(oneshots_, [](const Oneshot& o) { return o.remaining <= 0.0; });
    if (free == oneshots_.end())
    {
        return;
    }
    Oneshot shot;
    shot.level = std::clamp(level, 0.0, 1.0);
    switch (sound)
    {
        case Sound::FOOTSTEP:
            shot.length    = 0.07;
            shot.toneHz    = 85.0 + (20.0 * noise_.next());
            shot.noisiness = 0.8;
            shot.level *= 0.6;
            break;
        case Sound::RUN:
            shot.length    = 0.09;
            shot.toneHz    = 75.0 + (15.0 * noise_.next());
            shot.noisiness = 0.9;
            break;
        case Sound::SPLASH:
            shot.length    = 0.45;
            shot.toneHz    = 0.0;
            shot.noisiness = 1.0;
            break;
        case Sound::THROW:
            shot.length    = 0.18;
            shot.toneHz    = 0.0;
            shot.noisiness = 1.0;
            shot.level *= 0.35;
            break;
        case Sound::THUD:
            shot.length    = 0.12;
            shot.toneHz    = 60.0;
            shot.noisiness = 0.4;
            break;
    }
    shot.remaining = shot.length;
    *free          = shot;
}

double Soundscape::coefficient(double cutoffHz) const
{
    return 1.0 - std::exp(-2.0 * kPi * cutoffHz / sampleRate_);
}

void Soundscape::glide(double amount)
{
    now_.wind        = glideTowards(now_.wind, target_.wind, amount);
    now_.windSpeedMS = glideTowards(now_.windSpeedMS, target_.windSpeedMS, amount);
    now_.leaves      = glideTowards(now_.leaves, target_.leaves, amount);
    now_.stream      = glideTowards(now_.stream, target_.stream, amount);
    now_.shore       = glideTowards(now_.shore, target_.shore, amount);
    now_.rain        = glideTowards(now_.rain, target_.rain, amount);
    now_.town        = glideTowards(now_.town, target_.town, amount);
    now_.birds       = glideTowards(now_.birds, target_.birds, amount);
    now_.night       = glideTowards(now_.night, target_.night, amount);
    now_.inside      = glideTowards(now_.inside, target_.inside, amount);
    now_.windLevel   = glideTowards(now_.windLevel, target_.windLevel, amount);
    now_.birdLevel   = glideTowards(now_.birdLevel, target_.birdLevel, amount);
    now_.master      = glideTowards(now_.master, target_.master, amount);
}

void Soundscape::breathe(double dt)
{
    // The wind rises and falls every few seconds, never by the clock.
    constexpr double kTurnSeconds = 2.0;
    untilGust_ -= dt;
    if (untilGust_ <= 0.0)
    {
        untilGust_  = noise_.between(3.0, 8.0);
        gustTarget_ = noise_.between(0.65, 1.25);
    }
    gust_ = glideTowards(gust_, gustTarget_, dt / kTurnSeconds);
}

Soundscape::Frame Soundscape::bed(Bed which, double level)
{
    constexpr double kUnheard  = 1e-5;
    const Recording& recording = recordings_->bed(which);
    if (level < kUnheard || recording.samples.empty())
    {
        return {};
    }
    const auto   length = static_cast<double>(recording.frames());
    const double step   = static_cast<double>(recording.sampleRate) / sampleRate_;
    const double fade   = std::min(kFadeSeconds * recording.sampleRate, 0.25 * length);
    const double turn   = length - fade - 1.0;  // where it starts to go over
    Loop&        loop   = loops_.at(static_cast<std::size_t>(which));
    if (loop.at < 0.0)
    {
        loop.at = noise_.between(0.0, turn);
    }
    if (loop.at >= turn && !loop.fading)
    {
        loop.fading = true;
        loop.next   = noise_.between(0.0, 0.4 * length);
    }

    Frame out{recording.at(loop.at, 0), recording.at(loop.at, 1)};
    if (loop.fading)
    {
        // Two stretches of the same sound have nothing in common, so their powers add up to one.
        const double t = std::clamp((loop.at - turn) / fade, 0.0, 1.0);
        for (std::size_t c = 0; c < 2; ++c)
        {
            out.at(c) = (out.at(c) * std::sqrt(1.0 - t)) +
                        (recording.at(loop.next, static_cast<int>(c)) * std::sqrt(t));
        }
        loop.next += step;
    }
    loop.at += step;
    if (loop.at >= length - 1.0)
    {
        loop = {.at = loop.next};
    }
    return {out[0] * level, out[1] * level};
}

Soundscape::Frame Soundscape::beds()
{
    Frame      sum{};
    const auto add = [&sum](const Frame& frame) {
        sum[0] += frame[0];
        sum[1] += frame[1];
    };
    const double blow = gust_ * now_.windLevel;
    // Wind: a stronger one is not only louder but brighter.
    const double air    = coefficient(700.0 + (220.0 * std::clamp(now_.windSpeedMS, 0.0, 20.0)));
    const Frame  breeze = bed(Bed::BREEZE, fromDecibels(kBreezeDb) * now_.wind * blow);
    add({windAir_[0].low(breeze[0], air), windAir_[1].low(breeze[1], air)});
    add(bed(Bed::LEAVES, fromDecibels(kLeafDb) * now_.leaves * blow));
    add(bed(Bed::STREAM, fromDecibels(kStreamDb) * now_.stream));
    add(bed(Bed::SHORE, fromDecibels(kShoreDb) * now_.shore));
    add(bed(Bed::RAIN, fromDecibels(kRainDb) * now_.rain));
    add(bed(Bed::CRICKETS, fromDecibels(kCricketDb) * now_.birds * now_.night * now_.birdLevel));
    add(bed(Bed::TOWN, fromDecibels(kTownDb) * now_.town * (1.0 - (0.7 * now_.night))));
    return sum;
}

void Soundscape::perch(Singer& singer)
{
    const auto kinds = static_cast<double>(recordings_->birds.size());
    singer.kind      = std::min(static_cast<std::size_t>(noise_.between(0.0, kinds)),
                                recordings_->birds.size() - 1);
    singer.songsLeft = static_cast<int>(noise_.between(3.0, 8.0));
    singer.direction = noise_.between(-kPi, kPi);
    singer.pace      = noise_.between(0.96, 1.03);
    // As many near as far on a scale of loudness; the far ones are duller too, for the leaves and
    // the air between.
    const double away   = noise_.between(0.0, 1.0);
    const double metres = kNearestM * std::pow(kFarthestM / kNearestM, away);
    singer.loudness     = kNearestM / metres;
    singer.dullness     = coefficient(glm::mix(14000.0, 4500.0, away));
}

void Soundscape::beginSong(Singer& singer)
{
    if (singer.songsLeft <= 0)
    {
        perch(singer);
    }
    --singer.songsLeft;
    const auto& songs = recordings_->birds[singer.kind];
    const auto  pick =
        static_cast<std::size_t>(noise_.between(0.0, 1.0) * static_cast<double>(songs.size()));
    singer.song = &songs[std::min(pick, songs.size() - 1)];
    singer.at   = 0.0;
    singer.rest = noise_.between(1.5, 6.5);
    singer.pan  = std::sin(target_.facing - singer.direction);
}

void Soundscape::sing(Frame& out, double dt)
{
    if (recordings_->birds.empty())
    {
        return;
    }
    // More of them where there are more; a song that has begun is sung to its end.
    const double day  = 1.0 - now_.night;
    const double many = now_.birds * day * static_cast<double>(singers_.size());
    const double level =
        fromDecibels(kSongDb) * now_.birdLevel * std::min(1.0, now_.birds * day * 5.0);
    for (std::size_t i = 0; i < singers_.size(); ++i)
    {
        Singer& singer = singers_.at(i);
        if (singer.song == nullptr)
        {
            if (static_cast<double>(i) + 0.2 < many)
            {
                singer.rest -= dt;
                if (singer.rest <= 0.0)
                {
                    beginSong(singer);
                }
            }
            continue;
        }
        const double heard = singer.air.low(singer.song->at(singer.at, 0), singer.dullness) *
                             singer.loudness * level;
        // Turning the head moves it round, but never wholly into one ear.
        constexpr double kWidest = 0.8;
        const double     pan     = kWidest * singer.pan;
        out[0] += heard * std::sqrt(0.5 * (1.0 - pan));
        out[1] += heard * std::sqrt(0.5 * (1.0 + pan));
        singer.at += singer.pace * singer.song->sampleRate / sampleRate_;
        if (singer.at >= static_cast<double>(singer.song->frames() - 1))
        {
            singer.song = nullptr;
        }
    }
}

double Soundscape::knocks(double dt)
{
    // Footsteps and knocks: a thump and a scuff, dying away fast.
    double sum = 0.0;
    for (Oneshot& shot : oneshots_)
    {
        if (shot.remaining <= 0.0)
        {
            continue;
        }
        const double age      = shot.length - shot.remaining;
        const double envelope = std::exp(-age / (0.22 * shot.length));
        shot.phase            = std::fmod(shot.phase + (shot.toneHz * dt), 1.0);
        const double tone     = std::sin(2.0 * kPi * shot.phase);
        const double grit =
            stepLow_.low(noise_.next(), coefficient(shot.toneHz > 0.0 ? 1800.0 : 4200.0));
        sum += ((grit * 3.0 * shot.noisiness) + (tone * (1.0 - shot.noisiness))) * envelope *
               shot.level * kStepGain;
        shot.remaining -= dt;
    }
    return sum;
}

void Soundscape::render(std::span<float> samples)
{
    const double          dt     = 1.0 / sampleRate_;
    const double          amount = 1.0 - std::exp(-dt / kGlideSeconds);
    std::array<double, 8> pans{};
    static_assert(std::tuple_size_v<decltype(pans)> == std::tuple_size_v<decltype(singers_)>);
    std::ranges::transform(singers_, pans.begin(), [this](const Singer& singer) {
        return std::sin(target_.facing - singer.direction);
    });
    for (std::size_t i = 0; i + 1 < samples.size(); i += 2)
    {
        glide(amount);
        breathe(dt);

        Frame out{};
        if (recordings_ != nullptr)
        {
            for (std::size_t k = 0; k < singers_.size(); ++k)
            {
                singers_.at(k).pan = glideTowards(singers_.at(k).pan, pans.at(k), amount * 5.0);
            }
            out = beds();
            sing(out, dt);
        }
        // Walls and glass keep out most of it, and the high notes above all.
        const double open = coefficient(20000.0 * std::pow(0.03, now_.inside));
        for (std::size_t c = 0; c < 2; ++c)
        {
            const double within = walls_.at(c).low(out.at(c), open) * (1.0 - (0.5 * now_.inside));
            out.at(c)           = now_.inside > 0.001 ? within : out.at(c);
        }

        const double knock = knocks(dt);
        for (std::size_t c = 0; c < 2; ++c)
        {
            // The volume slider, and a gentle limiter.
            samples[i + c] = static_cast<float>(std::tanh((out.at(c) + knock) * now_.master));
        }
    }
}

}  // namespace StarshipSimulator::audio
