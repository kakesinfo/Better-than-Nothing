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

#include <Editor/ViewportGizmo.hpp>

#include <Editor/Editor.hpp>
#include <Editor/EditorSceneSnapshot.hpp>
#include <Scene/Scene.hpp>
#include <Scene/SceneObject_Components.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace BetterThanNothing
{
	namespace
	{
		constexpr float kPi = 3.14159265359f;
		constexpr float kRadToDeg = 180.0f / kPi;

		constexpr ImU32 kColorX = IM_COL32(239, 68, 68, 255);		// Red
		constexpr ImU32 kColorY = IM_COL32(34, 197, 94, 255);		// Green
		constexpr ImU32 kColorZ = IM_COL32(59, 130, 246, 255);		// Blue
		constexpr ImU32 kColorHover = IM_COL32(250, 204, 21, 255);	// Highlight Yellow
		constexpr ImU32 kColorUniform = IM_COL32(226, 232, 240, 255);
		constexpr ImU32 kColorCyan = IM_COL32(56, 189, 248, 255);

		constexpr size_t kMaxBillboards = 256u;
		constexpr int	 kRotateSegments = 32;

		ImU32 AxisColor(const EGizmoAxis axis, const bool highlighted)
		{
			if (highlighted)
				return kColorHover;
			switch (axis)
			{
				case EGizmoAxis::X:
					return kColorX;
				case EGizmoAxis::Y:
					return kColorY;
				case EGizmoAxis::Z:
					return kColorZ;
				case EGizmoAxis::Uniform:
					return kColorUniform;
				default:
					return IM_COL32(255, 255, 255, 255);
			}
		}

		Vector3 AxisUnitVector(const EGizmoAxis axis)
		{
			switch (axis)
			{
				case EGizmoAxis::X:
					return Vector3::Right;
				case EGizmoAxis::Y:
					return Vector3::Up;
				case EGizmoAxis::Z:
					return Vector3::Forward;
				default:
					return Vector3::Right;
			}
		}

		const char* AxisLabel(const EGizmoAxis axis)
		{
			switch (axis)
			{
				case EGizmoAxis::X:
					return "X";
				case EGizmoAxis::Y:
					return "Y";
				case EGizmoAxis::Z:
					return "Z";
				default:
					return "";
			}
		}

		Quaternion ExtractRotationNormalized(const Matrix4& mat)
		{
			Vector3	   pos{};
			Quaternion rot{};
			Vector3	   scl{};
			if (mat.Decompose(pos, rot, scl))
				return rot.Normalized();
			return Quaternion::Identity;
		}

		ImU32 Vec3ToColorU32(const Vector3& rgb, const float alpha = 1.0f)
		{
			const int r = static_cast<int>(std::clamp(rgb.GetX(), 0.0f, 1.0f) * 255.0f);
			const int g = static_cast<int>(std::clamp(rgb.GetY(), 0.0f, 1.0f) * 255.0f);
			const int b = static_cast<int>(std::clamp(rgb.GetZ(), 0.0f, 1.0f) * 255.0f);
			const int a = static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
			return IM_COL32(r, g, b, a);
		}

		float DotVec3(const Vector3& a, const Vector3& b)
		{
			return a.GetX() * b.GetX() + a.GetY() * b.GetY() + a.GetZ() * b.GetZ();
		}

		Vector3 CrossVec3(const Vector3& a, const Vector3& b)
		{
			return Vector3(
				a.GetY() * b.GetZ() - a.GetZ() * b.GetY(),
				a.GetZ() * b.GetX() - a.GetX() * b.GetZ(),
				a.GetX() * b.GetY() - a.GetY() * b.GetX());
		}

		struct BillboardCandidate
		{
			entt::entity   entity = entt::null;
			EBillboardIcon icon = EBillboardIcon::PointLight;
			Vector3		   worldPos = Vector3::Zero;
			ImU32		   tint = IM_COL32(255, 255, 255, 255);
			float		   distanceSq = 0.0f;
			ImVec2		   screenPos{};
			float		   halfSize = 16.0f;
		};
	}

	bool ProjectWorldToScreen(
		const Vector3& worldPos,
		const Matrix4& viewProj,
		const ImVec2&  vpMin,
		const ImVec2&  vpSize,
		ImVec2&		   outScreen,
		float*		   outDepth)
	{
		if (vpSize.x <= 0.0f || vpSize.y <= 0.0f)
			return false;

		const glm::vec4 clip = viewProj.Value() * glm::vec4(worldPos.GetX(), worldPos.GetY(), worldPos.GetZ(), 1.0f);
		if (clip.w <= 1e-4f)
			return false;

		const float invW = 1.0f / clip.w;
		const float ndcX = clip.x * invW;
		const float ndcY = clip.y * invW;
		const float ndcZ = clip.z * invW;

		if (ndcZ < 0.0f || ndcZ > 1.0f)
			return false;

		outScreen.x = vpMin.x + (ndcX * 0.5f + 0.5f) * vpSize.x;
		outScreen.y = vpMin.y + (ndcY * 0.5f + 0.5f) * vpSize.y;
		if (outDepth)
			*outDepth = ndcZ;
		return true;
	}

	bool ScreenToWorldRay(
		const ImVec2&  screenPos,
		const ImVec2&  vpMin,
		const ImVec2&  vpSize,
		const Matrix4& invViewProj,
		Vector3&	   outOrigin,
		Vector3&	   outDir)
	{
		if (vpSize.x <= 0.0f || vpSize.y <= 0.0f)
			return false;

		const float ndcX = ((screenPos.x - vpMin.x) / vpSize.x) * 2.0f - 1.0f;
		const float ndcY = ((screenPos.y - vpMin.y) / vpSize.y) * 2.0f - 1.0f;

		const glm::vec4 nearClip = invViewProj.Value() * glm::vec4(ndcX, ndcY, 0.0f, 1.0f);
		const glm::vec4 farClip = invViewProj.Value() * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);

		if (std::abs(nearClip.w) < 1e-6f || std::abs(farClip.w) < 1e-6f)
			return false;

		const Vector3 nearPt(nearClip.x / nearClip.w, nearClip.y / nearClip.w, nearClip.z / nearClip.w);
		const Vector3 farPt(farClip.x / farClip.w, farClip.y / farClip.w, farClip.z / farClip.w);
		const Vector3 diff = farPt - nearPt;
		const float	  lenSq = diff.SquaredMagnitude();
		if (lenSq < 1e-10f)
			return false;

		outOrigin = nearPt;
		outDir = diff * (1.0f / std::sqrt(lenSq));
		return true;
	}

	bool ClosestPointOnAxisToRay(
		const Vector3& rayOrigin,
		const Vector3& rayDir,
		const Vector3& axisOrigin,
		const Vector3& axisDir,
		float&		   outAxisParam)
	{
		const float a = DotVec3(axisDir, axisDir);
		const float b = DotVec3(axisDir, rayDir);
		const float c = DotVec3(rayDir, rayDir);
		const float denom = a * c - b * b;
		if (std::abs(denom) < 1e-5f)
			return false;

		const Vector3 w0 = axisOrigin - rayOrigin;
		const float	  d = DotVec3(axisDir, w0);
		const float	  e = DotVec3(rayDir, w0);
		outAxisParam = (b * e - c * d) / denom;
		return std::isfinite(outAxisParam);
	}

	bool IntersectRayWithPlane(
		const Vector3& rayOrigin,
		const Vector3& rayDir,
		const Vector3& planeOrigin,
		const Vector3& planeNormal,
		Vector3&	   outHit)
	{
		const float denom = DotVec3(rayDir, planeNormal);
		if (std::abs(denom) < 1e-5f)
			return false;

		const float t = DotVec3(planeOrigin - rayOrigin, planeNormal) / denom;
		if (t < 0.0f || !std::isfinite(t))
			return false;

		outHit = rayOrigin + rayDir * t;
		return true;
	}

	float DistancePointToSegment2D(const ImVec2& p, const ImVec2& a, const ImVec2& b)
	{
		const float abx = b.x - a.x;
		const float aby = b.y - a.y;
		const float lenSq = abx * abx + aby * aby;
		if (lenSq < 1e-6f)
			return std::hypot(p.x - a.x, p.y - a.y);

		const float t = std::clamp(((p.x - a.x) * abx + (p.y - a.y) * aby) / lenSq, 0.0f, 1.0f);
		return std::hypot(p.x - (a.x + abx * t), p.y - (a.y + aby * t));
	}

	Vector3 ComputeLocalPositionFromWorld(const Vector3& worldPos, const Matrix4& parentInvWorld)
	{
		return parentInvWorld.TransformPoint(worldPos);
	}

	Quaternion ComputeLocalRotationFromWorld(const Quaternion& worldRot, const Quaternion& parentWorldRot)
	{
		return (parentWorldRot.Conjugated() * worldRot).Normalized();
	}

	void ViewportGizmo::ResetInteraction() noexcept
	{
		m_hoveredAxis = EGizmoAxis::None;
		m_activeAxis = EGizmoAxis::None;
		m_dragEntity = entt::null;
	}

	bool ViewportGizmo::RenderAndInteract(
		Editor&					   editor,
		const EditorSceneSnapshot& snapshot,
		const ImVec2&			   vpMin,
		const ImVec2&			   vpSize,
		const bool				   vpHovered)
	{
		if (vpSize.x <= 1.0f || vpSize.y <= 1.0f)
		{
			ResetInteraction();
			return false;
		}

		const EditorViewportCamera& liveCam = editor.GetActiveUiViewportCamera();
		Matrix4						viewProj = Matrix4::Identity;
		Vector3						camWorldPos = Vector3::Zero;
		if (liveCam.valid)
		{
			viewProj = liveCam.viewProj;
			camWorldPos = liveCam.worldPosition;
		}
		else if (snapshot.hasCameraMatrices)
		{
			const float	  aspect = vpSize.x / vpSize.y;
			const Matrix4 proj = Matrix4::Perspective(snapshot.cameraFov, aspect, snapshot.cameraNearPlane, snapshot.cameraFarPlane);
			viewProj = proj * snapshot.cameraViewMatrix;
			camWorldPos = snapshot.cameraWorldPosition;
		}
		else
		{
			ResetInteraction();
			return false;
		}
		const Matrix4 invViewProj = viewProj.Inverted();

		ImDrawList*	   drawList = ImGui::GetWindowDrawList();
		const ImVec2   vpMax(vpMin.x + vpSize.x, vpMin.y + vpSize.y);
		const ImVec2   mousePos = ImGui::GetMousePos();
		const bool	   mouseInsideVp = vpHovered && mousePos.x >= vpMin.x && mousePos.x <= vpMax.x && mousePos.y >= vpMin.y && mousePos.y <= vpMax.y;
		const bool	   mouseClicked = mouseInsideVp && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
		const bool	   mouseDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);

		const entt::entity selectedEntity = editor.GetSelectedEntity();

		if (m_activeAxis != EGizmoAxis::None && (!mouseDown || m_dragEntity != selectedEntity))
			ResetInteraction();

		drawList->PushClipRect(vpMin, vpMax, true);

		// -----------------------------------------------------------------
		// 1. Collect and draw light / camera billboards (back-to-front)
		// -----------------------------------------------------------------
		std::vector<BillboardCandidate> billboards;
		billboards.reserve(snapshot.billboardEntityIndices.size());

		for (const size_t idx : snapshot.billboardEntityIndices)
		{
			if (idx >= snapshot.entities.size())
				continue;
			const EditorEntitySnapshot& entitySnap = snapshot.entities[idx];
			if (!entitySnap.hasTransform || entitySnap.entity == snapshot.activeCameraEntity)
				continue;

			EBillboardIcon icon = EBillboardIcon::PointLight;
			ImU32		   tint = IM_COL32(255, 255, 255, 255);
			bool		   isBillboard = false;

			if (entitySnap.hasPointLight)
			{
				icon = EBillboardIcon::PointLight;
				tint = Vec3ToColorU32(entitySnap.pointLightColor, 1.0f);
				isBillboard = true;
			}
			else if (entitySnap.hasSpotLight)
			{
				icon = EBillboardIcon::SpotLight;
				tint = Vec3ToColorU32(entitySnap.spotLightColor, 1.0f);
				isBillboard = true;
			}
			else if (entitySnap.hasDirectionalLight)
			{
				icon = EBillboardIcon::DirectionalLight;
				tint = Vec3ToColorU32(entitySnap.dirLightColor, 1.0f);
				isBillboard = true;
			}
			else if (entitySnap.hasCamera)
			{
				icon = EBillboardIcon::Camera;
				tint = kColorCyan;
				isBillboard = true;
			}

			if (!isBillboard)
				continue;

			BillboardCandidate c{};
			c.entity = entitySnap.entity;
			c.icon = icon;
			c.worldPos = entitySnap.worldMatrix.GetTranslation();
			c.tint = tint;
			const Vector3 toCam = c.worldPos - camWorldPos;
			c.distanceSq = toCam.SquaredMagnitude();
			billboards.push_back(c);
		}

		// Deterministic nearest-first sort (tie-broken by entity ID) for capping.
		std::sort(billboards.begin(), billboards.end(), [](const BillboardCandidate& a, const BillboardCandidate& b) {
			if (a.distanceSq != b.distanceSq)
				return a.distanceSq < b.distanceSq;
			return static_cast<uint32_t>(a.entity) < static_cast<uint32_t>(b.entity);
		});
		if (billboards.size() > kMaxBillboards)
			billboards.resize(kMaxBillboards);

		// Project surviving billboards and keep only visible ones.
		std::vector<BillboardCandidate> visibleBillboards;
		visibleBillboards.reserve(billboards.size());
		for (BillboardCandidate& c : billboards)
		{
			if (!ProjectWorldToScreen(c.worldPos, viewProj, vpMin, vpSize, c.screenPos))
				continue;
			const float dist = std::sqrt(std::max(c.distanceSq, 1e-4f));
			const float sizePx = std::clamp(320.0f / std::max(dist, 4.0f), 24.0f, 48.0f);
			c.halfSize = sizePx * 0.5f;
			visibleBillboards.push_back(c);
		}

		// Hit-test billboards front-to-back (only when gizmo is not dragging).
		entt::entity hoveredBillboard = entt::null;
		if (mouseInsideVp && m_activeAxis == EGizmoAxis::None)
		{
			for (const BillboardCandidate& c : visibleBillboards)
			{
				if (mousePos.x >= c.screenPos.x - c.halfSize && mousePos.x <= c.screenPos.x + c.halfSize &&
					mousePos.y >= c.screenPos.y - c.halfSize && mousePos.y <= c.screenPos.y + c.halfSize)
				{
					hoveredBillboard = c.entity;
					break;
				}
			}
		}

		// Draw billboards back-to-front so closer ones appear on top.
		for (auto it = visibleBillboards.rbegin(); it != visibleBillboards.rend(); ++it)
		{
			const BillboardCandidate& c = *it;
			const ImVec2			  bMin(c.screenPos.x - c.halfSize, c.screenPos.y - c.halfSize);
			const ImVec2			  bMax(c.screenPos.x + c.halfSize, c.screenPos.y + c.halfSize);
			const bool				  isSelected = (c.entity == selectedEntity);
			const bool				  isHovered = (c.entity == hoveredBillboard);

			if (isSelected || isHovered)
			{
				const ImU32 ringCol = isSelected ? kColorHover : kColorCyan;
				drawList->AddCircleFilled(c.screenPos, c.halfSize + 3.0f, IM_COL32(14, 18, 25, 160), 24);
				drawList->AddCircle(c.screenPos, c.halfSize + 3.0f, ringCol, 24, isSelected ? 2.2f : 1.6f);
			}

			const ImTextureID texId = editor.GetBillboardTextureId(c.icon);
			if (texId != ImTextureID_Invalid)
			{
				drawList->AddImage(texId, bMin, bMax, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), c.tint);
			}
			else
			{
				// Fallback marker if texture wasn't available.
				drawList->AddCircleFilled(c.screenPos, c.halfSize * 0.65f, c.tint, 16);
				drawList->AddCircle(c.screenPos, c.halfSize * 0.65f, IM_COL32(0, 0, 0, 200), 16, 1.5f);
			}
		}

		// -----------------------------------------------------------------
		// 2. Selected entity RGB bounding box + transform gizmo
		// -----------------------------------------------------------------
		bool gizmoConsuming = false;
		const EditorEntitySnapshot* sel = (selectedEntity != entt::null) ? snapshot.Find(selectedEntity) : nullptr;
		const bool isSystemEntity = sel && (sel->hasWind || sel->hasWaterSystem);
		const bool canGizmo = sel && sel->hasTransform && !isSystemEntity && (sel->entity != snapshot.activeCameraEntity);

		if (canGizmo)
		{
			// 2a. RGB Bounding-box outline (12 edges colored by local axis).
			const Vector3 bMin = sel->boundsMin;
			const Vector3 bMax = sel->boundsMax;
			const Vector3 localCorners[8] = {
				Vector3(bMin.GetX(), bMin.GetY(), bMin.GetZ()),
				Vector3(bMax.GetX(), bMin.GetY(), bMin.GetZ()),
				Vector3(bMin.GetX(), bMax.GetY(), bMin.GetZ()),
				Vector3(bMax.GetX(), bMax.GetY(), bMin.GetZ()),
				Vector3(bMin.GetX(), bMin.GetY(), bMax.GetZ()),
				Vector3(bMax.GetX(), bMin.GetY(), bMax.GetZ()),
				Vector3(bMin.GetX(), bMax.GetY(), bMax.GetZ()),
				Vector3(bMax.GetX(), bMax.GetY(), bMax.GetZ()),
			};

			ImVec2 screenCorners[8]{};
			bool   cornerVisible[8]{};
			for (int i = 0; i < 8; ++i)
				cornerVisible[i] = ProjectWorldToScreen(sel->worldMatrix.TransformPoint(localCorners[i]), viewProj, vpMin, vpSize, screenCorners[i]);

			struct BoxEdge
			{
				int	  a;
				int	  b;
				ImU32 color;
			};
			constexpr BoxEdge kEdges[12] = {
				// X-axis edges (red)
				{0, 1, kColorX},
				{2, 3, kColorX},
				{4, 5, kColorX},
				{6, 7, kColorX},
				// Y-axis edges (green)
				{0, 2, kColorY},
				{1, 3, kColorY},
				{4, 6, kColorY},
				{5, 7, kColorY},
				// Z-axis edges (blue)
				{0, 4, kColorZ},
				{1, 5, kColorZ},
				{2, 6, kColorZ},
				{3, 7, kColorZ},
			};

			for (const BoxEdge& e : kEdges)
			{
				if (cornerVisible[e.a] && cornerVisible[e.b])
					drawList->AddLine(screenCorners[e.a], screenCorners[e.b], e.color, 1.8f);
			}

			// 2b. Transform gizmo origin & screen-constant arm length.
			const Vector3 gizmoOrigin = sel->hasBounds
				? sel->worldMatrix.TransformPoint((bMin + bMax) * 0.5f)
				: sel->worldMatrix.GetTranslation();
			const float camDist = (gizmoOrigin - camWorldPos).Magnitude();
			const float armLen = std::clamp(camDist * 0.14f, 0.35f, 50.0f);
			const Quaternion worldRot = ExtractRotationNormalized(sel->worldMatrix);

			ImVec2 originScreen{};
			const bool originVisible = ProjectWorldToScreen(gizmoOrigin, viewProj, vpMin, vpSize, originScreen);

			constexpr EGizmoAxis kAxes[3] = {EGizmoAxis::X, EGizmoAxis::Y, EGizmoAxis::Z};
			Vector3 worldAxes[3]{};
			for (int i = 0; i < 3; ++i)
			{
				worldAxes[i] = (m_mode == EGizmoMode::Scale)
					? (worldRot * AxisUnitVector(kAxes[i])).Normalized()
					: AxisUnitVector(kAxes[i]);
			}

			// Hit-test gizmo handles when not actively dragging.
			if (m_activeAxis == EGizmoAxis::None)
			{
				m_hoveredAxis = EGizmoAxis::None;
				if (mouseInsideVp && originVisible)
				{
					float bestDist = 10.0f;
					if (m_mode == EGizmoMode::Scale)
					{
						if (std::hypot(mousePos.x - originScreen.x, mousePos.y - originScreen.y) <= 10.0f)
						{
							m_hoveredAxis = EGizmoAxis::Uniform;
							bestDist = 0.0f;
						}
					}

					if (m_mode == EGizmoMode::Translate || m_mode == EGizmoMode::Scale)
					{
						for (int i = 0; i < 3; ++i)
						{
							ImVec2 tipScreen{};
							if (!ProjectWorldToScreen(gizmoOrigin + worldAxes[i] * armLen, viewProj, vpMin, vpSize, tipScreen))
								continue;
							const float d = DistancePointToSegment2D(mousePos, originScreen, tipScreen);
							if (d < bestDist)
							{
								bestDist = d;
								m_hoveredAxis = kAxes[i];
							}
						}
					}
					else if (m_mode == EGizmoMode::Rotate)
					{
						for (int i = 0; i < 3; ++i)
						{
							const Vector3 n = worldAxes[i];
							const Vector3 ref = (std::abs(n.GetY()) < 0.9f) ? Vector3::Up : Vector3::Right;
							const Vector3 u = CrossVec3(n, ref).Normalized();
							const Vector3 v = CrossVec3(n, u).Normalized();

							ImVec2 prevPt{};
							bool   hasPrev = false;
							for (int s = 0; s <= kRotateSegments; ++s)
							{
								const float	  ang = (static_cast<float>(s) / static_cast<float>(kRotateSegments)) * (2.0f * kPi);
								const Vector3 wp = gizmoOrigin + (u * std::cos(ang) + v * std::sin(ang)) * armLen;
								ImVec2		  sp{};
								if (ProjectWorldToScreen(wp, viewProj, vpMin, vpSize, sp))
								{
									if (hasPrev)
									{
										const float d = DistancePointToSegment2D(mousePos, prevPt, sp);
										if (d < bestDist)
										{
											bestDist = d;
											m_hoveredAxis = kAxes[i];
										}
									}
									prevPt = sp;
									hasPrev = true;
								}
								else
								{
									hasPrev = false;
								}
							}
						}
					}
				}
			}

			// Start drag if user clicked a hovered gizmo handle.
			if (m_activeAxis == EGizmoAxis::None && m_hoveredAxis != EGizmoAxis::None && mouseClicked)
			{
				Vector3 rayOrigin{}, rayDir{};
				if (ScreenToWorldRay(mousePos, vpMin, vpSize, invViewProj, rayOrigin, rayDir))
				{
					m_activeAxis = m_hoveredAxis;
					m_dragEntity = sel->entity;
					m_dragOriginWorld = gizmoOrigin;
					m_dragAxisWorld = (m_activeAxis == EGizmoAxis::Uniform)
						? Vector3::Right
						: worldAxes[static_cast<int>(m_activeAxis) - 1];
					m_dragStartLocalPos = sel->position;
					m_dragStartWorldPos = sel->worldMatrix.GetTranslation();
					m_dragStartLocalRot = sel->rotation;
					m_dragStartWorldRot = worldRot;
					m_dragStartLocalScale = sel->scale;
					m_dragParentInvWorld = sel->parentWorldMatrix.Inverted();
					m_dragParentWorldRot = ExtractRotationNormalized(sel->parentWorldMatrix);
					m_dragStartMousePos = mousePos;
					m_dragStartParam = 0.0f;
					m_dragUseScreenAngle = false;

					if (m_mode == EGizmoMode::Translate || m_mode == EGizmoMode::Scale)
					{
						ClosestPointOnAxisToRay(rayOrigin, rayDir, m_dragOriginWorld, m_dragAxisWorld, m_dragStartParam);
					}
					else if (m_mode == EGizmoMode::Rotate)
					{
						Vector3 hit{};
						if (std::abs(DotVec3(rayDir, m_dragAxisWorld)) > 0.15f &&
							IntersectRayWithPlane(rayOrigin, rayDir, m_dragOriginWorld, m_dragAxisWorld, hit))
						{
							const Vector3 delta = hit - m_dragOriginWorld;
							m_dragStartHitDir = delta.SquaredMagnitude() > 1e-6f ? delta.Normalized() : Vector3::Right;
						}
						else
						{
							m_dragUseScreenAngle = true;
							m_dragStartAngleRad = std::atan2(mousePos.y - originScreen.y, mousePos.x - originScreen.x);
						}
					}
				}
			}

			// Update active drag and enqueue Scene command.
			if (m_activeAxis != EGizmoAxis::None && mouseDown)
			{
				Vector3 rayOrigin{}, rayDir{};
				if (ScreenToWorldRay(mousePos, vpMin, vpSize, invViewProj, rayOrigin, rayDir))
				{
					const entt::entity target = m_dragEntity;

					if (m_mode == EGizmoMode::Translate)
					{
						float currentParam = 0.0f;
						if (ClosestPointOnAxisToRay(rayOrigin, rayDir, m_dragOriginWorld, m_dragAxisWorld, currentParam))
						{
							const float	  delta = currentParam - m_dragStartParam;
							const Vector3 newWorldPos = m_dragStartWorldPos + m_dragAxisWorld * delta;
							const Vector3 newLocalPos = ComputeLocalPositionFromWorld(newWorldPos, m_dragParentInvWorld);
							editor.EnqueueSceneCommand([target, newLocalPos](Scene& s) {
								if (!s.GetRegistry().valid(target))
									return;
								if (auto* t = s.GetRegistry().try_get<TransformComponent>(target))
								{
									t->SetPosition(newLocalPos);
									t->ResetInterpolationHistory();
								}
								if (auto* cam = s.GetRegistry().try_get<CameraComponent>(target))
									cam->ResetInterpolationHistory();
							});
						}
					}
					else if (m_mode == EGizmoMode::Rotate)
					{
						float angleDeg = 0.0f;
						bool  validAngle = false;
						if (!m_dragUseScreenAngle)
						{
							Vector3 hit{};
							if (IntersectRayWithPlane(rayOrigin, rayDir, m_dragOriginWorld, m_dragAxisWorld, hit))
							{
								const Vector3 curVec = hit - m_dragOriginWorld;
								if (curVec.SquaredMagnitude() > 1e-6f)
								{
									const Vector3 curDir = curVec.Normalized();
									const float	  sinA = DotVec3(CrossVec3(m_dragStartHitDir, curDir), m_dragAxisWorld);
									const float	  cosA = DotVec3(m_dragStartHitDir, curDir);
									angleDeg = std::atan2(sinA, cosA) * kRadToDeg;
									validAngle = std::isfinite(angleDeg);
								}
							}
						}
						else if (originVisible)
						{
							const float curAng = std::atan2(mousePos.y - originScreen.y, mousePos.x - originScreen.x);
							angleDeg = (curAng - m_dragStartAngleRad) * kRadToDeg;
							validAngle = std::isfinite(angleDeg);
						}

						if (validAngle)
						{
							const Quaternion deltaWorldRot = Quaternion::AngleAxis(angleDeg, m_dragAxisWorld);
							const Quaternion newWorldRot = (deltaWorldRot * m_dragStartWorldRot).Normalized();
							const Quaternion newLocalRot = ComputeLocalRotationFromWorld(newWorldRot, m_dragParentWorldRot);
							editor.EnqueueSceneCommand([target, newLocalRot](Scene& s) {
								if (!s.GetRegistry().valid(target))
									return;
								if (auto* t = s.GetRegistry().try_get<TransformComponent>(target))
								{
									t->SetRotation(newLocalRot);
									t->ResetInterpolationHistory();
								}
								if (auto* cam = s.GetRegistry().try_get<CameraComponent>(target))
									cam->ResetInterpolationHistory();
							});
						}
					}
					else if (m_mode == EGizmoMode::Scale)
					{
						Vector3 newScale = m_dragStartLocalScale;
						if (m_activeAxis == EGizmoAxis::Uniform)
						{
							const float dragPx = (mousePos.x - m_dragStartMousePos.x) - (mousePos.y - m_dragStartMousePos.y);
							const float factor = std::max(0.01f, 1.0f + dragPx * 0.01f);
							newScale = Vector3(
								std::max(0.001f, m_dragStartLocalScale.GetX() * factor),
								std::max(0.001f, m_dragStartLocalScale.GetY() * factor),
								std::max(0.001f, m_dragStartLocalScale.GetZ() * factor));
						}
						else
						{
							float currentParam = 0.0f;
							if (ClosestPointOnAxisToRay(rayOrigin, rayDir, m_dragOriginWorld, m_dragAxisWorld, currentParam))
							{
								const float ratio = 1.0f + (currentParam - m_dragStartParam) / std::max(armLen, 0.01f);
								const float safeRatio = std::max(0.001f, ratio);
								if (m_activeAxis == EGizmoAxis::X)
									newScale.SetX(std::max(0.001f, m_dragStartLocalScale.GetX() * safeRatio));
								else if (m_activeAxis == EGizmoAxis::Y)
									newScale.SetY(std::max(0.001f, m_dragStartLocalScale.GetY() * safeRatio));
								else if (m_activeAxis == EGizmoAxis::Z)
									newScale.SetZ(std::max(0.001f, m_dragStartLocalScale.GetZ() * safeRatio));
							}
						}

						editor.EnqueueSceneCommand([target, newScale](Scene& s) {
							if (!s.GetRegistry().valid(target))
								return;
							if (auto* t = s.GetRegistry().try_get<TransformComponent>(target))
							{
								t->SetScale(newScale);
								t->ResetInterpolationHistory();
							}
						});
					}
				}
			}

			// Draw gizmo handles.
			if (originVisible)
			{
				const EGizmoAxis highlightAxis = (m_activeAxis != EGizmoAxis::None) ? m_activeAxis : m_hoveredAxis;

				if (m_mode == EGizmoMode::Translate || m_mode == EGizmoMode::Scale)
				{
					for (int i = 0; i < 3; ++i)
					{
						const EGizmoAxis axis = kAxes[i];
						const bool		 hl = (highlightAxis == axis);
						const ImU32		 col = AxisColor(axis, hl);

						ImVec2 tipScreen{};
						if (!ProjectWorldToScreen(gizmoOrigin + worldAxes[i] * armLen, viewProj, vpMin, vpSize, tipScreen))
							continue;

						drawList->AddLine(originScreen, tipScreen, col, hl ? 3.5f : 2.5f);

						const float dx = tipScreen.x - originScreen.x;
						const float dy = tipScreen.y - originScreen.y;
						const float len = std::hypot(dx, dy);
						if (len > 4.0f)
						{
							const float ux = dx / len;
							const float uy = dy / len;
							if (m_mode == EGizmoMode::Translate)
							{
								const float	 headLen = 12.0f;
								const float	 headW = 5.5f;
								const ImVec2 base(tipScreen.x - ux * headLen, tipScreen.y - uy * headLen);
								const ImVec2 left(base.x - uy * headW, base.y + ux * headW);
								const ImVec2 right(base.x + uy * headW, base.y - ux * headW);
								const ImVec2 tip(tipScreen.x + ux * 2.0f, tipScreen.y + uy * 2.0f);
								drawList->AddTriangleFilled(tip, left, right, col);
							}
							else
							{
								const float h = hl ? 6.0f : 4.5f;
								drawList->AddRectFilled(ImVec2(tipScreen.x - h, tipScreen.y - h), ImVec2(tipScreen.x + h, tipScreen.y + h), col);
							}

							const ImVec2 labelPos(tipScreen.x + ux * 10.0f - 4.0f, tipScreen.y + uy * 10.0f - 7.0f);
							drawList->AddText(labelPos, col, AxisLabel(axis));
						}
					}

					if (m_mode == EGizmoMode::Scale)
					{
						const bool	hl = (highlightAxis == EGizmoAxis::Uniform);
						const float h = hl ? 6.5f : 5.0f;
						const ImU32 col = AxisColor(EGizmoAxis::Uniform, hl);
						drawList->AddRectFilled(ImVec2(originScreen.x - h, originScreen.y - h), ImVec2(originScreen.x + h, originScreen.y + h), col);
					}
					else
					{
						drawList->AddCircleFilled(originScreen, 4.0f, kColorUniform, 12);
					}
				}
				else if (m_mode == EGizmoMode::Rotate)
				{
					for (int i = 0; i < 3; ++i)
					{
						const EGizmoAxis axis = kAxes[i];
						const bool		 hl = (highlightAxis == axis);
						const ImU32		 col = AxisColor(axis, hl);
						const Vector3	 n = worldAxes[i];
						const Vector3	 ref = (std::abs(n.GetY()) < 0.9f) ? Vector3::Up : Vector3::Right;
						const Vector3	 u = CrossVec3(n, ref).Normalized();
						const Vector3	 v = CrossVec3(n, u).Normalized();

						ImVec2 prevPt{};
						bool   hasPrev = false;
						for (int s = 0; s <= kRotateSegments; ++s)
						{
							const float	  ang = (static_cast<float>(s) / static_cast<float>(kRotateSegments)) * (2.0f * kPi);
							const Vector3 wp = gizmoOrigin + (u * std::cos(ang) + v * std::sin(ang)) * armLen;
							ImVec2		  sp{};
							if (ProjectWorldToScreen(wp, viewProj, vpMin, vpSize, sp))
							{
								if (hasPrev)
									drawList->AddLine(prevPt, sp, col, hl ? 3.2f : 2.0f);
								prevPt = sp;
								hasPrev = true;
							}
							else
							{
								hasPrev = false;
							}
						}
					}
				}
			}

			gizmoConsuming = (m_activeAxis != EGizmoAxis::None) || (m_hoveredAxis != EGizmoAxis::None);
		}
		else
		{
			ResetInteraction();
		}

		// Handle billboard click selection only if the gizmo did not consume the click.
		if (!gizmoConsuming && hoveredBillboard != entt::null && mouseClicked)
		{
			editor.SetSelectedEntity(hoveredBillboard);
		}

		drawList->PopClipRect();

		return gizmoConsuming || (hoveredBillboard != entt::null);
	}
}
