/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <Common/ResourceId.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <RenderingDevice/DrawStream.hpp>
#include <RenderingDevice/Handle.hpp>

#include <memory>
#include <vector>

namespace BetterThanNothing
{
	class ResourceManager;
	class Scene;

	// One mesh entity collected for the TLAS. The Renderer maps meshId to a
	// BLAS handle (cache lookup + creation stay GPU-side) and packs the
	// TlasInstanceDesc from the world matrix.
	struct TlasInstanceInput
	{
		ResourceId meshId = InvalidResourceId;
		Matrix4	   worldMatrix = Matrix4::Identity;
	};

	// Per-view inputs the Renderer owns and the RenderSystem needs to collect
	// draw packets: view-projection matrices (the system builds the cull
	// frustums from them), view flags/positions and descriptor set handles.
	struct RenderViewContext
	{
		Matrix4 mainViewProj = Matrix4::Identity;		// TAA-jittered, mesh culling
		Matrix4 reflectionViewProj = Matrix4::Identity; // mirrored water view
		bool	reflectionEnabled = false;
		bool	refractionEnabled = false;
		Vector3 cameraPosition = Vector3::Zero;
		Vector3 reflectionCameraPosition = Vector3::Zero;
		float	waterCameraCoverage = 0.0f;

		Handle globalDescriptorSet{};
		Handle reflectionGlobalDescriptorSet{};
		Handle refractionGlobalDescriptorSet{};
		Handle pointLightDescriptorSet{};
		Handle waterDescriptorSet{};
		Handle forwardIblDescriptorSet{};
	};

	// Mesh/draw-stream collection system: iterates the TransformComponent +
	// MeshComponent view, applies the grass/water/alpha/heavy-mesh filtering
	// rules, culls against the main and mirrored view frustums and fills the
	// draw streams. Also collects the TLAS instance list. Owns the draw streams
	// (pure CPU packet collectors); the Renderer consumes them for pass
	// execution and keeps all GPU work (BLAS/TLAS builds, descriptor writes,
	// buffer uploads). Scheduled by the Renderer inside RenderFrame because
	// collection consumes GPU-frame context (descriptor handles and
	// swap-chain-derived view matrices).
	class RenderSystem
	{
	public:
		explicit RenderSystem(ResourceManager* resourceManager);

		void												CollectTlasInstances(Scene& scene);
		[[nodiscard]] const std::vector<TlasInstanceInput>& GetTlasInstances() const { return m_tlasInstancesScratch; }

		void BuildDrawStreams(Scene& scene, const RenderViewContext& context);

		[[nodiscard]] static bool ShouldIncludeInAccelerationStructure(const bool isGrassChunk) noexcept { return !isGrassChunk; }

		[[nodiscard]] DrawStream* GetOpaqueStream() const { return m_opaqueDrawStream.get(); }
		[[nodiscard]] DrawStream* GetTransparentStream() const { return m_transparentDrawStream.get(); }
		[[nodiscard]] DrawStream* GetTransparentBeforeWaterStream() const { return m_transparentBeforeWaterDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterStream() const { return m_waterDrawStream.get(); }
		[[nodiscard]] DrawStream* GetUnderwaterStream() const { return m_underwaterDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterReflectionStream() const { return m_waterReflectionDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterReflectionTransparentStream() const { return m_waterReflectionTransparentDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterRefractionStream() const { return m_waterRefractionDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterRefractionTransparentStream() const { return m_waterRefractionTransparentDrawStream.get(); }
		[[nodiscard]] DrawStream* GetWaterFoamStream() const { return m_waterFoamDrawStream.get(); }

	private:
		ResourceManager* m_resourceManager = nullptr;

		std::unique_ptr<DrawStream> m_opaqueDrawStream;
		std::unique_ptr<DrawStream> m_transparentDrawStream;
		std::unique_ptr<DrawStream> m_transparentBeforeWaterDrawStream;
		std::unique_ptr<DrawStream> m_waterDrawStream;
		std::unique_ptr<DrawStream> m_underwaterDrawStream;
		std::unique_ptr<DrawStream> m_waterReflectionDrawStream;
		std::unique_ptr<DrawStream> m_waterReflectionTransparentDrawStream;
		std::unique_ptr<DrawStream> m_waterRefractionDrawStream;
		std::unique_ptr<DrawStream> m_waterRefractionTransparentDrawStream;
		std::unique_ptr<DrawStream> m_waterFoamDrawStream;

		std::vector<TlasInstanceInput> m_tlasInstancesScratch;
	};
}
