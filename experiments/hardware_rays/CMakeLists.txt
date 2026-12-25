# A separate test of hardware ray tracing, off unless asked for: -DSTARSHIPSIMULATOR_BUILD_HARDWARE_RAYS=ON.
# The simulator links none of it. It needs the Vulkan headers and loader, glslc, and to run a device with
# VK_KHR_ray_query. See FINDINGS.md.
find_package(Vulkan 1.3 REQUIRED)
find_program(HARDWARE_RAYS_GLSLC glslc REQUIRED)

set(HARDWARE_RAYS_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/hardware_rays)
set(HARDWARE_RAYS_INCLUDES ${PROJECT_SOURCE_DIR}/shaders/include)

# hardware_rays_shader(<source>): to <name>.spv beside the program. These shaders go to nobody but the
# test, so they need not keep to SDL_GPU's layout as the simulator's own do.
set(hardware_rays_spirv)
function(hardware_rays_shader source)
    get_filename_component(name ${source} NAME)
    set(output ${HARDWARE_RAYS_DIR}/shaders/${name}.spv)
    add_custom_command(OUTPUT ${output}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${HARDWARE_RAYS_DIR}/shaders
        COMMAND ${HARDWARE_RAYS_GLSLC} --target-env=vulkan1.3 -O -I ${HARDWARE_RAYS_INCLUDES}
                -MD -MF ${output}.d -o ${output} ${CMAKE_CURRENT_SOURCE_DIR}/${source}
        DEPENDS ${source}
        DEPFILE ${output}.d
        COMMENT "glslc ${source}"
        VERBATIM)
    set(hardware_rays_spirv ${hardware_rays_spirv} ${output} PARENT_SCOPE)
endfunction()
foreach(shader IN ITEMS shaders/scene.vert shaders/scene.frag shaders/shadow.vert shaders/reflect.comp
                        shaders/display.comp shaders/check.comp probe/ray_query_probe.comp)
    hardware_rays_shader(${shader})
endforeach()
add_custom_target(hardware_rays_shaders DEPENDS ${hardware_rays_spirv})

# The test itself: native Vulkan, no SDL.
add_executable(hardware_rays_test src/main.cpp src/Gpu.cpp src/RayWorld.cpp src/ReflectionTest.cpp
                                  src/RiverScene.cpp)
target_link_libraries(hardware_rays_test PRIVATE StarshipSimulator::core StarshipSimulator_stb Vulkan::Vulkan)
set_target_properties(hardware_rays_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${HARDWARE_RAYS_DIR})
StarshipSimulator_configure_target(hardware_rays_test)
# Vulkan's structs are filled in by name, and the rest left at nothing.
target_compile_options(hardware_rays_test PRIVATE
    $<$<CXX_COMPILER_ID:GNU>:-Wno-missing-field-initializers>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-missing-designated-field-initializers>)
add_dependencies(hardware_rays_test hardware_rays_shaders)

# How far SDL_GPU's own options go, and (where a program can stand in for the loader) what SDL asks for.
add_executable(hardware_rays_sdl_probe probe/sdl_gpu_probe.cpp)
target_link_libraries(hardware_rays_sdl_probe PRIVATE SDL3::SDL3 Vulkan::Headers)
set_target_properties(hardware_rays_sdl_probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${HARDWARE_RAYS_DIR})
StarshipSimulator_configure_target(hardware_rays_sdl_probe)
add_dependencies(hardware_rays_sdl_probe hardware_rays_shaders)
if(UNIX AND NOT APPLE)
    add_library(hardware_rays_trace SHARED probe/vulkan_trace.cpp)
    target_link_libraries(hardware_rays_trace PRIVATE Vulkan::Headers ${CMAKE_DL_LIBS})
    set_target_properties(hardware_rays_trace PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${HARDWARE_RAYS_DIR}
                                                         CXX_VISIBILITY_PRESET hidden)
    StarshipSimulator_configure_target(hardware_rays_trace)
endif()
