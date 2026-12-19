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

#include "Math/Frustum.hpp"
#include <gtest/gtest.h>

using namespace BetterThanNothing;

namespace
{
	// Identity view: camera at the origin looking down -Z, 90 degree FOV.
	Frustum MakeTestFrustum()
	{
		const Matrix4 proj = Matrix4::Perspective(90.0f, 1.0f, 0.1f, 100.0f);
		return Frustum::FromViewProjection(proj);
	}
}

TEST(Frustum, IntersectsSphere_InsideFrustum)
{
	const Frustum frustum = MakeTestFrustum();
	EXPECT_TRUE(frustum.IntersectsSphere(Vector3(0.0f, 0.0f, -10.0f), 1.0f));
}

TEST(Frustum, IntersectsSphere_FullyOutsideSidePlane)
{
	const Frustum frustum = MakeTestFrustum();
	// At z = -10 a 90 degree FOV only spans x in [-10, 10].
	EXPECT_FALSE(frustum.IntersectsSphere(Vector3(100.0f, 0.0f, -10.0f), 1.0f));
}

TEST(Frustum, IntersectsSphere_TouchingBoundaryIsKept)
{
	const Frustum frustum = MakeTestFrustum();
	// Sphere centered on the right plane at z = -10 (plane at x = 10): the sphere
	// intersects the frustum and must be kept to avoid popping.
	EXPECT_TRUE(frustum.IntersectsSphere(Vector3(10.0f, 0.0f, -10.0f), 1.0f));
	EXPECT_TRUE(frustum.IntersectsSphere(Vector3(10.5f, 0.0f, -10.0f), 1.0f));
}

TEST(Frustum, IntersectsSphere_FullyOutsideBoundaryIsCulled)
{
	const Frustum frustum = MakeTestFrustum();
	EXPECT_FALSE(frustum.IntersectsSphere(Vector3(12.0f, 0.0f, -10.0f), 1.0f));
}

TEST(Frustum, IntersectsSphere_BehindNearPlane)
{
	const Frustum frustum = MakeTestFrustum();
	EXPECT_FALSE(frustum.IntersectsSphere(Vector3(0.0f, 0.0f, 5.0f), 1.0f));
	// Huge sphere reaching into the frustum from behind the camera is kept.
	EXPECT_TRUE(frustum.IntersectsSphere(Vector3(0.0f, 0.0f, 5.0f), 100.0f));
}

TEST(Frustum, IntersectsSphere_BeyondFarPlane)
{
	const Frustum frustum = MakeTestFrustum();
	EXPECT_FALSE(frustum.IntersectsSphere(Vector3(0.0f, 0.0f, -500.0f), 1.0f));
}
