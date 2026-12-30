#include <Math/Matrix4.hpp>
#include <Math/Vector4.hpp>
#include <Renderer/Renderer.hpp>
#include <cmath>
#include <gtest/gtest.h>

using namespace BetterThanNothing;

TEST(HaltonJitterTest, ProducesExpectedBase2AndBase3Sequence)
{
	EXPECT_FLOAT_EQ(Renderer::Halton(1, 2), 0.5f);
	EXPECT_FLOAT_EQ(Renderer::Halton(2, 2), 0.25f);
	EXPECT_FLOAT_EQ(Renderer::Halton(3, 2), 0.75f);

	EXPECT_NEAR(Renderer::Halton(1, 3), 1.0f / 3.0f, 1e-6f);
	EXPECT_NEAR(Renderer::Halton(2, 3), 2.0f / 3.0f, 1e-6f);
	EXPECT_NEAR(Renderer::Halton(3, 3), 1.0f / 9.0f, 1e-6f);

	for (uint32_t i = 1; i <= 16; ++i)
	{
		const float hx = Renderer::Halton(i, 2);
		const float hy = Renderer::Halton(i, 3);
		EXPECT_GT(hx, 0.0f);
		EXPECT_LT(hx, 1.0f);
		EXPECT_GT(hy, 0.0f);
		EXPECT_LT(hy, 1.0f);
	}
}

TEST(HaltonJitterTest, ComputeTaaJitterNdcBoundsAndPeriod)
{
	EXPECT_FLOAT_EQ(Renderer::ComputeTaaJitterNdc(0, 0, 720).GetX(), 0.0f);
	EXPECT_FLOAT_EQ(Renderer::ComputeTaaJitterNdc(0, 1280, 0).GetY(), 0.0f);

	constexpr uint32_t width = 1280u;
	constexpr uint32_t height = 720u;
	const float		   maxNdcX = 1.0f / static_cast<float>(width);
	const float		   maxNdcY = 1.0f / static_cast<float>(height);

	for (uint32_t frame = 0; frame < 16u; ++frame)
	{
		const Vector2 j = Renderer::ComputeTaaJitterNdc(frame, width, height);
		const Vector2 jNextPeriod = Renderer::ComputeTaaJitterNdc(frame + 16u, width, height);

		EXPECT_GT(j.GetX(), -maxNdcX);
		EXPECT_LT(j.GetX(), maxNdcX);
		EXPECT_GT(j.GetY(), -maxNdcY);
		EXPECT_LT(j.GetY(), maxNdcY);

		EXPECT_FLOAT_EQ(j.GetX(), jNextPeriod.GetX());
		EXPECT_FLOAT_EQ(j.GetY(), jNextPeriod.GetY());
	}
}

TEST(HaltonJitterTest, ProjectionJitterUvShiftMatchesCompensationOffset)
{
	constexpr uint32_t width = 1280u;
	constexpr uint32_t height = 720u;
	const Matrix4	   proj = Matrix4::Perspective(1.04719755f, static_cast<float>(width) / static_cast<float>(height), 0.1f, 5000.0f);

	const Vector4 viewSamples[] = {
		Vector4(0.0f, 0.0f, -1.0f, 1.0f),
		Vector4(3.5f, -2.0f, -25.0f, 1.0f),
		Vector4(-120.0f, 80.0f, -1500.0f, 1.0f),
	};

	for (uint32_t frame = 0; frame < 16u; ++frame)
	{
		const Vector2 jitterNdc = Renderer::ComputeTaaJitterNdc(frame, width, height);
		const Matrix4 jitteredProj = Matrix4::Identity.Translate(jitterNdc.GetX(), jitterNdc.GetY(), 0.0f) * proj;

		for (const Vector4& p : viewSamples)
		{
			const Vector4 clipUnjittered = proj * p;
			const Vector4 clipJittered = jitteredProj * p;

			const float uvUnjitteredX = (clipUnjittered.GetX() / clipUnjittered.GetW()) * 0.5f + 0.5f;
			const float uvUnjitteredY = (clipUnjittered.GetY() / clipUnjittered.GetW()) * 0.5f + 0.5f;
			const float uvJitteredX = (clipJittered.GetX() / clipJittered.GetW()) * 0.5f + 0.5f;
			const float uvJitteredY = (clipJittered.GetY() / clipJittered.GetW()) * 0.5f + 0.5f;

			EXPECT_NEAR(uvJitteredX - uvUnjitteredX, jitterNdc.GetX() * 0.5f, 1e-5f);
			EXPECT_NEAR(uvJitteredY - uvUnjitteredY, jitterNdc.GetY() * 0.5f, 1e-5f);
		}
	}
}

TEST(HaltonJitterTest, HighAltitudeRayReconstructionStableUnderTaaJitter)
{
	constexpr uint32_t width = 800u;
	constexpr uint32_t height = 450u;
	const Matrix4	   proj = Matrix4::Perspective(60.0f, static_cast<float>(width) / static_cast<float>(height), 0.1f, 1000.0f);

	// Camera at 5000 m altitude pitched -15 deg down (matches issue #68 reproduction).
	const Matrix4 view = Matrix4::Identity.Rotate(15.0f, 1.0f, 0.0f, 0.0f).Translate(-38.174f, -5000.0f, -26.938f);
	const glm::mat3 invRot = glm::transpose(glm::mat3(view.Value()));

	const glm::vec2 ndcU(0.0f, -0.3f);
	const glm::mat4& pUnjit = proj.Value();
	const glm::vec3 refRay = glm::normalize(invRot * glm::vec3((ndcU.x + pUnjit[2][0]) / pUnjit[0][0], (ndcU.y + pUnjit[2][1]) / pUnjit[1][1], -1.0f));

	for (uint32_t frame = 0; frame < 16u; ++frame)
	{
		const Vector2 jitterNdc = Renderer::ComputeTaaJitterNdc(frame, width, height);
		const Matrix4 jitteredProj = Matrix4::Identity.Translate(jitterNdc.GetX(), jitterNdc.GetY(), 0.0f) * proj;
		const glm::mat4& pJit = jitteredProj.Value();

		const glm::vec2 ndcJ(ndcU.x + jitterNdc.GetX(), ndcU.y + jitterNdc.GetY());
		const glm::vec3 ray = glm::normalize(invRot * glm::vec3((ndcJ.x + pJit[2][0]) / pJit[0][0], (ndcJ.y + pJit[2][1]) / pJit[1][1], -1.0f));

		EXPECT_NEAR(ray.x, refRay.x, 1e-5f);
		EXPECT_NEAR(ray.y, refRay.y, 1e-5f);
		EXPECT_NEAR(ray.z, refRay.z, 1e-5f);
	}
}
