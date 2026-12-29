/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace BetterThanNothing::WaterWkb
{
	inline constexpr double kGravity = 9.81;

	namespace Detail
	{
		// Cancellation-free sech^2(y) = 4*exp(-2y)/(1+exp(-2y))^2 for y >= 0.
		// Unlike 1 - tanh(y)^2, this does not collapse to zero when tanh(y)
		// rounds to 1 in deep water.
		[[nodiscard]] inline long double SechSquared(const long double y) noexcept
		{
			const long double e = std::exp(-2.0L * y);
			const long double onePlusE = 1.0L + e;
			return (4.0L * e) / (onePlusE * onePlusE);
		}

		// Accurate tanh(y)/y for y >= 0 without cancellation near y = 0.
		[[nodiscard]] inline long double Tanhc(const long double y) noexcept
		{
			if (y < 1e-4L)
			{
				const long double y2 = y * y;
				return 1.0L - y2 * (1.0L / 3.0L - y2 * (2.0L / 15.0L - y2 * (17.0L / 315.0L)));
			}
			return std::tanh(y) / y;
		}

		struct KahanSum
		{
			long double sum = 0.0L;
			long double compensation = 0.0L;

			void Add(const long double value) noexcept
			{
				const long double y = value - compensation;
				const long double t = sum + y;
				compensation = (t - sum) - y;
				sum = t;
			}
		};
	}

	struct DispersionSample
	{
		double wavenumber = 0.0;
		double derivative = 0.0; // dq/dh
	};

	[[nodiscard]] inline double CarrierFrequency(const double k0) noexcept
	{
		return std::isfinite(k0) && k0 > 0.0
			? std::sqrt(kGravity) * std::sqrt(k0)
			: std::numeric_limits<double>::quiet_NaN();
	}

	// Solve q*tanh(q*h) = k0, equivalent to omega^2 = g*q*tanh(q*h)
	// with omega^2 = g*k0. The dimensionless form y*tanh(y) = k0*h,
	// y = q*h, has a unique positive root for every finite h > 0.
	//
	// This implementation uses frexp-scaled regimes so that shallow/subnormal
	// products (including k0*h that underflow double) and deep-water roots
	// (including large k0 where q^2 overflows double) remain accurate without
	// relying on long double being wider than double.
	//
	// This reference solver deliberately rejects h <= 0 instead of hiding a
	// shoreline/domain policy inside a numerical clamp.
	[[nodiscard]] inline bool SolveDispersion(const double k0, const double depth, DispersionSample& result) noexcept
	{
		result = {};
		if (!std::isfinite(k0) || !std::isfinite(depth) || k0 <= 0.0 || depth <= 0.0)
			return false;

		int ek = 0;
		int eh = 0;
		const long double mk = std::frexp(static_cast<long double>(k0), &ek);
		const long double mh = std::frexp(static_cast<long double>(depth), &eh);
		const long double mKappa = mk * mh; // in [0.25, 1.0)
		const int eKappa = ek + eh;

		// Regime C: kappa >= 2^59. Here 1 - tanh(y) < 2*exp(-1e18), so q = k0
		// and dq/dh = 0.0 are exact to full IEEE-754 double precision.
		if (eKappa > 60)
		{
			result = {k0, 0.0};
			return true;
		}

		long double qWide = 0.0L;
		long double rootY = 0.0L;
		double q = 0.0;

		if (eKappa <= 0)
		{
			// Regime A: shallow/moderate kappa < 1.
			// Write kappa = mKappa * 2^eKappa = (s)^2 with s = sqrt(mKappa * 2^rem) * 2^eHalf,
			// which stays normal even when kappa underflows double. Solve for u = y / s:
			//   R(u) = u^2 * tanhc(s * u) - 1 = 0
			const int eHalf = -((-eKappa + 1) / 2);
			const int rem = eKappa - 2 * eHalf; // 0 or 1
			const long double sqrtMKappa = std::sqrt(std::ldexp(mKappa, rem));
			const long double s = std::ldexp(sqrtMKappa, eHalf);
			if (!std::isfinite(s) || s <= 0.0L)
				return false;

			auto residual = [s](const long double u) {
				return u * u * Detail::Tanhc(s * u) - 1.0L;
			};

			long double lo = 1.0L;
			long double hi = 2.0L;
			for (int i = 0; i < 80 && residual(hi) < 0.0L; ++i)
			{
				lo = hi;
				hi *= 2.0L;
			}
			if (!std::isfinite(lo) || !std::isfinite(hi) || hi <= lo
				|| residual(lo) > 0.0L || residual(hi) < 0.0L)
				return false;

			long double u = lo + 0.5L * (hi - lo);
			for (int iteration = 0; iteration < 100; ++iteration)
			{
				const long double value = residual(u);
				if (value == 0.0L)
				{
					lo = u;
					hi = u;
					break;
				}
				if (value > 0.0L)
					hi = u;
				else
					lo = u;
				if (hi - lo <= 1e-14L * std::abs(u))
					break;

				const long double su = s * u;
				const long double derivative = u * (Detail::Tanhc(su) + Detail::SechSquared(su));
				long double next = derivative > 0.0L
					? u - value / derivative
					: std::numeric_limits<long double>::quiet_NaN();
				if (!std::isfinite(next) || next <= lo || next >= hi || next == u)
					next = lo + 0.5L * (hi - lo);
				if (next == u)
					break;
				u = next;
			}

			const long double rootU = lo + 0.5L * (hi - lo);
			if (!std::isfinite(rootU) || rootU <= 0.0L
				|| hi - lo > 1e-12L * rootU
				|| std::abs(residual(rootU)) > 1e-12L)
				return false;

			// Exact scaled factor q = rootU * (s / depth) without intermediate underflow.
			const long double qScale = std::ldexp(sqrtMKappa / mh, eHalf - eh);
			if (!std::isfinite(qScale) || qScale <= 0.0L)
				return false;

			qWide = rootU * qScale;
			q = static_cast<double>(qWide);
			if (!std::isfinite(q) || q <= 0.0)
				return false;

			// Independently verify the converted public double value in scaled form.
			const long double convertedU = static_cast<long double>(q) / qScale;
			if (!std::isfinite(convertedU) || std::abs(residual(convertedU)) > 1e-12L)
				return false;

			rootY = s * rootU;
		}
		else
		{
			// Regime B: moderate/deep 0.5 <= kappa < 2^60.
			// Solve for u = y / kappa = q / k0 using the cancellation-free form:
			//   R(u) = (u - 1) - (2 * u * e) / (1 + e) = 0,  e = exp(-2 * kappa * u).
			const long double kappa = std::ldexp(mKappa, eKappa);
			if (!std::isfinite(kappa) || kappa <= 0.0L)
				return false;

			auto residual = [kappa](const long double u) {
				const long double e = std::exp(-2.0L * kappa * u);
				return (u - 1.0L) - (2.0L * u * e) / (1.0L + e);
			};

			long double lo = 1.0L;
			long double hi = 2.0L;
			long double rootU = 1.0L;
			if (residual(lo) != 0.0L)
			{
				for (int i = 0; i < 80 && residual(hi) < 0.0L; ++i)
				{
					lo = hi;
					hi *= 2.0L;
				}
				if (!std::isfinite(lo) || !std::isfinite(hi) || hi <= lo
					|| residual(lo) > 0.0L || residual(hi) < 0.0L)
					return false;

				long double u = lo + 0.5L * (hi - lo);
				for (int iteration = 0; iteration < 100; ++iteration)
				{
					const long double value = residual(u);
					if (value == 0.0L)
					{
						lo = u;
						hi = u;
						break;
					}
					if (value > 0.0L)
						hi = u;
					else
						lo = u;
					if (hi - lo <= 1e-14L * std::abs(u))
						break;

					const long double y = kappa * u;
					const long double derivative = std::tanh(y) + y * Detail::SechSquared(y);
					long double next = derivative > 0.0L
						? u - value / derivative
						: std::numeric_limits<long double>::quiet_NaN();
					if (!std::isfinite(next) || next <= lo || next >= hi || next == u)
						next = lo + 0.5L * (hi - lo);
					if (next == u)
						break;
					u = next;
				}

				rootU = lo + 0.5L * (hi - lo);
				if (!std::isfinite(rootU) || rootU <= 0.0L
					|| hi - lo > 1e-12L * rootU
					|| std::abs(residual(rootU)) > 1e-12L)
					return false;
			}

			qWide = static_cast<long double>(k0) * rootU;
			q = static_cast<double>(qWide);
			if (!std::isfinite(q) || q <= 0.0)
				return false;

			const long double convertedU = static_cast<long double>(q) / static_cast<long double>(k0);
			if (!std::isfinite(convertedU) || std::abs(residual(convertedU)) > 1e-12L)
				return false;

			rootY = kappa * rootU;
		}

		if (!std::isfinite(rootY) || rootY <= 0.0L)
			return false;

		// Stable dq/dh = -(q^2 * sech^2(y)) / (tanh(y) + y * sech^2(y)).
		const long double sech2 = Detail::SechSquared(rootY);
		long double dqDhWide = 0.0L;
		if (rootY < 1.0L)
		{
			// Exact scaled identity avoiding q^2/depth underflow for tiny kappa:
			//   dq/dh = -(q / h) * sech^2(y) / (tanhc(y) + sech^2(y))
			const long double denom = Detail::Tanhc(rootY) + sech2;
			dqDhWide = denom > 0.0L
				? -(qWide / static_cast<long double>(depth)) * (sech2 / denom)
				: std::numeric_limits<long double>::quiet_NaN();
		}
		else
		{
			const long double e = std::exp(-2.0L * rootY);
			const long double denom = std::tanh(rootY) + rootY * sech2;
			if (!(denom > 0.0L) || !std::isfinite(denom))
				return false;

			const long double sech = (2.0L * std::exp(-rootY)) / (1.0L + e);
			const long double qSech = qWide * sech;
			const long double minNormal = std::numeric_limits<long double>::min();
			if (sech >= minNormal && std::isfinite(qSech) && qSech > 0.0L
				&& std::isfinite(qSech * qSech) && qSech * qSech >= minNormal)
			{
				dqDhWide = -(qSech * qSech) / denom;
			}
			else
			{
				// Log-space fallback when sech or qSech^2 underflows/becomes subnormal
				// (important on platforms where long double == double) or overflows.
				const long double logMag = 2.0L * std::log(qWide) + std::log(4.0L)
					- 2.0L * rootY - 2.0L * std::log1p(e) - std::log(denom);
				dqDhWide = -std::exp(logMag);
			}
		}

		const double dqDh = static_cast<double>(dqDhWide);
		if (!std::isfinite(dqDh))
			return false;

		result = {q, dqDh};
		return true;
	}

	struct DepthSample
	{
		double depth = 0.0;
		double gradientX = 0.0;
		double gradientZ = 0.0;
		bool valid = true;
	};

	struct PhaseSample
	{
		double spatial = 0.0; // Integral Q, before boundary phase and -omega*t.
		double gradientX = 0.0;
		double gradientZ = 0.0;
		bool valid = false;
	};

	// Options for certified composite 2-point Gauss-Legendre integration.
	//
	// On each C^4 segment of length L between declared breakpoints, subdividing
	// into n uniform subintervals yields a truncation error bounded by:
	//
	//   |E| <= M4 * L^5 / (4320 * n^4)
	//
	// where M4 is an honest upper bound on |d^4 f / du^4| over that segment
	// (the 2-point Gauss-Legendre error constant on [-1, 1] is 1/135, and
	// (1/135) * (1/2)^5 = 1/4320).
	//
	// No finite sampling can certify an arbitrary black-box function without a
	// quantitative smoothness bound. Both fourth-derivative bounds therefore
	// default to NaN and fail closed unless explicitly supplied by the caller.
	struct IntegrationOptions
	{
		double referenceU = 0.0;
		// Global absolute truncation error budget for each of Q and Q_v over
		// the full ray [referenceU, endpointU]. Each segment receives a share
		// proportional to its length so the summed bounds stay within budget.
		double absoluteTolerance = 1e-9;
		int maxEvaluations = 200000;
		// Caller-supplied upper bound on |d^4/du^4 q(h(r(u)))| on every
		// C^4 segment between declared breakpoints.
		double spatialFourthDerivativeBound = std::numeric_limits<double>::quiet_NaN();
		// Caller-supplied upper bound on |d^4/du^4 (dq/dh * dot(grad h, n))|
		// on every C^4 segment between declared breakpoints.
		double perpendicularFourthDerivativeBound = std::numeric_limits<double>::quiet_NaN();
		// Ray-coordinate breakpoints for piecewise-C^4 fields (every jump or
		// cell boundary where C^4 smoothness or the M4 bound could fail).
		std::vector<double> breakpoints;
	};

	// Directional WKB reference integral on undisplaced base XZ. For unit
	// direction d and perpendicular n=(-d.z,d.x), define u=dot(d,p) and
	// v=dot(n,p). The straight ray is r(u)=u*d+v*n, integrated from
	// options.referenceU to dot(d,p):
	//
	//   Q = integral q(h(r(u))) du
	//   Q_v = integral dq/dh * dot(gradient(h),n) du
	//   grad Q = q(h(p))*d + Q_v*n.
	//
	// The boundary phase is constant on the reference plane and therefore does
	// not contribute to Q_v. Signed rays (endpoint before the reference plane)
	// are supported. Any invalid depth/gradient sample, missing/non-finite
	// derivative bound, or exhausted evaluation budget fails closed and
	// invalidates the whole result; no dry/outside-domain fallback is invented.
	template <typename DepthField>
	[[nodiscard]] inline PhaseSample IntegrateDirectionalPhase(
		double directionX,
		double directionZ,
		const double k0,
		const double pointX,
		const double pointZ,
		const IntegrationOptions& options,
		DepthField&& sampleDepth)
	{
		PhaseSample result{};
		const double directionLength = std::hypot(directionX, directionZ);
		if (!std::isfinite(directionLength) || directionLength <= 1e-12 ||
			!std::isfinite(k0) || k0 <= 0.0 ||
			!std::isfinite(pointX) || !std::isfinite(pointZ) ||
			!std::isfinite(options.referenceU) ||
			!std::isfinite(options.absoluteTolerance) || options.absoluteTolerance <= 0.0 ||
			options.maxEvaluations <= 0 ||
			!std::isfinite(options.spatialFourthDerivativeBound) || options.spatialFourthDerivativeBound < 0.0 ||
			!std::isfinite(options.perpendicularFourthDerivativeBound) || options.perpendicularFourthDerivativeBound < 0.0)
			return result;

		for (const double breakpoint : options.breakpoints)
		{
			if (!std::isfinite(breakpoint))
				return result;
		}

		directionX /= directionLength;
		directionZ /= directionLength;
		const double normalX = -directionZ;
		const double normalZ = directionX;
		const double endpointU = directionX * pointX + directionZ * pointZ;
		const double rayV = normalX * pointX + normalZ * pointZ;
		if (!std::isfinite(endpointU) || !std::isfinite(rayV))
			return result;

		const long double totalLength = std::abs(static_cast<long double>(endpointU) - static_cast<long double>(options.referenceU));
		if (!std::isfinite(totalLength))
			return result;

		int evaluations = 0;
		auto sampleAt = [&](const double u, DepthSample& sample) {
			if (evaluations >= options.maxEvaluations)
				return false;
			++evaluations;
			const double x = u * directionX + rayV * normalX;
			const double z = u * directionZ + rayV * normalZ;
			if (!std::isfinite(x) || !std::isfinite(z))
				return false;
			sample = sampleDepth(x, z);
			return sample.valid && std::isfinite(sample.depth) && sample.depth > 0.0 &&
				std::isfinite(sample.gradientX) && std::isfinite(sample.gradientZ);
		};

		DepthSample endpointDepth{};
		DispersionSample endpointDispersion{};
		if (!sampleAt(endpointU, endpointDepth) || !SolveDispersion(k0, endpointDepth.depth, endpointDispersion))
			return result;
		if (endpointU == options.referenceU)
		{
			result.spatial = 0.0;
			result.gradientX = endpointDispersion.wavenumber * directionX;
			result.gradientZ = endpointDispersion.wavenumber * directionZ;
			result.valid = true;
			return result;
		}

		std::vector<double> boundaries{options.referenceU};
		const double lowerU = std::min(options.referenceU, endpointU);
		const double upperU = std::max(options.referenceU, endpointU);
		for (const double breakpoint : options.breakpoints)
		{
			if (breakpoint > lowerU && breakpoint < upperU)
				boundaries.push_back(breakpoint);
		}
		boundaries.push_back(endpointU);
		if (endpointU < options.referenceU)
			std::sort(boundaries.begin(), boundaries.end(), [](const double a, const double b) { return a > b; });
		else
			std::sort(boundaries.begin(), boundaries.end());
		boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());

		// Each subinterval requires 2 evaluations (plus 1 endpoint evaluation already used).
		const uint64_t maxSubintervals = static_cast<uint64_t>((options.maxEvaluations - 1) / 2);
		if (maxSubintervals == 0u)
			return result;

		const long double m4Eff = std::max(
			static_cast<long double>(options.spatialFourthDerivativeBound),
			static_cast<long double>(options.perpendicularFourthDerivativeBound));
		const long double tol = static_cast<long double>(options.absoluteTolerance);
		const long double log4320 = std::log(4320.0L);

		struct PlannedSegment
		{
			double a;
			double b;
			uint64_t subintervals;
		};
		std::vector<PlannedSegment> plan;
		plan.reserve(boundaries.size() - 1u);

		uint64_t totalSubintervals = 0u;
		long double certifiedErrorSum = 0.0L;
		for (std::size_t i = 0; i + 1u < boundaries.size(); ++i)
		{
			const double a = boundaries[i];
			const double b = boundaries[i + 1u];
			const long double segmentLength = std::abs(static_cast<long double>(b) - static_cast<long double>(a));
			if (!std::isfinite(segmentLength) || segmentLength <= 0.0L)
				continue;

			uint64_t n = 1u;
			if (m4Eff > 0.0L)
			{
				// Allocate segment budget eps_j = tol * (L_j / L_total) so sum(eps_j) == tol.
				// Solve M4 * L_j^5 / (4320 * n^4) <= tol * L_j / L_total in log-space to avoid overflow:
				//   log(n) >= log(L_j) + 0.25 * (log(M4) + log(L_total) - log(4320) - log(tol))
				const long double logL = std::log(segmentLength);
				const long double logCommon = std::log(m4Eff) + std::log(totalLength) - log4320 - std::log(tol);
				const long double logRequiredN = logL + 0.25L * logCommon;
				if (!std::isfinite(logRequiredN))
					return result;
				if (logRequiredN > std::log(static_cast<long double>(maxSubintervals) + 1.0L))
					return result;

				const long double requiredN = std::exp(logRequiredN);
				if (!std::isfinite(requiredN))
					return result;
				n = std::max<uint64_t>(1u, static_cast<uint64_t>(std::ceil(requiredN)));

				// Guard against 1-ULP under-rounding in exp(logRequiredN).
				const long double rhs = 4.0L * logL + logCommon;
				while (4.0L * std::log(static_cast<long double>(n)) < rhs)
				{
					if (n >= maxSubintervals)
						return result;
					++n;
				}

				const long double segBound = std::exp(
					std::log(m4Eff) + 5.0L * logL - log4320 - 4.0L * std::log(static_cast<long double>(n)));
				if (!std::isfinite(segBound))
					return result;
				certifiedErrorSum += segBound;
			}

			if (n > maxSubintervals - totalSubintervals)
				return result;
			totalSubintervals += n;
			plan.push_back({a, b, n});
		}

		if (plan.empty() || !std::isfinite(certifiedErrorSum)
			|| certifiedErrorSum > tol * (1.0L + 1e-12L))
			return result;

		// Composite 2-point Gauss-Legendre rule in long double with Kahan summation.
		constexpr long double kInvSqrt3 = 0.577350269189625764509148780501957456L;
		Detail::KahanSum spatialSum{};
		Detail::KahanSum perpSum{};

		for (const PlannedSegment& seg : plan)
		{
			const long double aWide = static_cast<long double>(seg.a);
			const long double signedLength = static_cast<long double>(seg.b) - aWide;
			const long double nWide = static_cast<long double>(seg.subintervals);

			for (uint64_t k = 0; k < seg.subintervals; ++k)
			{
				const long double subA = aWide + (signedLength * static_cast<long double>(k)) / nWide;
				const long double subB = aWide + (signedLength * static_cast<long double>(k + 1u)) / nWide;
				const long double mid = 0.5L * (subA + subB);
				const long double halfH = 0.5L * (subB - subA);

				const double nodes[2] = {
					static_cast<double>(mid - halfH * kInvSqrt3),
					static_cast<double>(mid + halfH * kInvSqrt3)};

				for (const double uNode : nodes)
				{
					if (!std::isfinite(uNode))
						return result;
					DepthSample depth{};
					DispersionSample dispersion{};
					if (!sampleAt(uNode, depth) || !SolveDispersion(k0, depth.depth, dispersion))
						return result;
					const long double transverseGradient =
						static_cast<long double>(depth.gradientX) * normalX
						+ static_cast<long double>(depth.gradientZ) * normalZ;
					const long double spatialTerm = halfH * static_cast<long double>(dispersion.wavenumber);
					const long double perpTerm = halfH * static_cast<long double>(dispersion.derivative) * transverseGradient;
					if (!std::isfinite(spatialTerm) || !std::isfinite(perpTerm))
						return result;
					spatialSum.Add(spatialTerm);
					perpSum.Add(perpTerm);
					if (!std::isfinite(spatialSum.sum) || !std::isfinite(perpSum.sum))
						return result;
				}
			}
		}

		const long double endpointQ = static_cast<long double>(endpointDispersion.wavenumber);
		result.spatial = static_cast<double>(spatialSum.sum);
		result.gradientX = static_cast<double>(endpointQ * directionX + perpSum.sum * normalX);
		result.gradientZ = static_cast<double>(endpointQ * directionZ + perpSum.sum * normalZ);
		result.valid = std::isfinite(result.spatial) && std::isfinite(result.gradientX) && std::isfinite(result.gradientZ);
		return result;
	}

	struct CarrierSample
	{
		double phase = 0.0;
		double gradientX = 0.0;
		double gradientZ = 0.0;
		bool valid = false;
	};

	// Full reference carrier: boundaryPhase + Q - omega*time. Keeping time in
	// this wrapper makes temporal phase and spatial-gradient tests explicit.
	template <typename DepthField>
	[[nodiscard]] inline CarrierSample EvaluateDirectionalCarrier(
		double directionX,
		double directionZ,
		const double k0,
		const double pointX,
		const double pointZ,
		const double time,
		const double boundaryPhase,
		const IntegrationOptions& options,
		DepthField&& sampleDepth)
	{
		CarrierSample result{};
		if (!std::isfinite(time) || !std::isfinite(boundaryPhase))
			return result;
		const PhaseSample spatial = IntegrateDirectionalPhase(
			directionX, directionZ, k0, pointX, pointZ, options, sampleDepth);
		if (!spatial.valid)
			return result;
		const double omega = CarrierFrequency(k0);
		result.phase = spatial.spatial + boundaryPhase - omega * time;
		result.gradientX = spatial.gradientX;
		result.gradientZ = spatial.gradientZ;
		result.valid = std::isfinite(omega) && std::isfinite(result.phase) &&
			std::isfinite(result.gradientX) && std::isfinite(result.gradientZ);
		return result;
	}
}
