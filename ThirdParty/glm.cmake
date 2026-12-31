# ==================================================================================================
# GLM (fetched via FetchContent)
# ==================================================================================================
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.2
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glm)
