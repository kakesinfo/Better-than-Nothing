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

#include "Renderer/System/WaterSystem.hpp"

#include "Passes/WaterReflectionPass.hpp"

#include <Data/Graphics/GlobalUniformData.hpp>
#include <Renderer/RenderFrameSnapshot.hpp>

#include <algorithm>
#include <cstddef>

namespace BetterThanNothing
{
	namespace
	{
		constexpr uint32_t kOffscreenDisabledFlags =
			GlobalRenderFlags::RTShadowsEnabled |
			GlobalRenderFlags::ShadowDenoiserEnabled |
			GlobalRenderFlags::TAAEnabled |
			GlobalRenderFlags::HistoryValid |
			GlobalRenderFlags::AOEnabled |
			GlobalRenderFlags::BendSSSEnabled |
			GlobalRenderFlags::VolumetricCloudsEnabled |
			GlobalRenderFlags::SunMoved |
			GlobalRenderFlags::BloomEnabled |
			GlobalRenderFlags::LightTilingEnabled |
			GlobalRenderFlags::RTLightShadowsEnabled;

		void FillWaterClipData(
			WaterClipData&				clip,
			const WaterSystemComponent* waterSystem,
			const RenderSettingsData&	settings,
			const WaterCameraEvaluation& cameraEval,
			const bool					useMainCamera) noexcept
		{
			clip.bodyCount = waterSystem != nullptr
				? static_cast<uint32_t>(std::min(waterSystem->bodies.size(), static_cast<std::size_t>(MAX_WATER_BODIES)))
				: 0u;
			clip.submersionBlendWidth = settings.waterSubmersionBlendWidth;
			clip.camera = useMainCamera
				? Vector4(cameraEval.coverage, static_cast<float>(cameraEval.bodyIndex + 1), cameraEval.staticDepth, cameraEval.surfaceY)
				: Vector4(0.0f, 0.0f, 0.0f, settings.waterLevel);
			if (waterSystem == nullptr)
				return;
			for (uint32_t i = 0; i < clip.bodyCount; ++i)
			{
				const WaterBodyDescriptor& body = waterSystem->bodies[i];
				clip.bodies[i].ellipse = Vector4(body.centerX, body.centerZ, 1.0f / std::max(body.radiusX, 1e-3f), 1.0f / std::max(body.radiusZ, 1e-3f));
				clip.bodies[i].params = Vector4(body.waterLevel, std::max(body.depth, 0.05f), body.blendMargin, std::max(body.outerRadius, 1.001f));
			}
		}
	}

	const WaterFrameData& WaterSystem::Update(const RenderFrameSnapshot& snapshot, const WaterViewContext& context)
	{
		const WaterSystemComponent* waterSystem = snapshot.waterSystem.has_value() ? &*snapshot.waterSystem : nullptr;
		const float					windAlpha = snapshot.settings.enableRenderInterpolation ? snapshot.interpolationAlpha : 1.0f;
		const Vector3				windDir = snapshot.wind.GetInterpolatedDirection(windAlpha);
		const float					windSpeedOverride = snapshot.wind.valid ? (snapshot.wind.GetInterpolatedSpeed(windAlpha) * snapshot.wind.waterMultiplier) : -1.0f;
		const float					windDirX = snapshot.wind.valid ? windDir.GetX() : WaterWaves::kDefaultDominantDirectionX;
		const float					windDirZ = snapshot.wind.valid ? windDir.GetZ() : WaterWaves::kDefaultDominantDirectionZ;
		return UpdateInternal(waterSystem, snapshot.settings, context, windSpeedOverride, windDirX, windDirZ);
	}

