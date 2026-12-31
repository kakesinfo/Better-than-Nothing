# ==================================================================================================
# Global configuration
# ==================================================================================================
cmake_minimum_required(VERSION 3.19)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

project("better-than-nothing" VERSION 0.3.0 LANGUAGES C CXX)

# ==================================================================================================
# Testing (GoogleTest)
# ==================================================================================================
include(CTest)
enable_testing()
include(FetchContent)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(googletest)

# ==================================================================================================
# KTX-Software (libktx for KTX2 reading/writing + Basis Universal transcoding)
# ==================================================================================================
set(KTX_FEATURE_TOOLS OFF CACHE BOOL "Disable KTX CLI tools" FORCE)
set(KTX_FEATURE_TESTS OFF CACHE BOOL "Disable KTX tests" FORCE)
set(KTX_FEATURE_DOC OFF CACHE BOOL "Disable KTX documentation" FORCE)
set(KTX_FEATURE_STATIC_LIBRARY ON CACHE BOOL "Build libktx as static library" FORCE)
set(BASISU_SUPPORT_SSE OFF CACHE BOOL "Disable SSE in basisu for portability" FORCE)

# Suppress clang warning about overriding -ffp-model with -ffp-contract in astc-encoder
# This is a known issue with KTX-Software's bundled astc-encoder when building with clang
set(CMAKE_CXX_FLAGS_SAVE "${CMAKE_CXX_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-overriding-option")

FetchContent_Declare(
    ktx-software
    GIT_REPOSITORY https://github.com/KhronosGroup/KTX-Software.git
    GIT_TAG v4.3.2
    GIT_SHALLOW TRUE
    GIT_SUBMODULES_RECURSE FALSE
)
FetchContent_MakeAvailable(ktx-software)

# Restore original flags
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS_SAVE}")

# ==================================================================================================
# Engine Dependencies
# ==================================================================================================
add_subdirectory("ThirdParty/sdl")
include(ThirdParty/vulkan.cmake)
add_subdirectory("ThirdParty/vma")
include(ThirdParty/glm.cmake)
add_subdirectory("ThirdParty/glslang")
include(ThirdParty/spirv_cross.cmake)
add_subdirectory("ThirdParty/stb")
add_subdirectory("ThirdParty/imgui")
add_subdirectory("ThirdParty/entt")
include(ThirdParty/meshoptimizer.cmake)

# ==================================================================================================
# tinygltf (FetchContent, pinned to v2.9.7 — identical to the previously vendored copy)
# ==================================================================================================
# The engine decodes images itself (ThirdParty/stb) and reads texture URIs from the glTF file,
# so tinygltf must be built without stb_image and without external image loading,
# matching the defines of the former vendored tiny_gl_tf.cc.
set(TINYGLTF_BUILD_LOADER_EXAMPLE OFF CACHE BOOL "" FORCE)
set(TINYGLTF_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    tinygltf
    GIT_REPOSITORY https://github.com/syoyo/tinygltf.git
    GIT_TAG v2.9.7
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(tinygltf)
target_compile_definitions(tinygltf
    PRIVATE
        TINYGLTF_NO_STB_IMAGE
        TINYGLTF_NO_STB_IMAGE_WRITE
        TINYGLTF_NO_EXTERNAL_IMAGE
)

add_subdirectory("ThirdParty/bc7enc")

# ==================================================================================================
# Engine Modules
# ==================================================================================================
add_subdirectory("Sources/Engine/Common")
add_subdirectory("Sources/Engine/Math")
add_subdirectory("Sources/Engine/Data")
add_subdirectory("Sources/Engine/Platform")
add_subdirectory("Sources/Engine/RenderingApi")
add_subdirectory("Sources/Engine/RenderingDevice")
add_subdirectory("Sources/Engine/ResourceImporter")
add_subdirectory("Sources/Engine/ResourceManager")
add_subdirectory("Sources/Engine/Scene")
add_subdirectory("Sources/Engine/Editor")
add_subdirectory("Sources/Engine/Renderer")
add_subdirectory("Sources/Engine/Terrain")
add_subdirectory("Sources/Engine/Core")

# ==================================================================================================
# Applications
# ==================================================================================================
add_subdirectory("Sources/Runtime")
