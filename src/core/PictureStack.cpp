#include "StarshipSimulator/core/PictureStack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace StarshipSimulator
{

namespace
{

constexpr std::size_t kChannels      = 3;  // of light
constexpr std::size_t kBytesPerPixel = 4;

float toLight(int byte)
{
    const double value = byte / 255.0;
    return static_cast<float>(value <= 0.04045 ? value / 12.92
                                               : std::pow((value + 0.055) / 1.055, 2.4));
}

const std::array<float, 256>& lightOfByte()
{
    static const std::array<float, 256> kLight = [] {
        std::array<float, 256> table{};
        for (std::size_t i = 0; i < table.size(); ++i)
        {
            table.at(i) = toLight(static_cast<int>(i));
        }
        return table;
    }();
    return kLight;
}

/// The byte whose light is nearest (as the eye sees it) to each step of light.
constexpr std::size_t kSteps = 1U << 16U;

const std::vector<std::uint8_t>& byteOfLight()
{
    static const std::vector<std::uint8_t> kBytes = [] {
        std::vector<std::uint8_t> table(kSteps);
        for (std::size_t i = 0; i < kSteps; ++i)
        {
            const double light = static_cast<double>(i) / static_cast<double>(kSteps - 1);
            const double value =
                light <= 0.0031308 ? 12.92 * light : (1.055 * std::pow(light, 1.0 / 2.4)) - 0.055;
            table[i] = static_cast<std::uint8_t>(std::lround(value * 255.0));
        }
        return table;
    }();
    return kBytes;
}

}  // namespace

void PictureStack::add(std::span<const std::uint8_t> pixels, std::uint32_t width,
                       std::uint32_t height)
{
    const std::size_t count = static_cast<std::size_t>(width) * height;
    if (pixels.size() < count * kBytesPerPixel)
    {
        throw std::invalid_argument("PictureStack::add: fewer pixels than the picture's size");
    }
    if (width != width_ || height != height_ || count_ == 0)
    {
        light_.assign(count * kChannels, 0.0F);
        width_  = width;
        height_ = height;
        count_  = 0;
    }
    const std::array<float, 256>& light = lightOfByte();
    for (std::size_t i = 0; i < count; ++i)
    {
        for (std::size_t c = 0; c < kChannels; ++c)
        {
            light_[(i * kChannels) + c] += light[pixels[(i * kBytesPerPixel) + c]];
        }
    }
    ++count_;
}

void PictureStack::clear()
{
    *this = PictureStack();
}

std::vector<std::uint8_t> PictureStack::average() const
{
    const std::size_t                count = static_cast<std::size_t>(width_) * height_;
    const std::vector<std::uint8_t>& bytes = byteOfLight();
    const float scale = static_cast<float>(kSteps - 1) / static_cast<float>(std::max(count_, 1));
    std::vector<std::uint8_t> pixels(count * kBytesPerPixel, 255);
    for (std::size_t i = 0; i < count; ++i)
    {
        for (std::size_t c = 0; c < kChannels; ++c)
        {
            const float step = std::clamp((light_[(i * kChannels) + c] * scale) + 0.5F, 0.0F,
                                          static_cast<float>(kSteps - 1));
            pixels[(i * kBytesPerPixel) + c] = bytes[static_cast<std::size_t>(step)];
        }
    }
    return pixels;
}

std::vector<std::uint8_t> PictureStack::developed() const
{
    constexpr int kCrispness = 70;  // hundredths of the difference from the four pixels around

    const std::vector<std::uint8_t> plain = average();
    if (count_ < 2 || width_ < 3 || height_ < 3)
    {
        return plain;
    }
    std::vector<std::uint8_t> crisp = plain;
    const std::size_t         row   = static_cast<std::size_t>(width_) * kBytesPerPixel;
    for (std::size_t y = 1; y + 1 < height_; ++y)
    {
        for (std::size_t x = 1; x + 1 < width_; ++x)
        {
            const std::size_t pixel = (y * row) + (x * kBytesPerPixel);
            for (std::size_t i = pixel; i < pixel + kChannels; ++i)
            {
                const int around = plain[i - kBytesPerPixel] + plain[i + kBytesPerPixel] +
                                   plain[i - row] + plain[i + row];
                const int apart  = (4 * plain[i]) - around;  // four times the difference
                const int value  = plain[i] + ((kCrispness * apart) / 400);
                crisp[i]         = static_cast<std::uint8_t>(std::clamp(value, 0, 255));
            }
        }
    }
    return crisp;
}

}  // namespace StarshipSimulator
