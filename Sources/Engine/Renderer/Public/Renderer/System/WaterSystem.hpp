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

#include <Common/RenderSettings.hpp>
#include <Data/Graphics/WaterViewData.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>
#include <Renderer/WaterCoverage.hpp>

#include <array>
#include <cstdint>

namespace BetterThanNothing
{
	class Scene;
	struct GlobalUniformData;
	struct RenderFrameSnapshot;

	// Per-view inputs the Renderer owns and the WaterSystem needs to evaluate
	// camera submersion, planar reflection/refraction views, clip planes and
	// water uniform data.
	struct WaterViewContext
	{
		Matrix4	 viewMatrix = Matrix4::Identity;
		Matrix4	 projMatrix = Matrix4::Identity;
		Matrix4	 unjitteredViewProj = Matrix4::Identity;
		Vector3	 cameraPosition = Vector3::Zero;
		float	 elapsedTime = 0.0f;
		bool	 reflectionTargetsValid = false;
		uint32_t reflectionWidth = 0;
		uint32_t reflectionHeight = 0;
		bool	 refractionTargetsValid = false;
		uint32_t refractionWidth = 0;
		uint32_t refractionHeight = 0;
		float	 deviceMaxTessellation = 1.0f;
	};

	// Frame-ready CPU water state produced by WaterSystem. The Renderer keeps
	// only GPU buffer writes, target lifetime and pass execution.
	struct WaterFrameData
	{
		WaterCameraEvaluation camera{};

		bool	reflectionEnabled = false;
		Matrix4 reflectedView = Matrix4::Identity;
		Matrix4 reflectionProjection = Matrix4::Identity;
		Matrix4 reflectionInverseProjection = Matrix4::Identity;
		Matrix4 reflectionViewProj = Matrix4::Identity;
		Matrix4 reflectionInverseViewProj = Matrix4::Identity;
		Matrix4 reflectionCullViewProj = Matrix4::Identity;
		Vector3 reflectionCameraPosition = Vector3::Zero;

		bool refractionEnabled = false;
		bool foamHistoryValid = false;

		WaterViewData				   viewData{};
		std::array<WaterClipData, 3>   clipData{}; // 0 = main, 1 = reflection, 2 = refraction

		float waterLevel = -1.6f;
		float waterWaveScale = 1.0f;
		float waterFoamIntensity = 1.0f;
		float waterCausticsIntensity = 2.5f;
		float waterFlowStrength = 1.0f;
		float waterDetailNormalStrength = 1.0f;
		float waterSSRStrength = 1.0f;
		float waterUnderwaterFogDensity = 0.12f;
		float waterSpecularAAStrength = 1.0f;
		float waterMurkiness = 0.0f;
		float waterWindSpeed = 0.5f;
		float waterFoamPersistence = 0.85f;
		float waterFoamLifetime = 2.5f;
		float waterTessMaxFactor = 1.0f;
	};

	// Per-frame water system scheduled by the Renderer after TransformSystem,
	// CameraSystem and LightSystem, and before RenderSystem.
	//
	// Note on speculative preparation: Renderer::PrepareCpuFrame may run twice
	// for the same frame (pre-BeginFrame + retry after swapchain/resize).
	// Update() therefore computes foamHistoryValid purely from persistent
	// history without mutating it; only CommitFrame() advances history.
	class WaterSystem
	{
	public:
		const WaterFrameData& Update(const RenderFrameSnapshot& snapshot, const WaterViewContext& context);
		const WaterFrameData& Update(const Scene& scene, const RenderSettingsData& settings, const WaterViewContext& context);

		[[nodiscard]] const WaterFrameData& GetFrameData() const noexcept { return m_frameData; }

		void ApplyToGlobalUniforms(GlobalUniformData& uniforms) const noexcept;
		void BuildReflectionUniforms(const GlobalUniformData& mainUniforms, GlobalUniformData& outReflection) const noexcept;
		void BuildRefractionUniforms(const GlobalUniformData& mainUniforms, GlobalUniformData& outRefraction) const noexcept;

		void CommitFrame(const Vector3& cameraPosition, bool foamWritten) noexcept;
		void InvalidateFoamHistory() noexcept;
		void ResetHistory() noexcept;

	private:
		const WaterFrameData& UpdateInternal(const WaterSystemComponent* waterSystem, const RenderSettingsData& settings, const WaterViewContext& context);

		WaterFrameData m_frameData{};
		bool		   m_foamHistoryValid = false;
		bool		   m_hasPreviousCameraPosition = false;
		Vector3		   m_previousCameraPosition{};
		uint32_t	   m_reflectionWidth = 0;
		uint32_t	   m_reflectionHeight = 0;
		uint32_t	   m_refractionWidth = 0;
		uint32_t	   m_refractionHeight = 0;
	};
}
