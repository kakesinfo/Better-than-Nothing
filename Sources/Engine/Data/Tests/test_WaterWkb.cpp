#include <Data/Graphics/WaterWkb.hpp>
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <limits>

using namespace BetterThanNothing;

namespace
{
	// Independent closed-form inverse of q*tanh(q*h) = k0 for q > k0:
	//   h(q) = atanh(k0/q) / q
	//   dh/dq = -k0 / (q * (q^2 - k0^2)) - h / q
	//   dq/dh = 1 / (dh/dq)
	double IndependentDepthFromQ(const double k0, const double q)
	{
		return std::atanh(k0 / q) / q;
	}

	double IndependentDhDq(const double k0, const double q, const double depth)
	{
		return -k0 / (q * (q * q - k0 * k0)) - depth / q;
	}

	// Certified bounds for linear slope h(u, v) = 2 + 0.1*u + 0.2*v along
	// u in [0, 4], v = 3 (so h in [2.6, 3.0]) at k0 = 1.0:
	//
	// Complex-disk proof (Rouche + Cauchy): on |z - h0| <= R = 0.5 around any
	// h0 in [2.6, 3.0], Re(z) >= 2.1. For |w - 1| = 0.1, Re(w*z) >= 1.84 so
	// |exp(-2*w*z)| <= exp(-3.68) < 0.0253, hence |w*tanh(w*z) - w| < 0.058 < 0.1
	// = |w - 1|. By Rouche's theorem, the unique root q(z) satisfies |q(z) - 1|
	// <= 0.1 throughout the disk. Cauchy's estimate gives:
	//   |q^(n)(h)| <= n! * 0.1 / 0.5^n.
	// With h' = 0.1 and |grad(h).n| = 0.2:
	//   |d^4 q / du^4|           <= 24 * 0.1 / 0.5^4 * 0.1^4 = 3.84e-3
	//   |d^4 (0.2*dq/dh) / du^4| <= 120 * 0.1 / 0.5^5 * 0.2 * 0.1^4 = 7.68e-3.
	WaterWkb::IntegrationOptions LinearSlopeCauchyOptions(const double tolerance = 1e-11)
	{
		WaterWkb::IntegrationOptions options{};
		options.absoluteTolerance = tolerance;
		options.spatialFourthDerivativeBound = 3.84e-3;
		options.perpendicularFourthDerivativeBound = 7.68e-3;
		return options;
	}

	WaterWkb::IntegrationOptions PiecewiseConstantOptions(const std::vector<double>& breakpoints, const double tolerance = 1e-10)
	{
		WaterWkb::IntegrationOptions options{};
		options.absoluteTolerance = tolerance;
		options.spatialFourthDerivativeBound = 0.0;
		options.perpendicularFourthDerivativeBound = 0.0;
		options.breakpoints = breakpoints;
		return options;
	}
}

TEST(WaterWkbTest, DispersionMatchesConstructedIndependentRoots)
{
	for (const double expectedQ : {2.0, 1.75, 1.5, 1.25})
	{
		SCOPED_TRACE(expectedQ);
		// Construct h from the desired root of q*tanh(q*h)=1 independently
		// of the dimensionless solver.
		const double depth = IndependentDepthFromQ(1.0, expectedQ);
		const double expectedDerivative = 1.0 / IndependentDhDq(1.0, expectedQ, depth);
		WaterWkb::DispersionSample sample{};
		ASSERT_TRUE(WaterWkb::SolveDispersion(1.0, depth, sample));
		EXPECT_NEAR(sample.wavenumber, expectedQ, 2e-10);
		EXPECT_NEAR(sample.wavenumber * std::tanh(sample.wavenumber * depth), 1.0, 2e-10);
		EXPECT_NEAR(sample.derivative, expectedDerivative, 1e-10);
	}
}

