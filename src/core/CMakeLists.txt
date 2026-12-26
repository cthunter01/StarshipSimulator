# The simulation core: math, camera, clocks, controllers, procedural meshes and GPU ABI helpers.
# It must not depend on SDL, ImGui or the renderer (enforced by the 'layering' test).
add_library(StarshipSimulator_core STATIC
    almanac.cpp
    app_options.cpp
    assets/assets.cpp
    audio/Recordings.cpp
    audio/Soundscape.cpp
    astro/astro_time.cpp
    astro/ephemeris.cpp
    astro/sky_objects.cpp
    astro/star_catalog.cpp
    benchmark_route.cpp
    camera.cpp
    frame_times.cpp
    journey.cpp
    lens.cpp
    PictureStack.cpp
    Frustum.cpp
    parse_number.cpp
    quality_level.cpp
    SimClock.cpp
    tour.cpp
    utf8_path.cpp
    gpu_abi/color_grade.cpp
    gpu_abi/ground_atlas.cpp
    gpu_abi/metal_shader.cpp
    gpu_abi/shadow_cascades.cpp
    gpu_abi/spirv_reflect.cpp
    gpu_abi/uniforms.cpp
    gpu_abi/viaduct_image.cpp
    habitat/cloud_deck.cpp
    habitat/day_schedule.cpp
    habitat/Enclosure.cpp
    habitat/HabitatGeometry.cpp
    habitat/habitat_spec.cpp
    habitat/land_layout.cpp
    habitat/Landscape.cpp
    habitat/MeridianProfile.cpp
    habitat/metrics.cpp
    habitat/mirror_optics.cpp
    habitat/weather.cpp
    physics/colliders.cpp
    physics/Passenger.cpp
    physics/PlayerController.cpp
    physics/RotatingFrame.cpp
    procgen/birds.cpp
    procgen/buildings.cpp
    procgen/clouds.cpp
    procgen/cover_meshes.cpp
    procgen/enclosure_mesh.cpp
    procgen/ground_cover.cpp
    procgen/field_pattern.cpp
    procgen/habitat_mesher.cpp
    procgen/hill_town.cpp
    procgen/hull_mesh.cpp
    procgen/leaf_atlas.cpp
    procgen/mesh.cpp
    procgen/MeshWriter.cpp
    procgen/SimplexNoise.cpp
    procgen/people.cpp
    procgen/person_figure.cpp
    procgen/props.cpp
    procgen/night_lights.cpp
    procgen/rail_station.cpp
    procgen/railway.cpp
    procgen/railway_mesh.cpp
    procgen/track_details.cpp
    procgen/settlements.cpp
    procgen/town_mesh.cpp
    procgen/town_mesh_writer.cpp
    procgen/star_field.cpp
    procgen/terrain_grid.cpp
    procgen/TerrainLod.cpp
    procgen/train_mesh.cpp
    procgen/transit.cpp
    procgen/tree_models.cpp
    procgen/trees.cpp
    procgen/Woodland.cpp
    scenario/postcard.cpp
    scenario/scenario.cpp)
add_library(StarshipSimulator::core ALIAS StarshipSimulator_core)
target_include_directories(StarshipSimulator_core PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(StarshipSimulator_core
    PUBLIC glm::glm-header-only
    PRIVATE tomlplusplus::tomlplusplus spirv-cross-msl StarshipSimulator_astronomy StarshipSimulator_stb)
# Every includer must agree on GLM's configuration:
#   XYZW_ONLY: plain x/y/z/w members instead of unions (keeps clang-tidy's union checks quiet)
#   EXPLICIT_CTOR: double -> float vector conversions must be spelled out (no silent precision loss)
#   DEPTH_ZERO_TO_ONE: clip-space depth is 0..1, as in Vulkan/SDL_GPU
target_compile_definitions(StarshipSimulator_core PUBLIC
    GLM_FORCE_XYZW_ONLY GLM_FORCE_EXPLICIT_CTOR GLM_FORCE_DEPTH_ZERO_TO_ONE)
# Deterministic floating point: no fused multiply-add contraction, so every compiler generates
# identical worlds from the same seed. MSVC does not contract under its default /fp:precise.
target_compile_options(StarshipSimulator_core PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-ffp-contract=off>)
StarshipSimulator_configure_target(StarshipSimulator_core)
# Terrain generation evaluates noise tens of millions of times: optimize those files even in Debug
# builds, or the app would take half a minute to start. (cl takes -O2 too, once /RTC1 is gone: see
# the top-level CMakeLists.txt.)
set_source_files_properties(
    habitat/HabitatGeometry.cpp habitat/Landscape.cpp habitat/MeridianProfile.cpp
    procgen/birds.cpp procgen/clouds.cpp procgen/SimplexNoise.cpp procgen/hill_town.cpp procgen/people.cpp procgen/person_figure.cpp procgen/settlements.cpp procgen/terrain_grid.cpp procgen/town_mesh.cpp
    procgen/TerrainLod.cpp
    procgen/railway.cpp procgen/railway_mesh.cpp procgen/track_details.cpp
    procgen/transit.cpp
    procgen/field_pattern.cpp
    procgen/leaf_atlas.cpp
    procgen/tree_models.cpp
    procgen/trees.cpp
    procgen/Woodland.cpp
    PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
