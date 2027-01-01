# ==================================================================================================
# Dear ImGui (fetched via FetchContent)
# ==================================================================================================
# imgui has no upstream CMakeLists.txt, so we populate it and define our own target.
# SOURCE_SUBDIR points to a nonexistent directory to prevent FetchContent_MakeAvailable
# from calling add_subdirectory (which would fail since there is no CMakeLists.txt).
# Uses the docking branch (v1.92.5-docking) because the engine relies on docking APIs
# (DockSpaceOverViewport, DockBuilder*, ImGuiDockNode, etc.) not present in master.
find_package(X11 REQUIRED)
find_package(Vulkan REQUIRED)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.5-docking
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake-no-project
)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)

target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)

target_link_libraries(imgui PUBLIC
    SDL3::SDL3
    Vulkan::Vulkan
    ${X11_LIBRARIES}
)

set_target_properties(imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)