TEST(WaterWkbTest, DispersionMatchesIndependentValuesAndDerivative)
{
	struct Fixture
	{
		double depth;
		double expectedQ;
		double tolerance;
	};
	for (const Fixture& fixture : {
		Fixture{1e-6, 1000.0001666667, 1e-7},
		Fixture{1.0, 1.1996786402577337, 1e-10},
		Fixture{2.0, 1.03266906948735, 1e-10},
		Fixture{10.0, 1.00000000412231, 1e-12}})
	{
		SCOPED_TRACE(fixture.depth);
		WaterWkb::DispersionSample sample{};
		ASSERT_TRUE(WaterWkb::SolveDispersion(1.0, fixture.depth, sample));
		EXPECT_NEAR(sample.wavenumber, fixture.expectedQ, fixture.tolerance);
		EXPECT_GE(sample.wavenumber, 1.0);
	}

	// Independent derivative check via the closed-form inverse h(q) = atanh(1/q)/q
	// (both analytic dh/dq and central finite differences on h(q)).
	constexpr double q1 = 1.1996786402577337;
	const double h1 = IndependentDepthFromQ(1.0, q1);
	const double analyticDqDh = 1.0 / IndependentDhDq(1.0, q1, h1);
	constexpr double eps = 1e-5;
	const double hPlus = IndependentDepthFromQ(1.0, q1 + eps);
	const double hMinus = IndependentDepthFromQ(1.0, q1 - eps);
	const double inverseFdDqDh = (2.0 * eps) / (hPlus - hMinus);

	WaterWkb::DispersionSample sample{};
	ASSERT_TRUE(WaterWkb::SolveDispersion(1.0, 1.0, sample));
	EXPECT_NEAR(sample.derivative, -0.3661220806567692, 1e-9);
	EXPECT_NEAR(sample.derivative, analyticDqDh, 1e-10);
	EXPECT_NEAR(sample.derivative, inverseFdDqDh, 1e-7);
}

TEST(WaterWkbTest, DeepWaterDerivativeRemainsNonZeroAndAccurate)
{
	// Exact reviewer reproduction: tanh(50) rounds to 1 in double, which made
	// the old 1 - tanh(y)^2 formula falsely return derivative == 0.
	const double k0 = std::ldexp(1.0, 72);
	const double depth = 50.0 / k0;
	WaterWkb::DispersionSample sample{};
	ASSERT_TRUE(WaterWkb::SolveDispersion(k0, depth, sample));
	EXPECT_NEAR(sample.wavenumber / k0, 1.0, 1e-12);
	EXPECT_NE(sample.derivative, 0.0);
	ASSERT_TRUE(std::isfinite(sample.derivative));
	EXPECT_NEAR(sample.derivative / (-3.3184186584166313), 1.0, 1e-12);

	// Verify extreme deep-water scaling where q^2 overflows double and
	// sech^2(y) underflows double, yet dq/dh = -(q*sech)^2 / denom is finite and non-zero.
	const double hugeK0 = std::ldexp(1.0, 600);
	const double hugeDepth = 500.0 / hugeK0;
	WaterWkb::DispersionSample hugeSample{};
	ASSERT_TRUE(WaterWkb::SolveDispersion(hugeK0, hugeDepth, hugeSample));
	EXPECT_NEAR(hugeSample.wavenumber / hugeK0, 1.0, 1e-12);
	EXPECT_NE(hugeSample.derivative, 0.0);
	ASSERT_TRUE(std::isfinite(hugeSample.derivative));
	const long double logExpectedMag = 2.0L * 600.0L * std::log(2.0L) + std::log(4.0L) - 1000.0L;
	const long double expectedHugeDeriv = -std::exp(logExpectedMag);
	EXPECT_NEAR(static_cast<long double>(hugeSample.derivative) / expectedHugeDeriv, 1.0L, 1e-10L);

	// Also verify where sech(y) is subnormal in 64-bit double (forcing the
	// log-space fallback on platforms where long double == double).
	const double extremeK0 = std::ldexp(1.0, 1020);
	const double extremeDepth = 730.0 / extremeK0;
	WaterWkb::DispersionSample extremeSample{};
	ASSERT_TRUE(WaterWkb::SolveDispersion(extremeK0, extremeDepth, extremeSample));
	EXPECT_NEAR(extremeSample.wavenumber / extremeK0, 1.0, 1e-12);
	EXPECT_NE(extremeSample.derivative, 0.0);
	ASSERT_TRUE(std::isfinite(extremeSample.derivative));
	const long double logExtremeMag = 2.0L * 1020.0L * std::log(2.0L) + std::log(4.0L) - 1460.0L;
	const long double expectedExtremeDeriv = -std::exp(logExtremeMag);
	EXPECT_NEAR(static_cast<long double>(extremeSample.derivative) / expectedExtremeDeriv, 1.0L, 1e-10L);
}