	const WaterFrameData& WaterSystem::UpdateInternal(
		const WaterSystemComponent* waterSystem,
		const RenderSettingsData&	settings,
		const WaterViewContext&		context,
		const float					windSpeedOverride,
		const float					windDirX,
		const float					windDirZ)
	{
		m_reflectionWidth = context.reflectionWidth;
		m_reflectionHeight = context.reflectionHeight;
		m_refractionWidth = context.refractionWidth;
		m_refractionHeight = context.refractionHeight;

		WaterFrameData out{};
		out.camera = EvaluateWaterCameraCoverage(
			context.cameraPosition,
			context.elapsedTime,
			settings.waterLevel,
			settings.waterWaveScale,
			settings.waterSubmersionBlendWidth,
			waterSystem,
			windDirX,
			windDirZ);

		const bool waterDebugAllowed = settings.debugView == EDebugViewMode::Final || settings.debugView == EDebugViewMode::CloudTransmittance;

		out.reflectionEnabled =
			waterDebugAllowed &&
			settings.enableWaterPlanarReflection &&
			settings.waterPlanarReflectionStrength > 0.001f &&
			out.camera.coverage < 0.999f &&
			context.reflectionTargetsValid;

		out.refractionEnabled =
			waterDebugAllowed &&
			settings.enableWaterRefractionTarget &&
			settings.waterRefractionTargetStrength > 0.001f &&
			out.camera.coverage < 0.999f &&
			context.refractionTargetsValid;

		out.reflectionCullViewProj = context.unjitteredViewProj;
		out.viewData.params = Vector4(
			0.0f,
			0.0f,
			static_cast<float>(std::max(1u, context.refractionWidth)),
			static_cast<float>(std::max(1u, context.refractionHeight)));

		// Main view never clips geometry. Offscreen water views use independent
		// clip UBOs because all passes are recorded before the frame is submitted.
		out.clipData[0] = WaterClipData{};
		out.clipData[1] = WaterClipData{};
		out.clipData[2] = WaterClipData{};

		if (out.reflectionEnabled)
		{
			out.reflectedView = WaterReflectionPass::MakeReflectedView(context.viewMatrix, settings.waterLevel);
			out.reflectionProjection = WaterReflectionPass::MakeReflectionProjection(context.projMatrix);
			out.reflectionInverseProjection = out.reflectionProjection.Inverted();
			out.reflectionViewProj = out.reflectionProjection * out.reflectedView;
			out.reflectionInverseViewProj = out.reflectionViewProj.Inverted();
			out.reflectionCameraPosition = WaterReflectionPass::ReflectPosition(context.cameraPosition, settings.waterLevel);
			out.reflectionCullViewProj = context.projMatrix * out.reflectedView;

			out.clipData[1] = WaterReflectionPass::MakeClipPlane(settings.waterLevel, true);

			out.viewData.reflectionViewProj = out.reflectionViewProj;
			out.viewData.params.SetX(settings.waterPlanarReflectionStrength);
		}
		else
		{
			out.reflectionCameraPosition = context.cameraPosition;
		}

		if (out.refractionEnabled)
		{
			out.clipData[2] = WaterReflectionPass::MakeClipPlane(settings.waterLevel, false);
			out.viewData.params.SetY(settings.waterRefractionTargetStrength);
		}

		FillWaterClipData(out.clipData[0], waterSystem, settings, out.camera, true);
		FillWaterClipData(out.clipData[1], waterSystem, settings, out.camera, false); // reflected view: no main-camera underwater fog
		FillWaterClipData(out.clipData[2], waterSystem, settings, out.camera, false); // refraction view: avoid fogging the target twice

		// Compute foam history validity without mutating persistent history so
		// speculative PrepareCpuFrame calls remain side-effect free.
		bool foamValid = m_foamHistoryValid;
		if (out.camera.coverage > 0.001f)
			foamValid = false; // never accumulate half-submerged foam
		if (m_hasPreviousCameraPosition && Vector3::Distance2(m_previousCameraPosition, context.cameraPosition) > 100.0f)
			foamValid = false; // camera cut/teleport: do not reproject stale foam
		out.foamHistoryValid = foamValid;

		const float deviceMaxTess = std::max(1.0f, context.deviceMaxTessellation);
		out.waterLevel = settings.waterLevel;
		out.waterWaveScale = settings.waterWaveScale;
		out.waterFoamIntensity = settings.waterFoamIntensity;
		out.waterCausticsIntensity = settings.waterCausticsIntensity;
		out.waterFlowStrength = settings.waterFlowStrength;
		out.waterDetailNormalStrength = settings.waterDetailNormalStrength;
		out.waterSSRStrength = settings.waterSSRStrength;
		out.waterUnderwaterFogDensity = settings.waterUnderwaterFogDensity;
		out.waterSpecularAAStrength = settings.waterSpecularAAStrength;
		out.waterMurkiness = settings.waterMurkiness;
		out.waterWindSpeed = windSpeedOverride >= 0.0f ? windSpeedOverride : settings.waterWindSpeed;
		out.waterFoamPersistence = settings.waterFoamPersistence;
		out.waterFoamLifetime = settings.waterFoamLifetime;
		out.waterTessMaxFactor = std::clamp(settings.waterTessMaxFactor, 1.0f, deviceMaxTess);

		m_frameData = out;
		return m_frameData;
	}

