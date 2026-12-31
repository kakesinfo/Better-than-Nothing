# ==================================================================================================
# glslang (fetched via FetchContent)
# ==================================================================================================
# Note: the removed vendored copy (ThirdParty/glslang/) was a modified 14.0.0-era
# snapshot (Arm extensions + a GCC 13+ <cstdint> build fix backported). Upstream
# 14.0.0 does not build with GCC 13+, so pin the latest stable release (16.7.0),
# which includes those fixes. The engine only uses the stable glslang C interface,
# which is unchanged.
#
# Upstream defaults several options to ON (SPIRV-Tools, HLSL, standalone binaries).
# Disable them to match the minimal configuration the vendored copy used.
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_JS OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ALLOW_EXTERNAL_SPIRV_TOOLS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    glslang
    GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
    GIT_TAG 16.7.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glslang)
