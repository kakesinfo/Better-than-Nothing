# ==================================================================================================
# Vulkan-Headers (fetched via FetchContent)
# ==================================================================================================
FetchContent_Declare(
    vulkan-headers
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG v1.4.337
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(vulkan-headers)
