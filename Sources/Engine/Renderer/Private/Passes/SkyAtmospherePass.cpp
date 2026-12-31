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

#include "SkyAtmospherePass.hpp"

#include <Renderer/RenderSettings.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>
#include <cmath>

namespace BetterThanNothing
{
	void SkyAtmospherePass::EvaluateDirtyFlags(
		SkyLutDirtyState& state,
		const Vector3&	  lightDirection,
		const float		  skyLuminanceNits,
		const float		  altitudeKm,
		const float		  mieAnisotropy,
		const float		  multiScatteringFactor,
		const float		  densityScale
	)
	{
		if (state.lastDensityScale < 0.0f || std::abs(state.lastDensityScale - densityScale) > 1e-4f ||
			std::abs(state.lastMieAnisotropy - mieAnisotropy) > 1e-4f)
		{
			state.atmosphereStaticLutsDirty = true;
			state.skyIblLutsDirty = true;
			state.lastDensityScale = densityScale;
			state.lastMieAnisotropy = mieAnisotropy;
		}

		if (state.lastSkyLuminanceNits < 0.0f ||
			Vector3::Distance2(state.lastLightDirection, lightDirection) > 1e-8f ||
			std::abs(state.lastSkyLuminanceNits - skyLuminanceNits) > 1e-3f ||
			std::abs(state.lastAltitudeKm - altitudeKm) > 1e-4f ||
			std::abs(state.lastMultiScatteringFactor - multiScatteringFactor) > 1e-4f)
		{
			state.skyIblLutsDirty = true;
			state.lastLightDirection = lightDirection;
			state.lastSkyLuminanceNits = skyLuminanceNits;
			state.lastAltitudeKm = altitudeKm;
			state.lastMultiScatteringFactor = multiScatteringFactor;
		}
	}