TEST(WaterWkbTest, TinyKappaUsesRelativeRootAccuracy)
{
	WaterWkb::DispersionSample sample{};
	ASSERT_TRUE(WaterWkb::SolveDispersion(1.0, 1e-30, sample));
	EXPECT_NEAR(sample.wavenumber / 1e15, 1.0, 1e-10);
	const double residual = sample.wavenumber * std::tanh(sample.wavenumber * 1e-30) - 1.0;
	EXPECT_NEAR(residual, 0.0, 1e-10);
	EXPECT_TRUE(std::isfinite(sample.derivative));

	const double hugeK0 = std::numeric_limits<double>::max();
	const double frequency = WaterWkb::CarrierFrequency(hugeK0);
	ASSERT_TRUE(std::isfinite(frequency));
	EXPECT_NEAR(frequency / std::sqrt(hugeK0), std::sqrt(WaterWkb::kGravity), 1e-15);
}

TEST(WaterWkbTest, SubnormalKappaDoesNotAcceptStaleRoot)
{
	const double k0 = std::numeric_limits<double>::denorm_min();
	WaterWkb::DispersionSample sample{};
	ASSERT_TRUE(WaterWkb::SolveDispersion(k0, 1.0, sample));
	// For kappa -> 0, y*tanh(y) = kappa has y = sqrt(kappa) to
	// far better than double precision. This value is an independent
	// shallow-water limit, not a root copied from the solver.
	constexpr double expectedQ = 2.2227587494850775e-162;
	EXPECT_NEAR(sample.wavenumber / expectedQ, 1.0, 1e-12);
	EXPECT_NEAR(sample.derivative / (-0.5 * expectedQ), 1.0, 1e-12);
	const long double q = static_cast<long double>(sample.wavenumber);
	const long double kappa = static_cast<long double>(k0);
	const long double residual = q * std::tanh(q) - kappa;
	EXPECT_LE(std::abs(residual), 1e-12L * kappa);

	// Product k0 * depth underflows double to 0.0, but frexp scaling keeps it normal.
	WaterWkb::DispersionSample underflowKappa{};
	ASSERT_TRUE(WaterWkb::SolveDispersion(1e-200, 1e-200, underflowKappa));
	EXPECT_NEAR(underflowKappa.wavenumber, 1.0, 1e-12);
	EXPECT_NEAR(underflowKappa.derivative / (-0.5e200), 1.0, 1e-12);
}

TEST(WaterWkbTest, InvalidDispersionInputsAreRejected)
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double infinity = std::numeric_limits<double>::infinity();
	for (const double depth : {0.0, -1.0, nan, infinity})
	{
		WaterWkb::DispersionSample sample{};
		EXPECT_FALSE(WaterWkb::SolveDispersion(1.0, depth, sample));
	}
	for (const double k0 : {0.0, -1.0, nan, infinity})
	{
		WaterWkb::DispersionSample sample{};
		EXPECT_FALSE(WaterWkb::SolveDispersion(k0, 1.0, sample));
	}
}

TEST(WaterWkbTest, SmoothFieldWithoutValidDerivativeBoundsIsRejected)
{
	auto depthField = [](const double x, const double z) {
		return WaterWkb::DepthSample{2.0 + 0.1 * x + 0.2 * z, 0.1, 0.2, true};
	};
	const double inf = std::numeric_limits<double>::infinity();

	// Default options leave both fourth-derivative bounds NaN.
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 3.0, WaterWkb::IntegrationOptions{}, depthField).valid);

	// Only spatial bound provided.
	WaterWkb::IntegrationOptions spatialOnly{};
	spatialOnly.spatialFourthDerivativeBound = 1.0;
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 3.0, spatialOnly, depthField).valid);

	// Only perpendicular bound provided.
	WaterWkb::IntegrationOptions perpOnly{};
	perpOnly.perpendicularFourthDerivativeBound = 1.0;
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 3.0, perpOnly, depthField).valid);

	// Negative or infinite bounds.
	WaterWkb::IntegrationOptions negative = LinearSlopeCauchyOptions();
	negative.spatialFourthDerivativeBound = -1e-6;
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 3.0, negative, depthField).valid);

	WaterWkb::IntegrationOptions infinite = LinearSlopeCauchyOptions();
	infinite.perpendicularFourthDerivativeBound = inf;
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 3.0, infinite, depthField).valid);

	// Zero-length ray must also fail closed when bounds are missing.
	WaterWkb::IntegrationOptions atRef{};
	atRef.referenceU = 4.0;
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 3.0, atRef, depthField).valid);
}

