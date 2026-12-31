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
# SPIRV-Cross
# ==================================================================================================
set(SPIRV_CROSS_CLI OFF CACHE BOOL "Disable SPIRV-Cross CLI binary" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "Disable SPIRV-Cross tests" FORCE)
set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "Skip SPIRV-Cross install rules" FORCE)

FetchContent_Declare(
    spirv_cross
    GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
    GIT_TAG vulkan-sdk-1.4.309.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(spirv_cross)

# ==================================================================================================
# Engine Dependencies
# ==================================================================================================
add_subdirectory("ThirdParty/sdl")
add_subdirectory("ThirdParty/vulkan")
add_subdirectory("ThirdParty/vma")
add_subdirectory("ThirdParty/glm")
add_subdirectory("ThirdParty/glslang")
add_subdirectory("ThirdParty/stb")
add_subdirectory("ThirdParty/imgui")
add_subdirectory("ThirdParty/entt")
add_subdirectory("ThirdParty/meshoptimizer")
add_subdirectory("ThirdParty/tinygltf")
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
