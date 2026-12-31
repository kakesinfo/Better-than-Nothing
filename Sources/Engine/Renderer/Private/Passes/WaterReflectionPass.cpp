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

#include "WaterReflectionPass.hpp"

#include <Renderer/RenderSettings.hpp>
#include <RenderingDevice/RenderingDevice.hpp>
#include <ResourceManager/ResourceManager.hpp>
#include <ResourceManager/ResourceManager_Types.hpp>
#include <array>

namespace BetterThanNothing
{
	Matrix4 WaterReflectionPass::ReflectWorld(const float waterLevel) noexcept
	{
		return Matrix4::Identity.Translate(0.0f, 2.0f * waterLevel, 0.0f) * Matrix4::Identity.Scale(Vector3(1.0f, -1.0f, 1.0f));
	}

	Matrix4 WaterReflectionPass::MakeReflectedView(const Matrix4& view, const float waterLevel) noexcept
	{
		return view * ReflectWorld(waterLevel);
	}

	Matrix4 WaterReflectionPass::MakeReflectionProjection(const Matrix4& projection) noexcept
	{
		// The mirrored view has determinant -1. Flipping clip X restores the
		// original triangle winding; sampling uses the same matrix, so this only
		// changes the reflection target's parametrization.
		return Matrix4::Identity.Scale(Vector3(-1.0f, 1.0f, 1.0f)) * projection;
	}

	Vector3 WaterReflectionPass::ReflectPosition(const Vector3& position, const float waterLevel) noexcept
	{
		return Vector3(position.GetX(), 2.0f * waterLevel - position.GetY(), position.GetZ());
	}

	WaterClipData WaterReflectionPass::MakeClipPlane(const float waterLevel, const bool keepAboveWater) noexcept
	{
		// Small overlap bias prevents Gerstner troughs (reflection) and crests
		// (refraction, matching water.frag's +0.05 tolerance) from clipping
		// shoreline geometry bands.
		constexpr float kWaterClipBias = 0.05f;
		WaterClipData clip{};
		clip.plane = keepAboveWater
			? Vector4(0.0f, 1.0f, 0.0f, -(waterLevel - kWaterClipBias))
			: Vector4(0.0f, -1.0f, 0.0f, waterLevel + kWaterClipBias);
		clip.params = Vector4(1.0f, 0.0f, 0.0f, 0.0f);
		return clip;
	}