TEST(WaterWkbTest, DirectionalIntegralMatchesPiecewiseConstantOracle)
{
	auto depthField = [](const double x, const double) {
		// Independently constructed depths give q=2 before x=2 and q=1.25
		// afterwards for k0=1. Thus Q=2*2+3*1.25=7.75 exactly.
		const double depth = x < 2.0 ? 0.27465307216702745 : 0.87888983093448780;
		return WaterWkb::DepthSample{depth, 0.0, 0.0, true};
	};
	const WaterWkb::IntegrationOptions options = PiecewiseConstantOptions({2.0}, 1e-7);
	const WaterWkb::PhaseSample phase = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 5.0, 0.0, options, depthField);
	ASSERT_TRUE(phase.valid);
	EXPECT_NEAR(phase.spatial, 7.75, 2e-6);
	EXPECT_NEAR(phase.gradientX, 1.25, 2e-6);
	EXPECT_NEAR(phase.gradientZ, 0.0, 2e-6);
	EXPECT_GT(std::abs(phase.spatial - 6.25), 1.0); // q(endpoint)*L is not the integral.

	const double carrier = phase.spatial - 2.0 * WaterWkb::CarrierFrequency(1.0) + 0.3;
	EXPECT_NEAR(carrier, 1.7858160946536696, 2e-6);
}

TEST(WaterWkbTest, DiscontinuousFieldRequiresDeclaredBreakpoints)
{
	auto depthField = [](const double x, const double) {
		const double depth = x < 0.25 ? 0.27465307216702745 : 0.87888983093448780;
		return WaterWkb::DepthSample{depth, 0.0, 0.0, true};
	};
	// Fails closed without breakpoints or explicit smoothness bounds.
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 5.0, 0.0, WaterWkb::IntegrationOptions{}, depthField).valid);

	const WaterWkb::IntegrationOptions options = PiecewiseConstantOptions({0.25}, 1e-10);
	const WaterWkb::PhaseSample phase = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 5.0, 0.0, options, depthField);
	ASSERT_TRUE(phase.valid);
	EXPECT_NEAR(phase.spatial, 6.4375, 1e-10);
	EXPECT_NEAR(phase.gradientX, 1.25, 1e-10);
	EXPECT_DOUBLE_EQ(phase.gradientZ, 0.0);
}

TEST(WaterWkbTest, SmoothPolynomialDoesNotAliasWholeAndHalves)
{
	constexpr double r = 35.0 / 51.0;
	auto g = [&](const double t) {
		return std::pow(t, 6) - r * std::pow(t, 8);
	};
	auto dgDt = [&](const double t) {
		return 6.0 * std::pow(t, 5) - 8.0 * r * std::pow(t, 7);
	};
	auto depthField = [&](const double x, const double) {
		// Construct h so the independent root is exactly
		// q(x) = 2 + 0.5*g(x/2 - 1), with q*tanh(q*h) = 1.
		const double t = 0.5 * x - 1.0;
		const double q = 2.0 + 0.5 * g(t);
		const double depth = IndependentDepthFromQ(1.0, q);
		const double dqDx = 0.25 * dgDt(t);
		const double dhDx = IndependentDhDq(1.0, q, depth) * dqDx;
		return WaterWkb::DepthSample{depth, dhDx, 0.0, true};
	};
	// Term-by-term bound on |t| <= 1 for q(x) = 2 + 0.5*(t^6 - r*t^8), dt/dx = 0.5:
	//   |g^(4)(t)| <= 360 + 1680*r,  |q^(4)(x)| <= 0.5 * 0.5^4 * |g^(4)(t)| = |g^(4)(t)| / 32.
	WaterWkb::IntegrationOptions options{};
	options.absoluteTolerance = 1e-10;
	options.spatialFourthDerivativeBound = (360.0 + 1680.0 * r) / 32.0;
	options.perpendicularFourthDerivativeBound = 0.0; // dh/dz is identically zero.
	const WaterWkb::PhaseSample phase = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 0.0, options, depthField);
	ASSERT_TRUE(phase.valid);
	// With t=x/2-1 and dx=2*dt, Q = 8 + integral_-1^1 g(t) dt.
	// The old same-segment 3/4 comparison returned 8.141176470588233.
	constexpr double expected = 8.133208839091195;
	EXPECT_NEAR(phase.spatial, expected, 2e-8);
	EXPECT_GT(std::abs(phase.spatial - 8.141176470588233), 1e-4);
	EXPECT_NEAR(phase.gradientX, 2.0 + 0.5 * g(1.0), 1e-10);
	EXPECT_DOUBLE_EQ(phase.gradientZ, 0.0);
}

