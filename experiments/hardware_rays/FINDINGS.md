# Hardware ray tracing: what there is, what stands in the way, and a separate test

**Nothing in the simulator's renderer uses hardware ray tracing.** Its reflections search the drawn
picture first and then maps and shapes of the world; its clouds and hill shadows are ray *marching*. All of
that is ordinary shader code. SDL_GPU 3.4.22 cannot be made to do it
through its public interface. What traces rays here is a separate program in this directory, which shares
the simulator's world but not its renderer.

Looked at on 24 December 2026: SDL 3.4.22, NVIDIA RTX A1000 Laptop GPU, driver 620.85.02, Vulkan 1.4.357.

## What the renderer uses today

| Method | Where |
|---|---|
| Rasterisation | everything drawn, the shadow maps included: every `SDL_BeginGPURenderPass` in `src/render/Renderer.cpp`, `ShadowMap.cpp`, `passes/EyePass.cpp`, `passes/light_passes.cpp` and `passes/CloudPass.cpp` |
| Compute | one pass, which places the ground cover: `src/render/passes/cover_passes.cpp` |
| Screen space | the first search of the lake's reflections, `reflectedInView` in `shaders/water.frag`; ambient occlusion, `shaders/ao.frag` |
| Ray marching, in shaders | clouds and rain, `shaders/clouds.frag`; light in clouds, `cloud_light.frag`; the hills' shade, `hill_shadow.frag` and `terrainShadow` in `include/landscape.glsl`, through the height map; the banks and woods in reflections, `landMet` in `include/surroundings.glsl`, through the height map too; the shade under a crag's ledges, `rockShadow` in `include/rock_surface.glsl`; the hollows between ballast stones, `include/railway.glsl` |
| Worked out by formula | the viaduct and the trains near it in reflections, `viaductMet` in `include/viaduct.glsl`: a line against arches and boxes |
| Maps of the world | whatever else a reflection meets, `surroundings` in `include/surroundings.glsl` |
| Hardware ray tracing | none |

On the running device: with a stand-in loader between SDL and Vulkan (`probe/vulkan_trace.cpp`), the
simulator asks `vkCreateDevice` for Vulkan 1.0, three extensions (`VK_KHR_swapchain`, `VK_KHR_maintenance1`,
`VK_KHR_driver_properties`) and no feature structs at all. None of its 67 built SPIR-V files holds a
`RayQuery` or `RayTracing` capability.

## How far SDL_GPU's own Vulkan options get

`SDL_GPUVulkanOptions` (`SDL_gpu.h:2415`) takes an API version, features and extension names, and looks like
a way in. It is not. Line numbers are SDL 3.4.22's `src/gpu/vulkan/SDL_gpu_vulkan.c` unless a header is named.

1. **The ray tracing features are dropped, silently.** The extension names are passed on (12544), but of the
   feature structs only those of a switch are read, and it ends in `default: break` (11815, 11863). SDL then
   chains its own four (12563-12607). `accelerationStructure` and `rayQuery` can never be turned on.
2. **No binding for an acceleration structure.** Descriptor layouts are made from *counts* in the pipeline's
   create-info (`SDL_gpu.h:1970`), of samplers, storage textures, storage buffers and uniform buffers
   (3892-3934). There is no count for this type, and no call to bind one.
3. **No buffers to build one from.** The six usage flags (`SDL_gpu.h:988`) map to nothing with a device
   address or acceleration structure usage (4225-4271), memory is allocated without the device address flag
   (1823-1841), and SDL may move a buffer when it defragments.
4. **No handles to do it oneself.** The device's properties are names and driver versions (`SDL_gpu.h:2592`).
   There is no `VkDevice`, `VkQueue`, `VkCommandBuffer` or `VkBuffer` to be had, so no way to record a build.

`hardware_rays_sdl_probe` tries it. SDL creates the device with the three ray extensions, the trace shows a
feature chain of only `Features2`, `Vulkan11`, `Vulkan12` and `Vulkan13`, and creating a compute pipeline with
a ray query in it breaks two rules, says the validation layer: `VUID-VkShaderModuleCreateInfo-pCode-08740`
(the rayQuery feature is not on) and `VUID-VkComputePipelineCreateInfo-layout-07990` (the binding is a storage
buffer, not an acceleration structure). The driver returned a pipeline all the same: that is luck, not support.

**So the blocker is points 1, 2 and 4 together**, and each needs a change inside SDL. The other way in is to
interpose the loader and catch SDL's private handles, as the trace does to print them. A renderer built on that
would depend on SDL's unpublished synchronisation and break with any update; it was not done. SDL's own FAQ
says ray tracing is not a "near future" item (`SDL_gpu.h:179`). The main renderer was left alone.

## The separate test

`hardware_rays_test` is native Vulkan 1.3 without SDL or a window. It generates Kalpana One with the
simulator's own core library and draws the lake below the viaduct twice from the same view, at the same moment:

- **off**: the mirrored ray is marched through the drawn picture, as `water.frag` does it;
- **on**: a compute shader asks an acceleration structure with `rayQueryEXT`, and shades what it hit.

