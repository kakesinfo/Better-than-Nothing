# Changelog

All notable changes to this project will be documented in this file.

## [v0.5.0] - 2026-12-18

83 commits between `v0.4.5` (`820bc796`) and `v0.5.0` (`02efbd71`), newest first:

- ✨ Improve RT shadows and temporal AO denoising (`02efbd71`)
- 🐛 Fix rendering, build issues, and Linux frame pacing (`87f88bc3`)
- 🎨 Upgrade Atmosphere, IBL, G-Buffer, Water, TAA, and ToneMap shaders (`18410bb9`)
- 🔧 Extend GlobalUniformData, sky motion vectors, TAA depth dilation, and Scene transform history (`c19124c3`)
- 👻 Fix temporal ghosting in TAA, RT shadows, and AO on camera or sun movement (`3933424a`)
- ☁️ Upgrade Nubis volumetric cumulus clouds with IGN jitter and physical density (`296483f8`)
- 🏛️ Fix invisible Sponza by handling legacy OBJ d 0.0 opaque materials (`1627c5a3`)
- 🎛️ Keep only implemented and interactive controls in DebugPanel (`12aa0839`)
- 🐛 Fix pixelated RT shadows denoiser, noise seed, and black tree foliage AO (`6ffac383`)
- 🧪 Verify new RenderSettings defaults for nature, water, and IBL controls (`173601c0`)
- 🎛️ Update DebugPanel, ScenePanel presets, and Editor viewport mouse filtering (`e61b767d`)
- ✨ Fix deferred PBR IBL energy conservation and upgrade AgX/ACES tone mapping (`ee657710`)
- ⏱️ Wire elapsedTime, nature/water uniforms, and hardware RT BLAS/TLAS (`ca71ee86`)
- 🎛️ Polish DebugPanel UI and add Bend SSS and nature render controls (`84991311`)
- 🎨 Upgrade terrain, grass, water, and sky shaders for linear PBR and clean horizon (`ef120e5b`)
- 🐛 Fix Bend Studio screen-space shadow wavefront dispatch and shader (`4e89e8de`)
- 🌲 Fix terrain and tree asset paths with parallel 1K preloading and scenic startup camera (`aadcfb5e`)
- 🐛 Fix Vulkan descriptor set indices, terrain set count, and image layout transitions (`949c9c75`)
- 🎛️ Redesign DebugPanel with tabbed ImGui controls for all render settings (`ef7bd292`)
- ⏱️ Enable VSync FIFO buffering and cooperative FPS limiter in Engine (`84a9b223`)
- 🌲 Implement TerrainSystem and integrate landscape, grass, lakes, and trees into Runtime (`836b046c`)
- 🌊 Add animated Gerstner water shaders and WaterPass with screen-space refraction (`0189d44c`)
- ✨ Add procedural 3D grass G-Buffer shaders with analytic wind motion vectors (`4d14a97d`)
- 🎨 Add terrain_gbuffer.frag and ResourceManager::CreateTerrainMaterial with 5-layer PBR splatting (`5c3c13b9`)
- ✨ Implement TerrainGenerator::GenerateGrassChunkMesh for dense 3D procedural grass (`6f6175c2`)
- ✨ Implement TerrainGenerator heightfield, biome splatting, and chunk/water mesh generation (`06da1df5`)
- ✨ Add TerrainConfig and TreeScatterConfig with Sponza landscape defaults (`70f0fb94`)
- ✨ Add EngineTerrain CMake module and deterministic 2D noise utilities (`0c29479c`)
- ⚡ Integrate Hillaire Split-Sum IBL and volumetric cloud shadows into deferred lighting (`ef58a439`)
- ⚡ Implement SkyAtmospherePass with LUT dirty-tracking and 7 atmosphere compute pipelines (`c493183d`)
- ✨ Add sky_render.comp with Hillaire sky, solar disk, and Nubis volumetric clouds (`c3719fc7`)
- ✨ Add irradiance_convolve.comp and prefilter_env.comp IBL convolution shaders (`7cceb4af`)
- ✨ Add brdf_lut.comp Split-Sum GGX BRDF integration shader (`11ee1b3e`)
- ✨ Add skyview_lut.comp Hillaire non-linear horizon sky-view LUT shader (`938f5815`)
- ✨ Add multiscattering_lut.comp Hillaire multi-scattering LUT shader (`5c60bec7`)
- ✨ Add transmittance_lut.comp Hillaire atmosphere transmittance LUT shader (`7724c26a`)
- 🎨 Allocate Hillaire atmosphere and IBL LUTs with sky-view sampler in Renderer (`850f6b45`)
- ⚡ Implement AOPass with RTAO/GTAO fallback and multi-bounce AO in deferred lighting (`542f1b3b`)
- ✨ Add ao_denoise.comp temporal and 5x5 bilateral AO denoiser shader (`9ac7c95c`)
- ✨ Add gtao.comp ground-truth screen-space ambient occlusion shader (`cee28a82`)
- ✨ Add rtao.comp ray-queried cosine-hemisphere ambient occlusion shader (`3eb3f4e8`)
- ⚡ Implement ScreenSpaceShadowPass and combine RT and screen-space shadows in deferred lighting (`0fbd8dc7`)
- ✨ Add bend_sss.comp GLSL compute shader for Bend Studio screen-space shadows (`ff4e59a6`)
- 🔧 Add point border-white sampler for Bend Studio screen-space shadows (`b690892d`)
- ⚡ Implement RTShadowPass with AMD FFX tile classification and 3-pass A-Trous filter (`f3a72b8f`)
- ✨ Add ffx_shadows_filter.comp 5x5 A-Trous shadow denoiser shader (`4fe9ecc1`)
- ✨ Add ffx_shadows_tile_classification.comp for temporal moments and tile classification (`36157b91`)
- ✨ Add rt_shadows.comp compute shader with hardware ray query and 8x4 bitmask packing (`c21018aa`)
- 🎨 Allocate RT shadow textures and 8x4 tile SSBOs in Renderer (`0fd5f51d`)
- ✨ Snapshot previous depth and normal targets and flip temporal ping-pong index (`c608389b`)
- ⚡ Implement PostProcessPass with ping-pong TAA and tonemapping to swapchain (`fa99545b`)
- 🎨 Add fullscreen tonemap shaders supporting AgX, ACES, and Reinhard (`864062ba`)
- ✨ Add taa.comp compute shader with Catmull-Rom history and YCoCg clamping (`7b4b2ad5`)
- ✨ Add Halton(2, 3) sub-pixel jitter and RenderSettings propagation in Renderer (`6cad6a37`)
- 🎨 Adapt ForwardTransparentPass and main shaders to HDR physical PBR (`44d22937`)
- ⚡ Implement DeferredLightingPass and compute pipeline dispatch support (`3f40d321`)
- ✨ Add deferred_lighting.comp compute shader with Cook-Torrance GGX PBR and debug views (`76385dad`)
- 🎨 Implement GBufferPass and GBuffer::Opaque / GBuffer::Masked MRT pipelines (`64af2f35`)
- ✨ Add G-Buffer vertex and fragment shaders with octahedral normals and motion vectors (`0ea610f9`)
- 🎨 Allocate G-Buffer, history, and HDR render targets in Renderer (`5808bac6`)
- ✨ Add RenderSettings singleton and debug/tonemap/AO mode enums (`29004aef`)
- ✨ Extend GlobalUniformData, DynamicUniformData, and TransformComponent for temporal rendering (`6dc14206`)
- ✨ Convert directional and point lights to photometric units (lux and lumens) (`680e8e8d`)
- ✨ Add physical camera exposure (EV100, aperture, shutter speed, ISO) (`438a06b8`)
- ⚡ Add 2x2 box downscale in TextureImporter and PreloadTexturesParallel (`6e7fcb47`)
- ⚡ Merge glTF meshes by material when preTransform is enabled (`5b4a699c`)
- 🎨 ResourceManager::CreateMaterial with MaterialUniformData UBO and default MR texture (`a6cd6d2c`)
- 🎨 Extract normal, roughness, and alpha mask properties in ObjImporter (`d26dfc9b`)
- 🎨 Add MaterialUniformData UBO struct and extend ImportedMaterial (`0ab15820`)
- ✨ Add UpdateDescriptorAccelerationStructure and AS descriptor pool sizing (`24a78614`)
- ⚡ Implement RenderingDevice::BuildOrUpdateTlas with TLAS build barrier (`03e2e846`)
- ✨ Implement RenderingDevice::CreateBlas and DestroyAccelerationStructure (`c1257ff3`)
- ✨ Add AccelerationStructure resource and handle registry (`0385f3ce`)
- 🔧 Enable VMA buffer device address and ray tracing usage flags on VBO/IBO (`95efb1a8`)
- ⚡ Load Vulkan acceleration structure KHR function pointers and add GetBufferDeviceAddress (`12ce0caf`)
- ✨ Detect and enable Vulkan Ray Query and Buffer Device Address extensions (`629caee2`)
- ✨ Add PushComputeConstants to RenderingDevice (`728fcd9a`)
- ✨ Add CopyImage and CopyTexture for color and depth textures (`9cbe1bc7`)
- ⚡ Add ComputeBarrier to CommandBuffer and RenderingDevice (`06d437a0`)
- 🎨 Enable MRT color attachments and blend states in Vulkan pipeline creation (`77b0a827`)
- ✨ Support multiple color formats (MRT) in PipelineDescription and PipelineBlueprint (`34602f24`)
- 🎨 Map Float16 and Float32 texture formats to Vulkan formats (`b37de924`)
- ✨ Add Float16/Float32 texture formats and AccelerationStructure descriptor type (`f2a8c97b`)

