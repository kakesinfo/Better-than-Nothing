# ==================================================================================================
# SPIRV-Cross (fetched via FetchContent)
# ==================================================================================================
set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    spirv_cross
    GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
    GIT_TAG vulkan-sdk-1.4.309.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(spirv_cross)