TEST(WaterWkbTest, DegreeEightTenPolynomialAliasIsCertifiedAccurately)
{
	constexpr double c = 0.45804464973056003;
	auto g = [&](const double t) {
		return std::pow(t, 8) - c * std::pow(t, 10);
	};
	auto dgDt = [&](const double t) {
		return 8.0 * std::pow(t, 7) - 10.0 * c * std::pow(t, 9);
	};
	auto depthField = [&](const double x, const double) {
		const double t = 0.5 * x - 1.0;
		const double q = 2.0 + 0.5 * g(t);
		const double depth = IndependentDepthFromQ(1.0, q);
		const double dqDx = 0.25 * dgDt(t);
		const double dhDx = IndependentDhDq(1.0, q, depth) * dqDx;
		return WaterWkb::DepthSample{depth, dhDx, 0.0, true};
	};
	// Term-by-term bound on |t| <= 1 for q(x) = 2 + 0.5*(t^8 - c*t^10), dt/dx = 0.5:
	//   |g^(4)(t)| <= 1680 + 5040*c,  |q^(4)(x)| <= |g^(4)(t)| / 32.
	WaterWkb::IntegrationOptions options{};
	options.absoluteTolerance = 1e-10;
	options.spatialFourthDerivativeBound = (1680.0 + 5040.0 * c) / 32.0;
	options.perpendicularFourthDerivativeBound = 0.0; // dh/dz is identically zero.
	const WaterWkb::PhaseSample phase = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 0.0, options, depthField);
	ASSERT_TRUE(phase.valid);
	// Exact integral: Q = 8 + 2/9 - 2*c/11 ~= 8.138941376816666.
	// The previous whole-vs-halves Gauss-4 heuristic returned ~8.13914125465429.
	constexpr double expected = 8.0 + 2.0 / 9.0 - 2.0 * c / 11.0;
	EXPECT_NEAR(phase.spatial, expected, 1e-9);
	EXPECT_GT(std::abs(phase.spatial - 8.13914125465429), 1e-4);
	EXPECT_NEAR(phase.gradientX, 2.0 + 0.5 * g(1.0), 1e-10);
	EXPECT_DOUBLE_EQ(phase.gradientZ, 0.0);
}

TEST(WaterWkbTest, DirectionalIntegralMatchesLinearSlopeAndTransverseGradient)
{
	auto depthField = [](const double x, const double z) {
		return WaterWkb::DepthSample{2.0 + 0.1 * x + 0.2 * z, 0.1, 0.2, true};
	};
	const WaterWkb::PhaseSample phase = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 3.0, LinearSlopeCauchyOptions(), depthField);
	ASSERT_TRUE(phase.valid);
	// Independent dimensional bisection + adaptive Simpson oracle values;
	// the endpoint-only approximation is deliberately excluded above.
	EXPECT_NEAR(phase.spatial, 4.02923389536675, 1e-8);
	EXPECT_NEAR(phase.gradientX, 1.00482759201126, 1e-8);
	EXPECT_NEAR(phase.gradientZ, -0.0113480875494322, 1e-8);
	EXPECT_GT(std::abs(phase.spatial - 4.01931036804503), 0.009);
}

