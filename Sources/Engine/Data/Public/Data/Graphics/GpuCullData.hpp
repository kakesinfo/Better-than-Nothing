/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "Math/Matrix4.hpp"
#include "Math/Vector4.hpp"
#include <cstddef>
#include <cstdint>

namespace BetterThanNothing
{
	inline constexpr uint32_t MAX_GPU_CULL_OBJECTS = 65536u;
	inline constexpr uint32_t MAX_MDI_BUCKETS = 1024u;
	inline constexpr uint32_t INVALID_MDI_BUCKET = 0xFFFFFFFFu;
	inline constexpr uint32_t MAX_INSTANCE_BATCHES = 1024u;
	inline constexpr uint32_t INVALID_INSTANCE_BATCH = 0xFFFFFFFFu;
	inline constexpr uint32_t MAX_INSTANCED_OBJECTS = 65536u;
	inline constexpr uint32_t MAX_BINDLESS_TEXTURES = 4096u;
	inline constexpr uint32_t MAX_BINDLESS_MATERIALS = 4096u;

	namespace GpuCullFlags
	{
		inline constexpr uint32_t EnableFrustum = 1u << 0;
		inline constexpr uint32_t EnableHiZ = 1u << 1;
		inline constexpr uint32_t InvertForDebugCulled = 1u << 2;
		inline constexpr uint32_t RecordVisibilityMask = 1u << 3;
	}

	namespace GpuCullViewBits
	{
		inline constexpr uint32_t Main = 1u << 0;
		inline constexpr uint32_t WaterReflection = 1u << 1;
		inline constexpr uint32_t WaterRefraction = 1u << 2;
	}

	// std430-aligned per-object entry uploaded to the GPU cull SSBO.
	struct GpuCullObjectData
	{
		alignas(16) Matrix4 worldMatrix;
		alignas(16) Vector4 boundsMin; // xyz = local boundsMin, w = 0
		alignas(16) Vector4 boundsMax; // xyz = local boundsMax, w = 0
		uint32_t objectId = 0;
		uint32_t indexCount = 0;
		uint32_t viewMask = 0;
		uint32_t firstIndex = 0;
		int32_t	 vertexOffset = 0;
		uint32_t bucketIndex = INVALID_MDI_BUCKET;
		uint32_t bucketFirstCommand = 0;
		uint32_t instanceBatchIndex = INVALID_INSTANCE_BATCH;
		uint32_t instanceBatchFirstInstance = 0u;
		uint32_t instanceSourceIndex = 0u;
		uint32_t _pad2 = 0u;
		uint32_t _pad3 = 0u;
	};
	static_assert(offsetof(GpuCullObjectData, worldMatrix) == 0);
	static_assert(offsetof(GpuCullObjectData, boundsMin) == 64);
	static_assert(offsetof(GpuCullObjectData, boundsMax) == 80);
	static_assert(offsetof(GpuCullObjectData, objectId) == 96);
	static_assert(offsetof(GpuCullObjectData, indexCount) == 100);
	static_assert(offsetof(GpuCullObjectData, viewMask) == 104);
	static_assert(offsetof(GpuCullObjectData, firstIndex) == 108);
	static_assert(offsetof(GpuCullObjectData, vertexOffset) == 112);
	static_assert(offsetof(GpuCullObjectData, bucketIndex) == 116);
	static_assert(offsetof(GpuCullObjectData, bucketFirstCommand) == 120);
	static_assert(offsetof(GpuCullObjectData, instanceBatchIndex) == 124);
	static_assert(offsetof(GpuCullObjectData, instanceBatchFirstInstance) == 128);
	static_assert(offsetof(GpuCullObjectData, instanceSourceIndex) == 132);
	static_assert(offsetof(GpuCullObjectData, _pad2) == 136);
	static_assert(offsetof(GpuCullObjectData, _pad3) == 140);
	static_assert(sizeof(GpuCullObjectData) == 144);

	// std430-aligned per-instance transform entry indexed by gl_InstanceIndex in instanced G-Buffer shaders.
	struct InstanceData
	{
		alignas(16) Matrix4 model = Matrix4::Identity;
		alignas(16) Matrix4 prevModel = Matrix4::Identity;
	};
	static_assert(offsetof(InstanceData, model) == 0);
	static_assert(offsetof(InstanceData, prevModel) == 64);
	static_assert(sizeof(InstanceData) == 128);

