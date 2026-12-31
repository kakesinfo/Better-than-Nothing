# ==================================================================================================
# SDL3 (fetched via FetchContent)
# ==================================================================================================
FetchContent_Declare(
    sdl
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.2.28
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(sdl)
