#pragma once

#include <SDL3/SDL_gpu.h>

#include "StarshipSimulator/core/gpu_abi/uniforms.h"
#include "StarshipSimulator/core/math.h"
#include "StarshipSimulator/render/GpuHandle.h"
#include "StarshipSimulator/render/GpuLandscape.h"
#include "StarshipSimulator/render/GpuPeople.h"
#include "StarshipSimulator/render/GpuProps.h"
#include "StarshipSimulator/render/GpuSettlements.h"
#include "StarshipSimulator/render/GpuTransit.h"
#include "StarshipSimulator/render/RenderTargets.h"
#include "StarshipSimulator/render/ShaderLibrary.h"
#include "StarshipSimulator/render/passes/habitat_passes.h"

// The towns: their buildings, bridges and street furniture, and the props lying about.
namespace StarshipSimulator
{

/// Buildings, bridges and street furniture, lit like the land (hill and tree shadows).
class BuildingPass
{
public:
    BuildingPass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats);

    DrawStats draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                   const GpuSettlements& settlements, const GpuLandscape& landscape,
                   const HabitatFrame& view) const;

    /// Draws the buildings within `reach` of the camera into a shadow map.
    void drawShadow(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                    const GpuSettlements& settlements, const Mat4d& lightFromCameraRelative,
                    const Frustum& lightFrustum, const Vec3d& camera, double reach) const;

private:
    GpuGraphicsPipeline pipeline_;
    GpuGraphicsPipeline drawn_;  // for a drawn world's towns (shaders/town.frag)
    GpuGraphicsPipeline shadow_;
};

/// The lamps and lit windows of a drawn world's towns as points of light, which is all that shows
/// of them from across the habitat at night (shaders/town_light.vert). Drawn over everything solid.
class TownLightPass
{
public:
    TownLightPass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats);

    void draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
              const GpuSettlements& settlements, const HabitatFrame& view) const;

private:
    GpuGraphicsPipeline pipeline_;
};

/// The tramway: the track and the trams running on it.
class TransitPass
{
public:
    TransitPass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats);

    DrawStats draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                   const GpuTransit& transit, const GpuLandscape& landscape,
                   const HabitatFrame& view) const;

    void drawShadow(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                    const GpuTransit& transit, const gpu::FrameUniforms& light) const;

    /// The overhead wires, thinner than a pixel most of the way off: blended over the finished
    /// picture, so call it after everything they can be seen against.
    void drawWires(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                   const GpuTransit& transit, const HabitatFrame& view) const;

private:
    GpuGraphicsPipeline pipeline_;
    GpuGraphicsPipeline shadow_;
    GpuGraphicsPipeline wires_;
};

/// The people of the towns and farms, instanced: one mesh, bent into a stride by the shader.
class PeoplePass
{
public:
    PeoplePass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats);

    DrawStats draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, const GpuPeople& people,
                   const GpuLandscape& landscape, const HabitatFrame& view) const;

    /// Draws them into a shadow map; `light` holds the light's view-projection.
    void drawShadow(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                    const GpuPeople& people, const gpu::FrameUniforms& light,
                    const gpu::HabitatUniforms& habitat) const;

private:
    GpuGraphicsPipeline pipeline_;
    GpuGraphicsPipeline shadow_;
};

/// Balls, crates, barrels, bales and cafe furniture, instanced where the physics has them.
class PropPass
{
public:
    PropPass(SDL_GPUDevice* device, const ShaderLibrary& shaders, const SceneFormats& formats);

    DrawStats draw(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, const GpuProps& props,
                   const GpuLandscape& landscape, const HabitatFrame& view) const;

    /// Draws the props into a shadow map; `light` holds the light's view-projection.
    void drawShadow(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass, const GpuProps& props,
                    const gpu::FrameUniforms& light) const;

private:
    GpuGraphicsPipeline pipeline_;
    GpuGraphicsPipeline shadow_;
};

}  // namespace StarshipSimulator
