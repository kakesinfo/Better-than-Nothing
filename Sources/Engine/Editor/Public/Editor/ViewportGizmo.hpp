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

#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector3.hpp>
#include <cstdint>
#include <entt/entt.hpp>
#include <imgui.h>

namespace BetterThanNothing
{
	class Editor;
	struct EditorSceneSnapshot;

	enum class EGizmoMode : uint8_t
	{
		Translate = 0,
		Rotate = 1,
		Scale = 2
	};

	enum class EGizmoAxis : uint8_t
	{
		None = 0,
		X,
		Y,
		Z,
		Uniform
	};

	// --- Pure gizmo math helpers (exposed for unit testing) ---
	bool  ProjectWorldToScreen(const Vector3& worldPos, const Matrix4& viewProj, const ImVec2& vpMin, const ImVec2& vpSize, ImVec2& outScreen, float* outDepth = nullptr);
	bool  ScreenToWorldRay(const ImVec2& screenPos, const ImVec2& vpMin, const ImVec2& vpSize, const Matrix4& invViewProj, Vector3& outOrigin, Vector3& outDir);
	bool  ClosestPointOnAxisToRay(const Vector3& rayOrigin, const Vector3& rayDir, const Vector3& axisOrigin, const Vector3& axisDir, float& outAxisParam);
	bool  IntersectRayWithPlane(const Vector3& rayOrigin, const Vector3& rayDir, const Vector3& planeOrigin, const Vector3& planeNormal, Vector3& outHit);
	float DistancePointToSegment2D(const ImVec2& p, const ImVec2& a, const ImVec2& b);
	Vector3	   ComputeLocalPositionFromWorld(const Vector3& worldPos, const Matrix4& parentInvWorld);
	Quaternion ComputeLocalRotationFromWorld(const Quaternion& worldRot, const Quaternion& parentWorldRot);

	// Editor-only viewport transform gizmo and light/camera billboard renderer.
	// Drawn exclusively in Edit mode; mutates entities solely via Editor::EnqueueSceneCommand.
	class ViewportGizmo
	{
	public:
		void SetMode(const EGizmoMode mode) noexcept
		{
			if (m_mode != mode)
			{
				m_mode = mode;
				ResetInteraction();
			}
		}

		[[nodiscard]] EGizmoMode GetMode() const noexcept { return m_mode; }
		[[nodiscard]] bool		 IsDragging() const noexcept { return m_activeAxis != EGizmoAxis::None; }

		void ResetInteraction() noexcept;

		// Renders light/camera billboards and the selected entity's RGB bounding box +
		// transform gizmo inside [vpMin, vpMin + vpSize]. Returns true if the gizmo
		// or a billboard is hovered or actively consuming mouse input this frame.
		bool RenderAndInteract(
			Editor&					   editor,
			const EditorSceneSnapshot& snapshot,
			const ImVec2&			   vpMin,
			const ImVec2&			   vpSize,
			bool					   vpHovered);

	private:
		EGizmoMode	 m_mode = EGizmoMode::Translate;
		EGizmoAxis	 m_hoveredAxis = EGizmoAxis::None;
		EGizmoAxis	 m_activeAxis = EGizmoAxis::None;
		entt::entity m_dragEntity = entt::null;

		Vector3	   m_dragOriginWorld = Vector3::Zero;
		Vector3	   m_dragAxisWorld = Vector3::Right;
		float	   m_dragStartParam = 0.0f;
		Vector3	   m_dragStartLocalPos = Vector3::Zero;
		Vector3	   m_dragStartWorldPos = Vector3::Zero;
		Quaternion m_dragStartLocalRot = Quaternion::Identity;
		Quaternion m_dragStartWorldRot = Quaternion::Identity;
		Vector3	   m_dragStartLocalScale = Vector3::One;
		Matrix4	   m_dragParentInvWorld = Matrix4::Identity;
		Quaternion m_dragParentWorldRot = Quaternion::Identity;

		ImVec2	m_dragStartMousePos{};
		Vector3 m_dragStartHitDir = Vector3::Right;
		bool	m_dragUseScreenAngle = false;
		float	m_dragStartAngleRad = 0.0f;
	};
}
