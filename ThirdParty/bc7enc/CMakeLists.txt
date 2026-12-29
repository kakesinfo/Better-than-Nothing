cmake_minimum_required(VERSION 3.16)

project(bc7enc C)

add_library(${PROJECT_NAME} STATIC
    "bc7enc.c"
    "bc7enc.h"
    "rgbcx.h"
    "rgbcx_table4.h"
)

target_include_directories(${PROJECT_NAME} PUBLIC ".")

# BC7 encoding is extremely compute-heavy (exhaustive endpoint/mode search).
# At -O0 (CMake Debug default) a single 2K texture takes 5+ minutes to encode;
# at -O3 it takes seconds. Force optimization on this target regardless of
# the overall build type — the encoder is a offline asset pipeline tool, not
# code under debugging. target_compile_options are appended AFTER the
# CMAKE_C_FLAGS_<CONFIG> flags on the command line, so -O3 overrides -O0.
if(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /O2)
else()
    target_compile_options(${PROJECT_NAME} PRIVATE -O3)
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)