	// std430-aligned per-object entry indexed by gl_BaseInstance in MDI vertex shaders.
	struct MdiObjectData
	{
		alignas(16) Matrix4 model = Matrix4::Identity;
		alignas(16) Matrix4 prevModel = Matrix4::Identity;
		uint32_t materialIndex = 0u;
		uint32_t _pad0 = 0u;
		uint32_t _pad1 = 0u;
		uint32_t _pad2 = 0u;
	};
	static_assert(offsetof(MdiObjectData, model) == 0);
	static_assert(offsetof(MdiObjectData, prevModel) == 64);
	static_assert(offsetof(MdiObjectData, materialIndex) == 128);
	static_assert(sizeof(MdiObjectData) == 144);

	// std430-aligned bindless material entry indexed by materialIndex from MdiObjectData.
	struct BindlessMaterialData
	{
		alignas(16) Vector4 baseColorFactor = Vector4(1.0f, 1.0f, 1.0f, 1.0f);
		alignas(16) Vector3 emissiveFactor = Vector3::Zero;
		float	 metallicFactor = 0.0f;
		float	 roughnessFactor = 1.0f;
		float	 alphaCutoff = 0.0f;
		uint32_t albedoTexIndex = 0u;
		uint32_t normalTexIndex = 0u;
		uint32_t metallicRoughnessTexIndex = 0u;
		uint32_t aoTexIndex = 0u;
		uint32_t _pad0 = 0u;
		uint32_t _pad1 = 0u;
	};
	static_assert(offsetof(BindlessMaterialData, baseColorFactor) == 0);
	static_assert(offsetof(BindlessMaterialData, emissiveFactor) == 16);
	static_assert(offsetof(BindlessMaterialData, metallicFactor) == 28);
	static_assert(offsetof(BindlessMaterialData, roughnessFactor) == 32);
	static_assert(offsetof(BindlessMaterialData, alphaCutoff) == 36);
	static_assert(offsetof(BindlessMaterialData, albedoTexIndex) == 40);
	static_assert(offsetof(BindlessMaterialData, normalTexIndex) == 44);
	static_assert(offsetof(BindlessMaterialData, metallicRoughnessTexIndex) == 48);
	static_assert(offsetof(BindlessMaterialData, aoTexIndex) == 52);
	static_assert(sizeof(BindlessMaterialData) == 64);

	// std140-aligned per-view uniform buffer for gpu_cull.comp.
	struct GpuCullUniformData
	{
		alignas(16) Matrix4 viewProj;
		alignas(16) Matrix4 prevViewProj;
		uint32_t objectCount = 0;
		uint32_t viewBit = GpuCullViewBits::Main;
		uint32_t hiZWidth = 1;
		uint32_t hiZHeight = 1;
		uint32_t hiZMipLevels = 1;
		uint32_t flags = 0;
		float	 depthBias = 0.00001f;
		float	 nearPlane = 0.1f;
	};
	static_assert(offsetof(GpuCullUniformData, viewProj) == 0);
	static_assert(offsetof(GpuCullUniformData, prevViewProj) == 64);
	static_assert(offsetof(GpuCullUniformData, objectCount) == 128);
	static_assert(offsetof(GpuCullUniformData, viewBit) == 132);
	static_assert(offsetof(GpuCullUniformData, hiZWidth) == 136);
	static_assert(offsetof(GpuCullUniformData, hiZHeight) == 140);
	static_assert(offsetof(GpuCullUniformData, hiZMipLevels) == 144);
	static_assert(offsetof(GpuCullUniformData, flags) == 148);
	static_assert(offsetof(GpuCullUniformData, depthBias) == 152);
	static_assert(offsetof(GpuCullUniformData, nearPlane) == 156);
	static_assert(sizeof(GpuCullUniformData) == 160);

	// Atomic counters written by gpu_cull.comp and read back after fence wait.
	struct GpuCullStats
	{
		uint32_t totalSubmitted = 0;
		uint32_t frustumCulled = 0;
		uint32_t occlusionCulled = 0;
		uint32_t visibleCount = 0;
	};
	static_assert(sizeof(GpuCullStats) == 16);
}
