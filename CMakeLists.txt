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
# glslang
# ==================================================================================================
# Note: the removed vendored copy was a modified 14.0.0-era snapshot (Arm extensions
# + a GCC 13+ <cstdint> build fix backported). Upstream 14.0.0 does not build with
# GCC 13+, so pin the latest stable release (16.7.0), which includes those fixes.
# The engine only uses the stable glslang C interface, which is unchanged.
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

# ==================================================================================================
# Engine Dependencies
# ==================================================================================================
include(ThirdParty/sdl.cmake)
include(ThirdParty/vulkan.cmake)
add_subdirectory("ThirdParty/vma")
include(ThirdParty/glm.cmake)
include(ThirdParty/spirv_cross.cmake)
add_subdirectory("ThirdParty/stb")
add_subdirectory("ThirdParty/imgui")
include(ThirdParty/entt.cmake)
include(ThirdParty/meshoptimizer.cmake)
include(ThirdParty/tinygltf.cmake)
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
