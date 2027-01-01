# ==================================================================================================
# bc7enc - BC7 texture encoder (fetched via FetchContent)
# Pinned to commit f66c2e4 — verified byte-identical to the previously vendored copy.
# ==================================================================================================
# Do NOT use FetchContent_MakeAvailable — upstream CMakeLists.txt builds an executable
# (CLI tool with test.cpp), not a library. Use FetchContent_Populate and define the
# library target manually.
FetchContent_Declare(
    bc7enc
    GIT_REPOSITORY https://github.com/richgel999/bc7enc.git
    GIT_TAG f66c2e489b07138f2673a2fb3d27c1aa1d565c48
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(bc7enc)
if(NOT bc7enc_POPULATED)
    FetchContent_Populate(bc7enc)
endif()

add_library(bc7enc STATIC ${bc7enc_SOURCE_DIR}/bc7enc.c)
target_include_directories(bc7enc PUBLIC ${bc7enc_SOURCE_DIR})

# BC7 encoding is extremely compute-heavy (exhaustive endpoint/mode search).
# At -O0 (CMake Debug default) a single 2K texture takes 5+ minutes to encode;
# at -O3 it takes seconds. Force optimization on this target regardless of
# the overall build type — the encoder is an offline asset pipeline tool, not
# code under debugging. target_compile_options are appended AFTER the
# CMAKE_C_FLAGS_<CONFIG> flags on the command line, so -O3 overrides -O0.
if(MSVC)
    target_compile_options(bc7enc PRIVATE /O2)
else()
    target_compile_options(bc7enc PRIVATE -O3)
endif()

set_target_properties(bc7enc PROPERTIES POSITION_INDEPENDENT_CODE ON)
