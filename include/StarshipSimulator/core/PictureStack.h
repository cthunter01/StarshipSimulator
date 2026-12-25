#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace StarshipSimulator
{

/// Several exposures of the same still scene laid over each other, as astronomers do: each looks
/// through a slightly different part of every pixel, and their average has the fine detail (twigs,
/// wires, glints) that a single one can only show as steps and sparkle. They are averaged as light,
/// not as the numbers in the file, so bright edges keep their weight.
class PictureStack
{
public:
    /// Lays one exposure on the stack: 4 bytes a pixel, the first three sRGB, the last ignored.
    /// One of another size starts a new stack.
    void add(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height);
    void clear();

    [[nodiscard]] int           count() const { return count_; }
    [[nodiscard]] std::uint32_t width() const { return width_; }
    [[nodiscard]] std::uint32_t height() const { return height_; }

    /// The picture so far, in the same layout and opaque. A single exposure comes back exactly as
    /// it was.
    [[nodiscard]] std::vector<std::uint8_t> average() const;
    /// The average made a little crisper, as a camera does with its own: many exposures leave each
    /// pixel sharing some light with its neighbours, and this takes that back. A single exposure
    /// has nothing to take back.
    [[nodiscard]] std::vector<std::uint8_t> developed() const;

private:
    std::vector<float> light_;  // three to a pixel: the sum of every exposure's
    std::uint32_t      width_  = 0;
    std::uint32_t      height_ = 0;
    int                count_  = 0;
};

}  // namespace StarshipSimulator