## [v0.4.0] - 2026-03-07
- 📝 Updated README and CHANGELOG for v0.4.0
- 🎨 Removed all legacy Vulkan-prefixed classes and VulkanContext
- ⚡ Introducing a permanent 128MB Staging Buffer
- ⚡ Compressed sponza and modular-ruins assets
- 🎨 Removed Forward Renderpass and RenderGraph abstraction
- ⚡ Improved DrawStream sorting method
- 🚚 Moved frame logic to RenderingDevice
- 🚚 Moved CommandBuffers, Semaphores and Fences to RenderingDevice
- 🚚 Moved VertexInputDescription
- 🎨 Splitted RenderingDevice.cpp in multiple files
- ♻️ Removed all Registry classes to put the logic inside RenderingDevice
- 🔥 Removed TextureLoader from ResourceManager
- ♻️ Handles are now 64-bits, template-less and contain the handle type
- ✨ Introducing DescriptorSet Registry
- ✨ Implemented Vector4
- ✨ Introducing TextureRegistry
- ⚡ Inline code in Math module
- 🐛 Fixed sync code in render passes
- 📄 Updated 2025 to 2026 in the copyright headers
- 🔥 Removed VulkanFrame struct
- 📝 Updated README file
- ⚡ Using BufferRegistry in ResourceManager to load meshes
- ✨ Introducing the BufferRegistry to create and destroy Buffers
- ✨ Introducing the SamplerRegistry to create, destroy and cache samplers
- ⚡ Moved imageFinished semaphore and AcquireNextImage to SwapChain
- ⚡ Reworked DrawStream with sort keys and iterator
- ✨ Introducing all-new DescriptorSetLayout implementation
- ✨ Added a RenderingApi namespace
- ✨ Added some structs to Resources folder and moved vulkan impl to new Core folder
- 🐛 Fixed a Semaphore/Queue syncing error caused by triple buffering
- ✨ Introducing a Push Constant for the Dynamic Uniforms
- ✨ Add RenderingDevice class
- 🎨 Cleaned PCH includes and cstdint use cases
- 🗑️ Deprecated all "Vulkan"-prefixed classes in RenderingApi
- 🔥 Removed BufferManager
- ⬆️ Upgraded VMA to 3.3.0 for Vulkan 1.4 compatibility
- 🏗️ Add a new module RenderingDevice
- ♻️ Refactor CommandBuffer without VulkanContext
- ♻️ Refactor DescriptorPool without VulkanContext
- 🚚 Renamed some variables that were prefixed vk
- ♻️ Refactor Fence and Semaphore without VulkanContext
- ♻️ Refactor SwapChain without VulkanContext
- ♻️ Refactor CommandPool without VulkanContext
- ♻️ Refactor Allocator without VulkanContext
- ♻️ Refactor Device and Queue without VulkanContext
- 🔨 Added CONFIGURE_DEPENDS to all CMakeLists.txt
- 🐛 Fixed an error in CMake when GTest is not found
- ♻️ Refactor Surface without VulkanContext
- ♻️ Refactor Instance without VulkanContext
- 🚚 Renamed LegacyRenderer.cpp to Renderer.cpp
- ⚡ Fixed buffering mode and V-Sync
- 🚚 Rename LegacyRenderer to Renderer
- 🚚 Remove "Vulkan" prefixes from RenderingApi vulkan implementations
- 🚚 Rename LegacyVulkan to RenderingAPI