TEST(WaterWkbTest, TransverseGradientRotatesWithDirection)
{
	constexpr double dx = 0.6;
	constexpr double dz = 0.8;
	constexpr double nx = -0.8;
	constexpr double nz = 0.6;
	auto depthField = [&](const double x, const double z) {
		const double u = dx * x + dz * z;
		const double v = nx * x + nz * z;
		return WaterWkb::DepthSample{2.0 + 0.1 * u + 0.2 * v, -0.1, 0.2, true};
	};
	// point = 4*d + 3*n = (0,5), so this is the linear-oracle ray rotated
	// into a non-axis-aligned direction.
	const WaterWkb::PhaseSample phase = WaterWkb::IntegrateDirectionalPhase(
		dx, dz, 1.0, 0.0, 5.0, LinearSlopeCauchyOptions(), depthField);
	ASSERT_TRUE(phase.valid);
	constexpr double expectedQ = 4.02923389536675;
	constexpr double expectedEndpointQ = 1.00482759201126;
	constexpr double expectedPerpendicular = -0.0113480875494322;
	EXPECT_NEAR(phase.spatial, expectedQ, 1e-8);
	EXPECT_NEAR(phase.gradientX, expectedEndpointQ * dx + expectedPerpendicular * nx, 1e-8);
	EXPECT_NEAR(phase.gradientZ, expectedEndpointQ * dz + expectedPerpendicular * nz, 1e-8);
}

TEST(WaterWkbTest, FlatDepthAndSignedRaysMatchClosedForm)
{
	auto flatDepth = [](const double, const double) {
		return WaterWkb::DepthSample{2.0, 0.0, 0.0, true};
	};
	const WaterWkb::IntegrationOptions flatOptions = PiecewiseConstantOptions({});
	constexpr double expectedQ = 1.03266906948735;
	for (const double x : {-4.0, 4.0})
	{
		const WaterWkb::PhaseSample phase = WaterWkb::IntegrateDirectionalPhase(
			1.0, 0.0, 1.0, x, 0.0, flatOptions, flatDepth);
		ASSERT_TRUE(phase.valid);
		EXPECT_NEAR(phase.spatial, x * expectedQ, 1e-9);
		EXPECT_NEAR(phase.gradientX, expectedQ, 1e-9);
		EXPECT_NEAR(phase.gradientZ, 0.0, 1e-9);
	}

	auto atReference = PiecewiseConstantOptions({});
	atReference.referenceU = 4.0;
	const WaterWkb::PhaseSample boundary = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 4.0, 0.0, atReference, flatDepth);
	ASSERT_TRUE(boundary.valid);
	EXPECT_DOUBLE_EQ(boundary.spatial, 0.0);
	EXPECT_NEAR(boundary.gradientX, expectedQ, 1e-9);
	EXPECT_DOUBLE_EQ(boundary.gradientZ, 0.0);

	// Signed sloping ray: reversing [0, 4] to [4, 0] negates both Q and Q_v.
	auto linearDepth = [](const double x, const double z) {
		return WaterWkb::DepthSample{2.0 + 0.1 * x + 0.2 * z, 0.1, 0.2, true};
	};
	auto reversedSlope = LinearSlopeCauchyOptions();
	reversedSlope.referenceU = 4.0;
	const WaterWkb::PhaseSample reversed = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 0.0, 3.0, reversedSlope, linearDepth);
	ASSERT_TRUE(reversed.valid);
	EXPECT_NEAR(reversed.spatial, -4.02923389536675, 1e-8);
	EXPECT_NEAR(reversed.gradientZ, 0.0113480875494322, 1e-8);

	// Signed ray crossing a declared breakpoint reverses Q exactly.
	auto piecewiseDepth = [](const double x, const double) {
		const double depth = x < 2.0 ? 0.27465307216702745 : 0.87888983093448780;
		return WaterWkb::DepthSample{depth, 0.0, 0.0, true};
	};
	auto reversedPiecewise = PiecewiseConstantOptions({2.0}, 1e-10);
	reversedPiecewise.referenceU = 5.0;
	const WaterWkb::PhaseSample reversedJump = WaterWkb::IntegrateDirectionalPhase(
		1.0, 0.0, 1.0, 0.0, 0.0, reversedPiecewise, piecewiseDepth);
	ASSERT_TRUE(reversedJump.valid);
	EXPECT_NEAR(reversedJump.spatial, -7.75, 1e-10);
	EXPECT_NEAR(reversedJump.gradientX, 2.0, 1e-10);
	EXPECT_DOUBLE_EQ(reversedJump.gradientZ, 0.0);
}