	void WaterSystem::ApplyToGlobalUniforms(GlobalUniformData& uniforms) const noexcept
	{
		uniforms.waterLevel = m_frameData.waterLevel;
		uniforms.waterWaveScale = m_frameData.waterWaveScale;
		uniforms.waterFoamIntensity = m_frameData.waterFoamIntensity;
		uniforms.waterCausticsIntensity = m_frameData.waterCausticsIntensity;
		uniforms.waterFlowStrength = m_frameData.waterFlowStrength;
		uniforms.waterDetailNormalStrength = m_frameData.waterDetailNormalStrength;
		uniforms.waterSSRStrength = m_frameData.waterSSRStrength;
		uniforms.waterUnderwaterFogDensity = m_frameData.waterUnderwaterFogDensity;
		uniforms.waterSpecularAAStrength = m_frameData.waterSpecularAAStrength;
		uniforms.waterMurkiness = m_frameData.waterMurkiness;
		uniforms.waterWindSpeed = m_frameData.waterWindSpeed;
		uniforms.waterFoamPersistence = m_frameData.waterFoamPersistence;
		uniforms.waterFoamLifetime = m_frameData.waterFoamLifetime;
		uniforms.waterTessMaxFactor = m_frameData.waterTessMaxFactor;

		if (m_frameData.foamHistoryValid)
			uniforms.flags |= GlobalRenderFlags::WaterFoamHistoryValid;
		else
			uniforms.flags &= ~GlobalRenderFlags::WaterFoamHistoryValid;
	}

	void WaterSystem::BuildReflectionUniforms(const GlobalUniformData& mainUniforms, GlobalUniformData& outReflection) const noexcept
	{
		const uint32_t tileSize = std::max(mainUniforms.tileSizePx, 1u);
		outReflection = mainUniforms;
		outReflection.view = m_frameData.reflectedView;
		outReflection.projection = m_frameData.reflectionProjection;
		outReflection.viewProj = m_frameData.reflectionViewProj;
		outReflection.invViewProj = m_frameData.reflectionInverseViewProj;
		outReflection.unjitteredViewProj = m_frameData.reflectionViewProj;
		outReflection.prevUnjitteredViewProj = m_frameData.reflectionViewProj;
		outReflection.cameraPosition = m_frameData.reflectionCameraPosition;
		outReflection.screenWidth = m_reflectionWidth;
		outReflection.screenHeight = m_reflectionHeight;
		outReflection.tileCountX = (m_reflectionWidth + tileSize - 1u) / tileSize;
		outReflection.tileCountY = (m_reflectionHeight + tileSize - 1u) / tileSize;
		outReflection.debugView = static_cast<uint32_t>(EDebugViewMode::Final);
		outReflection.flags &= ~kOffscreenDisabledFlags;
	}

	void WaterSystem::BuildRefractionUniforms(const GlobalUniformData& mainUniforms, GlobalUniformData& outRefraction) const noexcept
	{
		// Same camera as the main view, but independent uniforms allow the
		// offscreen resolution and disabled history/RT flags to differ.
		const uint32_t tileSize = std::max(mainUniforms.tileSizePx, 1u);
		outRefraction = mainUniforms;
		outRefraction.screenWidth = m_refractionWidth;
		outRefraction.screenHeight = m_refractionHeight;
		outRefraction.tileCountX = (m_refractionWidth + tileSize - 1u) / tileSize;
		outRefraction.tileCountY = (m_refractionHeight + tileSize - 1u) / tileSize;
		outRefraction.debugView = static_cast<uint32_t>(EDebugViewMode::Final);
		outRefraction.flags &= ~kOffscreenDisabledFlags;
	}

	void WaterSystem::CommitFrame(const Vector3& cameraPosition, const bool foamWritten) noexcept
	{
		m_foamHistoryValid = foamWritten ? true : m_frameData.foamHistoryValid;
		m_previousCameraPosition = cameraPosition;
		m_hasPreviousCameraPosition = true;
	}

	void WaterSystem::InvalidateFoamHistory() noexcept
	{
		m_foamHistoryValid = false;
	}

	void WaterSystem::ResetHistory() noexcept
	{
		m_foamHistoryValid = false;
		m_hasPreviousCameraPosition = false;
	}
}
