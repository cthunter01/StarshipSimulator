#include "StarshipSimulator/core/PictureStack.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

namespace
{

using StarshipSimulator::PictureStack;

/// A picture of 256 grey pixels in a row, from black to white.
std::vector<std::uint8_t> ramp()
{
    std::vector<std::uint8_t> pixels;
    for (int i = 0; i < 256; ++i)
    {
        pixels.insert(pixels.end(), 3, static_cast<std::uint8_t>(i));
        pixels.push_back(255);
    }
    return pixels;
}

TEST(PictureStack, OneExposureComesBackUnchanged)
{
    PictureStack stack;
    stack.add(ramp(), 256, 1);
    EXPECT_EQ(stack.average(), ramp());
    // However many of the same: laying them over each other changes nothing.
    for (int i = 0; i < 15; ++i)
    {
        stack.add(ramp(), 256, 1);
    }
    EXPECT_EQ(stack.count(), 16);
    EXPECT_EQ(stack.average(), ramp());
}

TEST(PictureStack, AveragesLightNotNumbers)
{
    PictureStack stack;
    stack.add(std::vector<std::uint8_t>{0, 0, 0, 255}, 1, 1);
    stack.add(std::vector<std::uint8_t>{255, 255, 255, 255}, 1, 1);
    // Half the light of white is 188 in sRGB, not 128.
    EXPECT_EQ(stack.average(), (std::vector<std::uint8_t>{188, 188, 188, 255}));
}

TEST(PictureStack, DevelopingBringsBackEdgesAndLeavesFlatPartsAlone)
{
    // Five by three: a grey field with one lighter column down the middle.
    std::vector<std::uint8_t> pixels(std::size_t{5} * 3 * 4, 100);
    for (std::size_t y = 0; y < 3; ++y)
    {
        for (std::size_t c = 0; c < 3; ++c)
        {
            pixels[(((y * 5) + 2) * 4) + c] = 120;
        }
    }
    PictureStack stack;
    stack.add(pixels, 5, 3);
    EXPECT_EQ(stack.developed(), stack.average());  // one exposure stays as it was
    stack.add(pixels, 5, 3);
    const std::vector<std::uint8_t> picture = stack.developed();
    const auto                      middle  = [&](std::size_t x) { return picture[((5 + x) * 4)]; };
    EXPECT_GT(middle(2), 120);
    EXPECT_LT(middle(1), 100);
    EXPECT_EQ(picture[0], 100);  // the rim is left alone
    EXPECT_EQ(picture[3], 255);  // and it is opaque
}

TEST(PictureStack, AnotherSizeStartsAgain)
{
    PictureStack stack;
    stack.add(ramp(), 256, 1);
    stack.add(std::vector<std::uint8_t>(8, 90), 2, 1);
    EXPECT_EQ(stack.count(), 1);
    EXPECT_EQ(stack.width(), 2U);
    EXPECT_EQ(stack.average().at(0), 90);
    stack.clear();
    EXPECT_EQ(stack.count(), 0);
    EXPECT_TRUE(stack.average().empty());
    EXPECT_THROW(stack.add(std::vector<std::uint8_t>(3), 1, 1), std::invalid_argument);
}

}  // namespace