Only water is in the frame. The train, the viaduct and the church stand above its upper edge, so *off* has
nothing to find and shows sky and hillside; *on* mirrors them, and the train moves. In a wide view, with the
train itself in the picture, the two are much alike, and rays add only what the viaduct hides: the houses
behind it, mirrored in its arches where *off* has sky.

- Real geometry, 844,639 triangles: the graded ground (fine near the river, coarse round the rest of the
  ring), track and viaduct, houses, and cars from `buildDrivingCar` and `buildCoach` where `tramsAt` puts them.
  Kalpana's own trains are two driving cars; `--cars 3` puts a coach between them, and passes the same checks.
- One bottom-level structure to a mesh, built once; one top level of 10 instances, adjusted every frame.
- It asks the device for each feature before it turns it on, and leaves with code 3 where one is missing.

### Building and running it

    cmake --preset clang-release -DSTARSHIPSIMULATOR_BUILD_HARDWARE_RAYS=ON
    cmake --build --preset clang-release --target hardware_rays_test hardware_rays_sdl_probe
    cd build/clang-release/bin/hardware_rays
    ./hardware_rays_test --scenario ../../../../data/presets/kalpana_one.toml --rays 4 --out pictures
    ./hardware_rays_test --scenario ../../../../data/presets/kalpana_one.toml --check --validation
    ./hardware_rays_test --scenario ../../../../data/presets/kalpana_one.toml --measure
    SDL_VULKAN_LIBRARY=$PWD/libhardware_rays_trace.so ./hardware_rays_sdl_probe shaders/ray_query_probe.comp.spv

The option is off by default, and the simulator links none of this.

### Are the hits right?

- **Against the rasteriser, a known view**: a ray query through every pixel gives the distance the
  rasteriser drew, for all 2,073,600 pixels of the lake view. In a wide view with train, viaduct and village,
  1,655,739 of 1,655,762; the other 23 lie on outlines.
- **Against the processor**: 3000 of the lake's mirrored rays, each tested against every triangle in turn. Hit
  or miss agrees for all, and so does the distance of all 1707 hits, the furthest out by 0.17 mm. Four name
  another triangle at that same distance.
- **A fault on purpose** (`--stale`, which leaves the trains 0.15 s behind in the structure) fails the second
  check: 227 of 1655 hits are at the wrong distance.
- The validation layer, synchronisation validation included, has no complaints.

### What it costs

GPU timestamps at 1920x1080, 300 frames of each kind after 120 to warm up, trains moving, nothing else
drawing. *Lake view*: every pixel is water. *Wide view*: train, viaduct and village above, water below
(`--view -4,-44,1.7,62,0,60`).

| ms | lake view: median | 95th | wide view: median | 95th |
|---|---|---|---|---|
| building every mesh's structure, once (200 builds) | 11.35 | 11.67 | 11.34 | 11.68 |
| top level, adjusted for a frame | 0.026 | 0.026 | 0.026 | 0.027 |
| top level, built afresh for a frame | 0.069 | 0.073 | 0.073 | 0.075 |
| shadow map and scene, rasterised | 3.08 | 3.14 | 3.97 | 4.04 |
| the lake, **off**, 1 sample to a pixel | 2.81 | 2.87 | 2.36 | 2.40 |
| the lake, **on**, 1 ray to a pixel | 4.50 | 4.60 | 2.49 | 2.52 |
| the lake, marched first, rays where that fails | 4.74 | 4.89 | 3.02 | 3.06 |
| whole frame, off | 6.09 | 6.21 | 6.53 | 6.62 |
| whole frame, on | 7.75 | 7.91 | 6.65 | 6.76 |
| the lake, off, 4 samples to a pixel | 8.22 | 8.32 | | |
| the lake, on, 4 rays to a pixel | 17.74 | 18.32 | | |

The lake's pass includes the water itself and the shading of what the rays hit. The structures take 59 MB.

- Moving the train costs next to nothing. The rays are what is paid for: 1.6 times marching the picture where
  the lake fills it, about the same in the wide view.
- One ray to a pixel is speckled where the waves are smaller than a pixel. Four are smooth, and cost more than
  the whole of a frame at sixty a second.
- Marching first, to save rays, saves none in either view.
- The kinds of frame take turns. Timed one after another they could not be compared: the laptop holds its GPU
  to 35 W and moves its clock between about 1.2 and 1.67 GHz, which once made rays look cheaper than marching.

### What it does not show

- The off side is the method `water.frag` had when this was measured, in this program's own shaders, not the
  simulator's picture. Materials, waves and lake bed are simpler here than the simulator's.
- **The simulator's own water has since caught up with some of it.** When the train and the viaduct are out of
  the picture it now finds them by formula, and the banks in the height map, with no rays. So the *off* side is
  not the best that can be done without them. What the simulator still lacks beside *on* is houses, masts and
  wires out of the picture, and what the viaduct hides.
- Trees, reeds, people, wires and clouds are not in the acceleration structure, so they are not mirrored.
  Plants cut out by a texture would need any-hit work, and would cost more than these figures.
- The times are for this scene and this GPU, and say nothing of a frame of the simulator with rays in it.
- Only NVIDIA on Linux was tried.
