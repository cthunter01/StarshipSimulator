include(FetchContent)

# Sources already downloaded into build/_downloads/deps are used as they are, so another build
# directory (or a machine without a network) needs no second download.
foreach(name IN ITEMS SDL3 glm tomlplusplus SPIRV-Cross imgui JoltPhysics googletest)
    string(TOLOWER "${name}" lower)
    string(TOUPPER "${name}" upper)
    set(source "${CMAKE_SOURCE_DIR}/build/_downloads/deps/${lower}-src")
    if(NOT DEFINED FETCHCONTENT_SOURCE_DIR_${upper} AND EXISTS "${source}")
        set(FETCHCONTENT_SOURCE_DIR_${upper} "${source}" CACHE PATH "Downloaded ${name}")
    endif()
endforeach()

# FIND_PACKAGE_ARGS: an installed package (find_package) wins; otherwise the source is downloaded.
# SYSTEM: the dependency's headers are system headers, so our warnings and clang-tidy skip them.
# EXCLUDE_FROM_ALL: only the parts of the dependency we link against get built.
# Third-party targets never call StarshipSimulator_configure_target(): our warnings are for our code only.

# SDL3: window, input and the SDL_GPU rendering API (Arch: pacman -S sdl3).
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)   # only used when SDL is built from source
# SDL stops the configure when an X11 extension's header is missing. This one only keeps the screen
# saver away under X11, so do without it rather than ask for another package.
if(UNIX AND NOT APPLE AND NOT DEFINED SDL_X11_XSCRNSAVER)
    find_path(STARSHIPSIMULATOR_XSS_INCLUDE X11/extensions/scrnsaver.h)
    mark_as_advanced(STARSHIPSIMULATOR_XSS_INCLUDE)
    if(NOT STARSHIPSIMULATOR_XSS_INCLUDE)
        set(SDL_X11_XSCRNSAVER OFF CACHE BOOL "" FORCE)
    endif()
endif()
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.4.14
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
    FIND_PACKAGE_ARGS 3.4 CONFIG)
FetchContent_MakeAvailable(SDL3)

# GLM: vector and matrix math (Arch: pacman -S glm). Link glm::glm-header-only.
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.3
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
    FIND_PACKAGE_ARGS CONFIG)
FetchContent_MakeAvailable(glm)

# toml++: reads habitat scenario files. Used only inside core. Always the header-only form, from
# source: an installed package may be a compiled shared library instead (Homebrew's is), and on
# macOS a toml::parse_error thrown inside that library is not caught by our code.
FetchContent_Declare(tomlplusplus
    GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git
    GIT_TAG        v3.4.0
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(tomlplusplus)

# SPIRV-Cross: turns our SPIR-V shaders into Metal Shading Language when SDL_GPU runs on Metal
# (macOS). Only its C++ core, GLSL and MSL parts are built, as static libraries; always from source,
# so every platform translates with the same version (the unit tests check the translation on all
# of them).
set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(SPIRV-Cross
    GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
    GIT_TAG        vulkan-sdk-1.4.357.0
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(SPIRV-Cross)

# Dear ImGui: debug HUD and editor panels. It has no CMake build, so the repository is only downloaded
# and StarshipSimulator_imgui is built from its sources, with the SDL3 platform and SDL_GPU renderer backends.
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.92.9b
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(imgui)
add_library(StarshipSimulator_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp)
target_include_directories(StarshipSimulator_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(StarshipSimulator_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(StarshipSimulator_imgui PUBLIC SDL3::SDL3)

# Jolt Physics: rigid bodies, collisions and the walking character, in double precision so bodies
# stay precise kilometres from the origin. Always built from source (an installed Jolt would have
# its own configuration). Only StarshipSimulator_physics links it, PRIVATE: Jolt's target passes
# CPU flags (-mavx2 ...) and its configuration defines on to everything that links it.
# Its options are plain variables (policy CMP0077), so they don't clutter our cache.
set(DOUBLE_PRECISION ON)
set(OVERRIDE_CXX_FLAGS OFF)                  # keep our build type's flags
set(INTERPROCEDURAL_OPTIMIZATION OFF)
set(GENERATE_DEBUG_SYMBOLS OFF)
set(ENABLE_ALL_WARNINGS OFF)                 # its own -Wall -Werror
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)
set(CPP_RTTI_ENABLED ON)                     # we derive from its interfaces in RTTI-enabled code
set(CPP_EXCEPTIONS_ENABLED ON)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF)
set(ENABLE_OBJECT_STREAM OFF)
set(ENABLE_INSTALL OFF)
set(JPH_USE_DX12 OFF)                        # its GPU compute backends: not used
set(JPH_USE_VK OFF)
set(JPH_USE_MTL OFF)
set(JPH_USE_CPU_COMPUTE OFF)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF)     # MSVC: the same (DLL) C runtime as everything else
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(USE_ASSERTS ON)
endif()
FetchContent_Declare(JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.6.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  Build
    SYSTEM
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(JoltPhysics)
# Unoptimized, Jolt is too slow for the character and terrain tiles even in Debug builds.
# (cl takes -O2 as well; the top-level CMakeLists.txt drops MSVC's /RTC1, which forbids it.)
target_compile_options(Jolt PRIVATE $<$<CONFIG:Debug>:-O2>)

if(STARSHIPSIMULATOR_BUILD_TESTS)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    # MSVC: link the same (DLL) C runtime as our targets instead of GoogleTest's static default.
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG        v1.18.0
        GIT_SHALLOW    TRUE
        SYSTEM
        EXCLUDE_FROM_ALL
        FIND_PACKAGE_ARGS NAMES GTest)
    FetchContent_MakeAvailable(googletest)
endif()
