# ==================================================================================================
# stb (fetched via FetchContent, pinned to e8d7261 — byte-identical to the previously vendored copy)
# ==================================================================================================
# stb has no tags; we pin the latest upstream commit (2023-08-13) whose stb_image.h (v2.28),
# stb_image_resize.h (v0.97) and stb_image_write.h (v1.16) are byte-identical to the former
# vendored headers at ThirdParty/stb/include/.
#
# The implementation is compiled exactly once from ThirdParty/stb_image.cpp into a static library.
# Consumers link `stb` and include the headers without defining STB_*_IMPLEMENTATION.
FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG e8d72614ccdafa40307fca83a71f09c5b44532bf
)
FetchContent_GetProperties(stb)
if(NOT stb_POPULATED)
    FetchContent_Populate(stb)
endif()

add_library(stb STATIC ${CMAKE_CURRENT_LIST_DIR}/stb_image.cpp)
target_include_directories(stb PUBLIC ${stb_SOURCE_DIR})
set_target_properties(stb PROPERTIES POSITION_INDEPENDENT_CODE ON)