	void WaterReflectionPass::Execute(RenderPassContext& ctx)
	{
		if (!ShouldExecuteWaterOffscreenView(ctx.waterReflectionEnabled, ctx.waterStream, ctx.waterReflectionStream) ||
			!ctx.waterReflectionTargets.IsValid() ||
			!ctx.waterReflectionGlobalDescriptorSet.IsValid() || !ctx.waterReflectionDeferredDescriptorSet.IsValid() ||
			!ctx.waterReflectionSkyDescriptorSet.IsValid())
		{
			return;
		}

		RenderPassContext reflection = ctx;
		reflection.viewportWidth = ctx.waterReflectionTargets.width;
		reflection.viewportHeight = ctx.waterReflectionTargets.height;
		reflection.useMsaa = false;
		reflection.colorTarget = {};
		reflection.hdrColor = ctx.waterReflectionTargets.color;
		reflection.depthTarget = ctx.waterReflectionTargets.depth;
		reflection.gbufferAlbedo = ctx.waterReflectionTargets.gbufferAlbedo;
		reflection.gbufferNormal = ctx.waterReflectionTargets.gbufferNormal;
		reflection.gbufferMaterial = ctx.waterReflectionTargets.gbufferMaterial;
		reflection.gbufferMotion = ctx.waterReflectionTargets.gbufferMotion;
		reflection.gbufferEmissive = ctx.waterReflectionTargets.gbufferEmissive;
		reflection.prevDepthTarget = {};
		reflection.prevNormalTarget = {};
		// Clouds are main-view only (the reflection uniforms strip the
		// VolumetricCloudsEnabled flag): invalidate the cloud/froxel handles
		// inherited from the main context so the main-view dispatches skip.
		reflection.cloudRaymarchDescriptorSet = {};
		reflection.cloudReprojectDescriptorSet = {};
		reflection.cloudCompositeDescriptorSet = {};
		reflection.apFroxelDescriptorSet = {};
		reflection.cloudShadowMapDescriptorSet = {};
		reflection.globalDescriptorSet = ctx.waterReflectionGlobalDescriptorSet;
		reflection.deferredLightingDescriptorSet = ctx.waterReflectionDeferredDescriptorSet;
		reflection.skyRenderDescriptorSet = ctx.waterReflectionSkyDescriptorSet;
		reflection.opaqueStream = ctx.waterReflectionStream;
		reflection.transparentStream = ctx.waterReflectionTransparentStream;
		reflection.waterStream = nullptr;
		reflection.waterReflectionStream = nullptr;
		reflection.waterReflectionTransparentStream = nullptr;
		reflection.waterReflectionEnabled = false;
		reflection.cameraPosition = ctx.waterReflectionCameraPosition;
		reflection.unjitteredViewProj = ctx.waterReflectionViewProj;
		reflection.projection = ctx.waterReflectionProjection;
		reflection.inverseProjection = ctx.waterReflectionInverseProjection;
		reflection.inverseViewProj = ctx.waterReflectionInverseViewProj;
		reflection.previousView = ctx.waterReflectionViewProj;
		reflection.resetShadowHistory = true;
		reflection.skipAtmosphereLutUpdates = true;
		reflection.lightTilingEnabled = false; // brute-force lights; tile lists are main-view only
		reflection.lightTileCountX = (reflection.viewportWidth + 15u) / 16u;
		reflection.lightTileCountY = (reflection.viewportHeight + 15u) / 16u;

		m_gbufferPass.Execute(reflection);
		m_skyPass.Execute(reflection);
		m_deferredPass.Execute(reflection);

		// Phase 5: Simplified dedicated cloud raymarch for water reflections (RDR2 slides 71-72).
		const auto& settings = RenderSettings::Get();
		if (settings.enableClouds && settings.cloudCoverage > 0.01f &&
			ctx.waterReflectionCloudDescriptorSet.IsValid() &&
			ctx.waterReflectionCloudWrite.IsValid())
		{
			const PipelineResourceCache* reflCloudPipe = ctx.resourceManager->GetPipelineData("Clouds::WaterReflection");
			if (reflCloudPipe)
			{
				ctx.renderingDevice->ComputeBarrier();
				ctx.renderingDevice->TransitionTexture(ctx.waterReflectionTargets.depth, ImageLayout::ShaderReadOnly);
				if (ctx.waterReflectionCloudRead.IsValid())
					ctx.renderingDevice->TransitionTexture(ctx.waterReflectionCloudRead, ImageLayout::ShaderReadOnly);
				ctx.renderingDevice->TransitionTexture(ctx.waterReflectionCloudWrite, ImageLayout::General);
				ctx.renderingDevice->TransitionTexture(ctx.waterReflectionTargets.color, ImageLayout::General);

				ctx.renderingDevice->BindComputePipeline(reflCloudPipe->pipeline);
				const std::array<Handle, 2> sets = {ctx.waterReflectionGlobalDescriptorSet, ctx.waterReflectionCloudDescriptorSet};
				ctx.renderingDevice->BindComputeDescriptorSets("Clouds::WaterReflection", 0, sets, ctx.GetGlobalDynamicOffsets());

				const uint32_t gx = (reflection.viewportWidth + 7u) / 8u;
				const uint32_t gy = (reflection.viewportHeight + 7u) / 8u;
				if (gx > 0u && gy > 0u)
				{
					ctx.renderingDevice->Dispatch(gx, gy, 1u);
					ctx.renderingDevice->ComputeBarrier();
				}
			}
		}

		m_transparentPass.Execute(reflection);

		// The main deferred pass reuses the tile-light buffers and must see the
		// reflection dispatch's writes before it rebuilds its own lists.
		ctx.renderingDevice->ComputeBarrier();
		ctx.renderingDevice->TransitionTexture(ctx.waterReflectionTargets.color, ImageLayout::ShaderReadOnly);
	}
}