	void SkyAtmospherePass::Execute(RenderPassContext& ctx)
	{
		if (!ctx.renderingDevice || !ctx.hdrColor.IsValid() || !ctx.skyRenderDescriptorSet.IsValid())
			return;

		const auto&		 settings = RenderSettings::Get();
		RenderingDevice* renderingDevice = ctx.renderingDevice;

		if (!ctx.skipAtmosphereLutUpdates)
		{
			EvaluateDirtyFlags(
				m_dirtyState,
				ctx.lightDirection,
				settings.skyLuminanceNits,
				settings.atmosphereAltitudeKm,
				settings.atmosphereMieAnisotropy,
				settings.atmosphereMultiScatteringFactor,
				settings.atmosphereDensityScale
			);
		}

		if (!ctx.skipAtmosphereLutUpdates && m_dirtyState.brdfLutDirty && ctx.brdfLUT.IsValid())
		{
			renderingDevice->TransitionTexture(ctx.brdfLUT, ImageLayout::General);
			const PipelineResourceCache* pipeline = ctx.resourceManager->GetPipelineData("Sky::BrdfLUT");
			renderingDevice->BindComputePipeline(pipeline->pipeline);
			const std::array<Handle, 1> sets = {ctx.skyBrdfDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("Sky::BrdfLUT", 0, sets);
			renderingDevice->Dispatch(256u / 8u, 256u / 8u, 1u);
			renderingDevice->ComputeBarrier();
			renderingDevice->TransitionTexture(ctx.brdfLUT, ImageLayout::ShaderReadOnly);
			m_dirtyState.brdfLutDirty = false;
		}

		if (!ctx.skipAtmosphereLutUpdates && m_dirtyState.atmosphereStaticLutsDirty && ctx.transmittanceLUT.IsValid() && ctx.multiScatteringLUT.IsValid())
		{
			renderingDevice->TransitionTexture(ctx.transmittanceLUT, ImageLayout::General);
			const PipelineResourceCache* transPipe = ctx.resourceManager->GetPipelineData("Sky::TransmittanceLUT");
			renderingDevice->BindComputePipeline(transPipe->pipeline);
			const std::array<Handle, 2> transSets = {ctx.globalDescriptorSet, ctx.skyTransmittanceDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("Sky::TransmittanceLUT", 0, transSets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->Dispatch(256u / 8u, 64u / 8u, 1u);
			renderingDevice->ComputeBarrier();
			renderingDevice->TransitionTexture(ctx.transmittanceLUT, ImageLayout::ShaderReadOnly);

			// Ground-irradiance LUT (Bruneton E table, issue #43): first-order
			// diffuse only, normalized units — a purely static LUT rebuilt here
			// (not on sun movement). Computed BEFORE the MS LUT, which samples
			// it for the ground-bounce term (acyclic Bruneton order).
			if (ctx.groundIrradianceLUT.IsValid() && ctx.skyGroundIrradianceDescriptorSet.IsValid())
			{
				renderingDevice->TransitionTexture(ctx.groundIrradianceLUT, ImageLayout::General);
				const PipelineResourceCache* groundIrrPipe = ctx.resourceManager->GetPipelineData("Sky::GroundIrradianceLUT");
				renderingDevice->BindComputePipeline(groundIrrPipe->pipeline);
				const std::array<Handle, 2> groundIrrSets = {ctx.globalDescriptorSet, ctx.skyGroundIrradianceDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("Sky::GroundIrradianceLUT", 0, groundIrrSets, ctx.GetGlobalDynamicOffsets());
				renderingDevice->Dispatch(1u, 1u, 1u);
				renderingDevice->ComputeBarrier();
				renderingDevice->TransitionTexture(ctx.groundIrradianceLUT, ImageLayout::ShaderReadOnly);
			}

			renderingDevice->TransitionTexture(ctx.multiScatteringLUT, ImageLayout::General);
			const PipelineResourceCache* msPipe = ctx.resourceManager->GetPipelineData("Sky::MultiScatteringLUT");
			renderingDevice->BindComputePipeline(msPipe->pipeline);
			const std::array<Handle, 2> msSets = {ctx.globalDescriptorSet, ctx.skyMultiScatteringDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("Sky::MultiScatteringLUT", 0, msSets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->Dispatch(32u / 8u, 32u / 8u, 1u);
			renderingDevice->ComputeBarrier();
			renderingDevice->TransitionTexture(ctx.multiScatteringLUT, ImageLayout::ShaderReadOnly);

			m_dirtyState.atmosphereStaticLutsDirty = false;
		}

		if (!ctx.skipAtmosphereLutUpdates && m_dirtyState.skyIblLutsDirty && ctx.skyViewLUT.IsValid() && ctx.irradianceLUT.IsValid() && ctx.prefilteredEnvLUT.IsValid())
		{
			renderingDevice->TransitionTexture(ctx.skyViewLUT, ImageLayout::General);
			const PipelineResourceCache* skyViewPipe = ctx.resourceManager->GetPipelineData("Sky::SkyViewLUT");
			renderingDevice->BindComputePipeline(skyViewPipe->pipeline);
			const std::array<Handle, 2> skyViewSets = {ctx.globalDescriptorSet, ctx.skyViewDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("Sky::SkyViewLUT", 0, skyViewSets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->Dispatch((192u + 7u) / 8u, (108u + 7u) / 8u, 1u);
			renderingDevice->ComputeBarrier();
			renderingDevice->TransitionTexture(ctx.skyViewLUT, ImageLayout::ShaderReadOnly);

			renderingDevice->TransitionTexture(ctx.irradianceLUT, ImageLayout::General);
			const PipelineResourceCache* irrPipe = ctx.resourceManager->GetPipelineData("Sky::IrradianceConvolve");
			renderingDevice->BindComputePipeline(irrPipe->pipeline);
			const std::array<Handle, 2> irrSets = {ctx.globalDescriptorSet, ctx.skyIrradianceDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("Sky::IrradianceConvolve", 0, irrSets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->Dispatch(64u / 8u, 32u / 8u, 1u);
			renderingDevice->ComputeBarrier();
			renderingDevice->TransitionTexture(ctx.irradianceLUT, ImageLayout::ShaderReadOnly);

			renderingDevice->TransitionTexture(ctx.prefilteredEnvLUT, ImageLayout::General);
			const PipelineResourceCache* prefPipe = ctx.resourceManager->GetPipelineData("Sky::PrefilterEnv");
			renderingDevice->BindComputePipeline(prefPipe->pipeline);
			const std::array<Handle, 2> prefSets = {ctx.globalDescriptorSet, ctx.skyPrefilterDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("Sky::PrefilterEnv", 0, prefSets, ctx.GetGlobalDynamicOffsets());
			renderingDevice->Dispatch(128u / 8u, 320u / 8u, 1u);
			renderingDevice->ComputeBarrier();
			renderingDevice->TransitionTexture(ctx.prefilteredEnvLUT, ImageLayout::ShaderReadOnly);

			m_dirtyState.skyIblLutsDirty = false;
		}

		// Render sky & solar disk into hdrColor where depth >= 1.0 (and write sky
		// motion vectors). Volumetric clouds moved to the dedicated cloud
		// raymarch dispatch below (issue #52 phase 1 foundations, issue #63).
		const uint32_t groupX = (ctx.viewportWidth + 7u) / 8u;
		const uint32_t groupY = (ctx.viewportHeight + 7u) / 8u;
		if (groupX > 0u && groupY > 0u)
		{
			renderingDevice->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
			renderingDevice->TransitionTexture(ctx.hdrColor, ImageLayout::General);
			renderingDevice->TransitionTexture(ctx.gbufferMotion, ImageLayout::General);

			const PipelineResourceCache* renderPipe = ctx.resourceManager->GetPipelineData("Sky::Render");
			renderingDevice->BindComputePipeline(renderPipe->pipeline);
			const std::array<Handle, 2> renderSets = {ctx.globalDescriptorSet, ctx.skyRenderDescriptorSet};
			renderingDevice->BindComputeDescriptorSets("Sky::Render", 0, renderSets, ctx.GetGlobalDynamicOffsets());

			renderingDevice->Dispatch(groupX, groupY, 1u);
			renderingDevice->ComputeBarrier();
		}

		// Phase 3: Raymarched orthographic cloud shadow map + blur mip chain (main view only).
		const bool cloudActive = settings.enableClouds && settings.cloudCoverage > 0.01f;
		if (!ctx.skipAtmosphereLutUpdates && settings.enableCloudShadowMap && cloudActive &&
			ctx.cloudShadowMap.IsValid() && ctx.cloudShadowMapDescriptorSet.IsValid() && ctx.cloudShadowMapRes > 0u)
		{
			const PipelineResourceCache* shadowPipe = ctx.resourceManager->GetPipelineData("Clouds::ShadowMap");
			if (shadowPipe)
			{
				struct CloudShadowPushConstants
				{
					uint32_t mapSizeX;
					uint32_t mapSizeY;
					uint32_t sliceOffset;
					uint32_t sliceStride;
				};
				renderingDevice->TransitionTexture(ctx.cloudShadowMap, ImageLayout::General);
				renderingDevice->BindComputePipeline(shadowPipe->pipeline);
				const std::array<Handle, 2> shadowSets = {ctx.globalDescriptorSet, ctx.cloudShadowMapDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("Clouds::ShadowMap", 0, shadowSets, ctx.GetGlobalDynamicOffsets());

				const uint32_t stride = ctx.cloudShadowFullUpdate ? 1u : 4u;
				const uint32_t offset = ctx.cloudShadowFullUpdate ? 0u : (ctx.frameIndex & 3u);
				const CloudShadowPushConstants push{ctx.cloudShadowMapRes, ctx.cloudShadowMapRes, offset, stride};
				renderingDevice->PushComputeConstants("Clouds::ShadowMap", &push, sizeof(push));

				const uint32_t sg = (ctx.cloudShadowMapRes + 7u) / 8u;
				renderingDevice->Dispatch(sg, sg, 1u);
				renderingDevice->ComputeBarrier();
			}

			// Generate 3x3 tent-blurred mip chain (mips 1..N-1).
			const PipelineResourceCache* blurPipe = ctx.resourceManager->GetPipelineData("Clouds::ShadowBlur");
			if (blurPipe && ctx.cloudShadowMapMipLevels > 1u)
			{
				struct BlurPushConstants
				{
					uint32_t srcW;
					uint32_t srcH;
					uint32_t dstW;
					uint32_t dstH;
				};
				uint32_t srcW = ctx.cloudShadowMapRes;
				uint32_t srcH = ctx.cloudShadowMapRes;
				renderingDevice->BindComputePipeline(blurPipe->pipeline);
				for (uint32_t mip = 1u; mip < ctx.cloudShadowMapMipLevels && (mip - 1u) < ctx.cloudShadowBlurDescriptorSets.size(); ++mip)
				{
					const Handle blurSet = ctx.cloudShadowBlurDescriptorSets[mip - 1u];
					if (!blurSet.IsValid())
						break;
					const uint32_t dstW = std::max(1u, srcW >> 1u);
					const uint32_t dstH = std::max(1u, srcH >> 1u);
					const std::array<Handle, 1> blurSets = {blurSet};
					renderingDevice->BindComputeDescriptorSets("Clouds::ShadowBlur", 0, blurSets);
					const BlurPushConstants blurPush{srcW, srcH, dstW, dstH};
					renderingDevice->PushComputeConstants("Clouds::ShadowBlur", &blurPush, sizeof(blurPush));
					renderingDevice->Dispatch((dstW + 7u) / 8u, (dstH + 7u) / 8u, 1u);
					renderingDevice->ComputeBarrier();
					srcW = dstW;
					srcH = dstH;
				}
			}

			renderingDevice->TransitionTexture(ctx.cloudShadowMap, ImageLayout::ShaderReadOnly);
		}

		// Phase 1: Froxel volume aerial perspective (160x90x32 3D LUT, main view only).
		if (!ctx.skipAtmosphereLutUpdates && settings.enableFroxelAP &&
			ctx.apFroxelWrite.IsValid() && ctx.apFroxelDescriptorSet.IsValid())
		{
			const PipelineResourceCache* froxelPipe = ctx.resourceManager->GetPipelineData("Sky::AerialPerspectiveFroxels");
			if (froxelPipe)
			{
				if (ctx.apFroxelRead.IsValid())
					renderingDevice->TransitionTexture(ctx.apFroxelRead, ImageLayout::ShaderReadOnly);
				renderingDevice->TransitionTexture(ctx.apFroxelWrite, ImageLayout::General);
				if (ctx.cloudShadowMap.IsValid())
					renderingDevice->TransitionTexture(ctx.cloudShadowMap, ImageLayout::ShaderReadOnly);

				renderingDevice->BindComputePipeline(froxelPipe->pipeline);
				const std::array<Handle, 2> froxelSets = {ctx.globalDescriptorSet, ctx.apFroxelDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("Sky::AerialPerspectiveFroxels", 0, froxelSets, ctx.GetGlobalDynamicOffsets());
				renderingDevice->Dispatch((160u + 7u) / 8u, (90u + 7u) / 8u, 1u);
				renderingDevice->ComputeBarrier();
				renderingDevice->TransitionTexture(ctx.apFroxelWrite, ImageLayout::ShaderReadOnly);
			}
		}

		// Dedicated half-res adaptive volumetric cloud raymarch + temporal reprojection
		// (issue #73 Phases 0, 2, 4). Main view only.
		const bool cloudDebugView = settings.debugView == EDebugViewMode::CloudDensity ||
									settings.debugView == EDebugViewMode::CloudStepCount ||
									settings.debugView == EDebugViewMode::CloudWeatherMap ||
									settings.debugView == EDebugViewMode::CloudTileCostHeatmap;
		const bool cloudViewActive = cloudActive && (settings.debugView == EDebugViewMode::Final || cloudDebugView);
		const uint32_t halfW = ctx.cloudHalfWidth > 0u ? ctx.cloudHalfWidth : std::max(1u, (ctx.viewportWidth + 1u) / 2u);
		const uint32_t halfH = ctx.cloudHalfHeight > 0u ? ctx.cloudHalfHeight : std::max(1u, (ctx.viewportHeight + 1u) / 2u);
		const uint32_t halfGroupX = (halfW + 7u) / 8u;
		const uint32_t halfGroupY = (halfH + 7u) / 8u;

		if (cloudViewActive && ctx.cloudHalfTarget.IsValid() && ctx.cloudHalfDepthTarget.IsValid() &&
			ctx.cloudRaymarchDescriptorSet.IsValid() && halfGroupX > 0u && halfGroupY > 0u)
		{
			renderingDevice->TransitionTexture(ctx.depthTarget, ImageLayout::ShaderReadOnly);
			if (ctx.hiZPyramid.IsValid())
				renderingDevice->TransitionTexture(ctx.hiZPyramid, ImageLayout::ShaderReadOnly);
			if (ctx.cloudHistoryRead.IsValid())
				renderingDevice->TransitionTexture(ctx.cloudHistoryRead, ImageLayout::ShaderReadOnly);
			renderingDevice->TransitionTexture(ctx.cloudHalfTarget, ImageLayout::General);
			renderingDevice->TransitionTexture(ctx.cloudHalfDepthTarget, ImageLayout::General);

			const PipelineResourceCache* cloudPipe = ctx.resourceManager->GetPipelineData("Clouds::Raymarch");
			if (cloudPipe)
			{
				renderingDevice->BindComputePipeline(cloudPipe->pipeline);
				const std::array<Handle, 2> cloudSets = {ctx.globalDescriptorSet, ctx.cloudRaymarchDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("Clouds::Raymarch", 0, cloudSets, ctx.GetGlobalDynamicOffsets());
				renderingDevice->Dispatch(halfGroupX, halfGroupY, 1u);
				renderingDevice->ComputeBarrier();
			}

			// Phase 2: Temporal reprojection into ping-pong history buffer.
			const PipelineResourceCache* reprojectPipe = ctx.resourceManager->GetPipelineData("Clouds::Reproject");
			if (reprojectPipe && ctx.cloudReprojectDescriptorSet.IsValid() &&
				ctx.cloudHistoryWrite.IsValid() && ctx.cloudHistoryDepthWrite.IsValid())
			{
				renderingDevice->TransitionTexture(ctx.cloudHalfTarget, ImageLayout::ShaderReadOnly);
				renderingDevice->TransitionTexture(ctx.cloudHalfDepthTarget, ImageLayout::ShaderReadOnly);
				if (ctx.cloudHistoryRead.IsValid())
					renderingDevice->TransitionTexture(ctx.cloudHistoryRead, ImageLayout::ShaderReadOnly);
				if (ctx.cloudHistoryDepthRead.IsValid())
					renderingDevice->TransitionTexture(ctx.cloudHistoryDepthRead, ImageLayout::ShaderReadOnly);
				renderingDevice->TransitionTexture(ctx.cloudHistoryWrite, ImageLayout::General);
				renderingDevice->TransitionTexture(ctx.cloudHistoryDepthWrite, ImageLayout::General);

				renderingDevice->BindComputePipeline(reprojectPipe->pipeline);
				const std::array<Handle, 2> reprojSets = {ctx.globalDescriptorSet, ctx.cloudReprojectDescriptorSet};
				renderingDevice->BindComputeDescriptorSets("Clouds::Reproject", 0, reprojSets, ctx.GetGlobalDynamicOffsets());
				renderingDevice->Dispatch(halfGroupX, halfGroupY, 1u);
				renderingDevice->ComputeBarrier();
			}
		}
	}
}
