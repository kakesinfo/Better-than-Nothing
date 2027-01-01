# ==================================================================================================
# tinyobjloader (fetched via FetchContent, pinned to v2.0.0rc11)
# ==================================================================================================
# The previously vendored tiny_obj_loader.h is byte-identical to upstream commit 5468409
# ("Added support for ambient occlusion texture (#362)", 2023-02-20), which no tag points at
# directly. v2.0.0rc11 is the first tag containing that commit; the only header changes since are
# backward-compatible for this engine: num_face_vertices widened from unsigned char to
# unsigned int (field unused by the importer) and a std::abs -> std::fabs float fix.
# Consumed header-only (ObjImporter.cpp defines TINYOBJLOADER_IMPLEMENTATION), so this provides
# only the include directory; upstream's own CMakeLists (compiled lib, sanitizers, install
# rules) is deliberately not used.
FetchContent_Declare(
    tinyobjloader
    GIT_REPOSITORY https://github.com/tinyobjloader/tinyobjloader.git
    GIT_TAG v2.0.0rc11
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(tinyobjloader)
if(NOT tinyobjloader_POPULATED)
    FetchContent_Populate(tinyobjloader)
endif()

add_library(tinyobjloader INTERFACE)
target_include_directories(tinyobjloader INTERFACE ${tinyobjloader_SOURCE_DIR})
