# ==================================================================================================
# tinygltf (fetched via FetchContent, pinned to v2.9.7 — identical to the previously vendored copy)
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

# Local customizations: engine decodes images itself via stb (applied after MakeAvailable,
# once the target exists)
target_compile_definitions(tinygltf PRIVATE
    TINYGLTF_NO_STB_IMAGE
    TINYGLTF_NO_STB_IMAGE_WRITE
    TINYGLTF_NO_EXTERNAL_IMAGE
)