## [v0.3.4] - 2025-12-30
- ✨ Added point lights, tone mapping and gamma correction
- 🔥 Migrated from Github to on-premises Gitlab

## [v0.3.3] - 2025-12-27
- ✅ Added tests for Matrix4
- 📈 Added metrics
- ⚡️ Added a RenderGraph with RenderPass and a DrawStream
- 💄 Implemented ImGui using a RenderPass to show some metrics
- ⚡️ Reworked the Renderer to use Vulkan 1.3 Dynamic Rendering
- 📦️ Migrated from GLFW3 to SDL3

## [v0.3.2] - 2025-12-22
- ✨ Introducing the Math module
- 🎨 Removed PlaneMesh but added a MeshFactory and MeshBuilder

## [v0.3.1] - 2025-12-20
- 🎨 Updated how engine applications are loaded by Module_Engine
- 🎨 Removed all global imports (and added some license headers)
- 🎨 Removed Hongarian notation everywhere
- 🎨 Added .editorconfig, .gitattributes, .clang-format
- 🎨 Applied Clang-format to all ./Sources files
- 🎨 Removed bits/std++.h file in every pch.hpp

## [v0.3.0] - 2025-12-17
- 🏗️ New project architecture with cmake modules, ninja compiler and mandatory clang c++20

