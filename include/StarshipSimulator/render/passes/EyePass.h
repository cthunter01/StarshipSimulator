#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/ShaderLibrary.h"

namespace StarshipSimulator
{

/// How the eye adapts to what is in view.
struct EyeSettings
{
    float exposure  = 1.0F;  // what the scene is multiplied by before the eye has its say
    float strength  = 0.0F;  // how much of a difference in brightness it makes up: 0 = none of it
    float stopsDown = 1.0F;  // it closes at most this far
    float stopsUp   = 1.0F;  // and opens at most this far
    float frameSeconds = 0.0F;  // since the last frame
};

/// Measures how bright the finished scene is and works out the exposure from it, moving there over
/// about a second (shaders/meter.frag, shaders/adapt.frag).
class EyePass
{
public:
    static constexpr std::uint32_t kGrid   = 64;  // the meter's pixels each way
    static constexpr std::uint32_t kLevels = 7;   // down to one

    EyePass(SDL_GPUDevice* device, const ShaderLibrary& shaders);

    /// Outside any render pass, once the scene is finished. `cut`: the view has jumped, so the eye
    /// is there already.
    void adapt(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* scene, const EyeSettings& settings,
               bool cut);

    /// One pixel: stops to add to the exposure.
    [[nodiscard]] SDL_GPUTexture* stops() const { return stops_.at(current_).get(); }

private:
    GpuGraphicsPipeline       meterPipeline_;
    GpuGraphicsPipeline       adaptPipeline_;
    GpuSampler                linear_;
    GpuTexture                meter_;
    std::array<GpuTexture, 2> stops_;  // the last frame's and this one's, turn about
    std::size_t               current_ = 0;
    bool                      started_ = false;
};

}  // namespace StarshipSimulator
