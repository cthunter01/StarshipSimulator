# GLSL shaders are compiled to SPIR-V at build time with glslc (Arch: pacman -S shaderc; macOS:
# brew install shaderc; Windows: the Vulkan SDK, which sets VULKAN_SDK).
# SDL_GPU creates a Vulkan 1.0 instance, so shaders target Vulkan 1.0 / SPIR-V 1.0.
# -fpreserve-bindings: the optimizer must not drop unused uniform blocks, because SDL_GPU needs each
# stage's bindings to be contiguous (a missing block 0 would shift the others).

# A copy unpacked into build/_tools/bin works too, for a machine it cannot be installed on.
find_program(STARSHIPSIMULATOR_GLSLC glslc
    HINTS "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin" "${CMAKE_SOURCE_DIR}/build/_tools/bin")
if(NOT STARSHIPSIMULATOR_GLSLC)
    message(FATAL_ERROR
        "glslc, the shader compiler, was not found. Install it (Fedora: sudo dnf install glslc; "
        "Arch: pacman -S shaderc; Debian/Ubuntu: apt install glslc; macOS: brew install shaderc) "
        "and configure again.")
endif()

# StarshipSimulator_add_shaders(<target> OUTPUT_DIR <dir> [INCLUDE_DIRS <dirs...>] SOURCES <files...>
#                               [VARIANTS <name>=<source>=<MACRO>...])
# Adds a custom target <target> (part of 'all') that compiles each source (stage from its extension:
# .vert, .frag, .comp) to <OUTPUT_DIR>/<file name>.spv. #include dependencies are tracked with depfiles.
# A variant is one of the sources again under another name, with a macro defined.
function(StarshipSimulator_add_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "OUTPUT_DIR" "INCLUDE_DIRS;SOURCES;VARIANTS")
    if(NOT arg_OUTPUT_DIR OR NOT arg_SOURCES)
        message(FATAL_ERROR "StarshipSimulator_add_shaders(${target}) needs OUTPUT_DIR and SOURCES")
    endif()

    set(include_args "")
    foreach(dir IN LISTS arg_INCLUDE_DIRS)
        list(APPEND include_args -I ${dir})
    endforeach()

    set(outputs "")
    foreach(entry IN LISTS arg_SOURCES arg_VARIANTS)
        set(define "")
        set(depends MAIN_DEPENDENCY)  # a source may only be that once
        if(entry MATCHES "^(.+)=(.+)=(.+)$")
            set(name ${CMAKE_MATCH_1})
            set(source ${CMAKE_MATCH_2})
            set(define -D${CMAKE_MATCH_3})
            set(depends DEPENDS)
        else()
            set(source ${entry})
            cmake_path(GET source FILENAME name)
        endif()
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} OUTPUT_VARIABLE source_path)
        set(output ${arg_OUTPUT_DIR}/${name}.spv)
        set(depfile ${CMAKE_CURRENT_BINARY_DIR}/${name}.d)
        add_custom_command(
            OUTPUT ${output}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${arg_OUTPUT_DIR}
            COMMAND ${STARSHIPSIMULATOR_GLSLC} --target-env=vulkan1.0 -Werror -fpreserve-bindings
                    "$<IF:$<CONFIG:Debug>,-g;-O0,-O>" ${define} ${include_args}
                    -MD -MF ${depfile} -o ${output} ${source_path}
            ${depends} ${source_path}
            DEPFILE ${depfile}
            COMMAND_EXPAND_LISTS
            VERBATIM
            COMMENT "glslc ${name}")
        list(APPEND outputs ${output})
    endforeach()
    add_custom_target(${target} ALL DEPENDS ${outputs} SOURCES ${arg_SOURCES})
endfunction()
