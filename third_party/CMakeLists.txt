# Vendored third-party code. These targets deliberately do not call StarshipSimulator_configure_target():
# our warnings and clang-tidy are for our own code. Headers are SYSTEM includes for the same reason.

# Astronomy Engine v2.1.19 (MIT, https://github.com/cosinekitty/astronomy): positions of the Sun, Moon
# and planets, Lagrange points, rotation axes and constellations, accurate to about an arcminute.
add_library(StarshipSimulator_astronomy STATIC astronomy-engine/astronomy.c)
target_include_directories(StarshipSimulator_astronomy SYSTEM PUBLIC astronomy-engine)
find_library(STARSHIPSIMULATOR_LIBM m)
if(STARSHIPSIMULATOR_LIBM)
    target_link_libraries(StarshipSimulator_astronomy PUBLIC ${STARSHIPSIMULATOR_LIBM})
endif()

# stb_image / stb_image_write (public domain or MIT, https://github.com/nothings/stb, commit 2c980bb):
# JPEG/PNG decoding and zlib inflate; zlib/PNG writing for tests.
# stb_vorbis (the same): Ogg Vorbis decoding, for the recordings in data/sounds.
add_library(StarshipSimulator_stb STATIC stb/stb_impl.c stb/stb_vorbis.c)
target_compile_definitions(StarshipSimulator_stb PRIVATE STB_VORBIS_NO_STDIO STB_VORBIS_NO_PUSHDATA_API)
target_include_directories(StarshipSimulator_stb SYSTEM PUBLIC stb)
# Its test for a pointer that has wrapped round is one clang remarks on.
target_compile_options(StarshipSimulator_stb PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-tautological-compare>)