## [v0.2.5] - 2025-12-13
- 🍱 Added sponza obj and hi-res wood texture
- 🚑️ Fixed descriptor pool size based on pool sizes
- ✨ Blinn-phong lightning with energy conservation
- ⚡️ Spenza asset can now be loaded with its materials


## [v0.2.4] - 2025-12-13
- ✨ Added a free-fly camera

## [v0.2.3] - 2025-12-12
- 🐛 Fixed models not centered or without pre-transform

## [v0.2.2] - 2025-12-12
- ✨ Now use Multisampling

## [v0.2.1] - 2025-12-12
- ✨ Textures have mipmaps now

## [v0.2.0] - 2025-12-12
- ♻️ From-scratch rewrite of the entire project
- ✨ Use vertex buffers to show the triangle
- 🔥 Removed no more used "Config" folder
- ⚡️ Improving performances using staging buffers
- ⚡️ Improving performances using Index buffers
- 🎨 Code clean-up before adding more stuff
- 📝 Updated README
- 📝 Updated the license to MIT
- 💄 Now use the Hungarian notation on files
- ⬆️ Updated glm version to support CMake from 3.6 to 3.14
- 🚑️ Fixed the glm CMakeLists file
- 🎨 Now using a Render Pass Context to secure Command Buffer commands call
- 🎨 Renamed VulkanRenderer to Renderer
- 🎨 Moved some classes from Utils to Renderer
- 🔨 Moved Linux configuration script to new Scripts folder
- 👷 Create a build-docker-image.yml workflow config
- 🦺 All-new docker image to build and test Branches via Github Actions
- 📝 Enhance README.md with emoji section headers
- 🎨 Move all vulkan stuff to renderer and add a renderer context
- 👷 Update setup-linux script
- ✨ Adding uniforms and descriptors
- ✨ Implementing a RenderQueue and RenderCache for Renderer
- 🔥 Removed old CVulkanBuffer impl and other stuff
- 🔥 Renamed struct files and changed stuff
- ⚡️ Now using 2 uniforms for global and object rendering
- ✨ Enable keyboard and mouse inputs
- ✨ Implementing VulkanImage and textures
- 🚑️ Fix a crash during window resizing
- 🎨 Cleaned nor removed some files
- ⚡️ Load and compile shaders in CRenderCache
- 🎨 VkShaderModule now has a RAII wrapper
- 🎨 Refactor of RenderCache, RenderList and Renderer to load and use resources
- ✨ Now loading .obj files and rendering up to +50k instances

## [v0.1.0] - 2024-11-03

The **v0.1.0** release was the first iteration of the engine, featuring a very basic vulkan renderer with a lot of bugs.