TEST(WaterWkbTest, InvalidSamplesAndExhaustedBudgetInvalidateWholeRay)
{
	auto options = LinearSlopeCauchyOptions();
	const auto zeroDepth = [](const double, const double) {
		return WaterWkb::DepthSample{0.0, 0.0, 0.0, true};
	};
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(1.0, 0.0, 1.0, 4.0, 0.0, options, zeroDepth).valid);

	const auto invalidDepth = [](const double, const double) {
		return WaterWkb::DepthSample{1.0, 0.0, 0.0, false};
	};
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(1.0, 0.0, 1.0, 4.0, 0.0, options, invalidDepth).valid);

	const auto nanDepth = [](const double, const double) {
		return WaterWkb::DepthSample{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0, true};
	};
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(1.0, 0.0, 1.0, 4.0, 0.0, options, nanDepth).valid);

	const auto validDepth = [](const double x, const double z) {
		return WaterWkb::DepthSample{2.0 + 0.1 * x + 0.2 * z, 0.1, 0.2, true};
	};
	options.maxEvaluations = 2;
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(1.0, 0.0, 1.0, 4.0, 3.0, options, validDepth).valid);
}

TEST(WaterWkbTest, InvalidGradientsBreakpointsAndCoordinatesFailClosed)
{
	auto options = LinearSlopeCauchyOptions();
	const auto invalidGradient = [](const double, const double) {
		return WaterWkb::DepthSample{1.0, std::numeric_limits<double>::quiet_NaN(), 0.0, true};
	};
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(1.0, 0.0, 1.0, 4.0, 0.0, options, invalidGradient).valid);

	const auto linearDepth = [](const double x, const double z) {
		return WaterWkb::DepthSample{2.0 + 0.1 * x + 0.2 * z, 0.1, 0.2, true};
	};
	auto tightBudget = LinearSlopeCauchyOptions(1e-30);
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(1.0, 0.0, 1.0, 4.0, 3.0, tightBudget, linearDepth).valid);

	auto badBreakpoint = LinearSlopeCauchyOptions();
	badBreakpoint.breakpoints = {std::numeric_limits<double>::quiet_NaN()};
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(1.0, 0.0, 1.0, 4.0, 3.0, badBreakpoint, linearDepth).valid);

	auto coordinateOptions = PiecewiseConstantOptions({});
	const auto ignoringCoordinates = [](const double, const double) {
		return WaterWkb::DepthSample{1.0, 0.0, 0.0, true};
	};
	const double huge = std::numeric_limits<double>::max();
	EXPECT_FALSE(WaterWkb::IntegrateDirectionalPhase(
		1.0, 1.0, 1.0, huge, huge, coordinateOptions, ignoringCoordinates).valid);
}

TEST(WaterWkbTest, NewCarrierHasNoSecularSpatialGradient)
{
	auto depthField = [](const double x, const double z) {
		return WaterWkb::DepthSample{2.0 + 0.1 * x + 0.2 * z, 0.1, 0.2, true};
	};
	const auto evaluate = [&](const double time) {
		return WaterWkb::EvaluateDirectionalCarrier(
			1.0, 0.0, 1.0, 4.0, 3.0, time, 0.3, LinearSlopeCauchyOptions(), depthField);
	};
	const WaterWkb::CarrierSample atZero = evaluate(0.0);
	const WaterWkb::CarrierSample atHundred = evaluate(100.0);
	ASSERT_TRUE(atZero.valid);
	ASSERT_TRUE(atHundred.valid);
	EXPECT_NEAR(atHundred.phase - atZero.phase, -100.0 * WaterWkb::CarrierFrequency(1.0), 1e-12);
	EXPECT_DOUBLE_EQ(atZero.gradientX, atHundred.gradientX);
	EXPECT_DOUBLE_EQ(atZero.gradientZ, atHundred.gradientZ);

	// Independent evaluation of the current carrier's secular term at h=3:
	// delta grad(phi) = -k0*t*c'(h)*grad(h).
	constexpr double depth = 3.0;
	constexpr double time = 100.0;
	const double tanhDepth = std::tanh(depth);
	const double sech2 = 1.0 - tanhDepth * tanhDepth;
	const double speed = std::sqrt(WaterWkb::kGravity * tanhDepth);
	const double speedDerivative = WaterWkb::kGravity * sech2 / (2.0 * speed);
	EXPECT_NEAR(-time * speedDerivative * 0.1, -0.15489013765746176, 1e-12);
	EXPECT_NEAR(-time * speedDerivative * 0.2, -0.3097802753149235, 1e-12);
}
