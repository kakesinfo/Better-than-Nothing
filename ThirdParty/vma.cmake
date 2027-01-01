# ==================================================================================================
# VMA - Vulkan Memory Allocator (fetched via FetchContent)
# ==================================================================================================
find_package(Vulkan REQUIRED)

# SOURCE_SUBDIR points to a non-existent directory to prevent FetchContent_MakeAvailable
# from calling add_subdirectory() on VMA's own CMakeLists.txt (which builds examples/tests).
# We create our own target below with the VMA_IMPLEMENTATION wrapper.
FetchContent_Declare(
    vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG v3.3.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake/no-add-subdir
)
FetchContent_MakeAvailable(vma)

add_library(VulkanMemoryAllocator STATIC ${CMAKE_CURRENT_LIST_DIR}/vma/vma_wrapper.cpp)
target_include_directories(VulkanMemoryAllocator PUBLIC ${vma_SOURCE_DIR}/include)
target_link_libraries(VulkanMemoryAllocator PUBLIC Vulkan::Vulkan)
set_target_properties(VulkanMemoryAllocator PROPERTIES POSITION_INDEPENDENT_CODE ON)
