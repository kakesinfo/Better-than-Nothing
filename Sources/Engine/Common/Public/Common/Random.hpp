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

#include <cstdint>

namespace BetterThanNothing
{
	inline constexpr uint64_t kDefaultMasterSeed = 0x42544E5F53454544ull; // "BTN_SEED"
	inline constexpr uint32_t kSeededRngDefaultSeed = 0x12345678u;
	inline constexpr uint32_t kSeededRngZeroFallback = 0x6D2B79F5u;

	enum class RandomDomain : uint32_t
	{
		Gameplay = 0u,
		ProceduralGeneration = 1u,
		VFX = 2u,
		Audio = 3u,
		Rendering = 4u,
	};

	[[nodiscard]] inline uint64_t SplitMix64(uint64_t x) noexcept
	{
		x += 0x9E3779B97F4A7C15ull;
		x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
		x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
		return x ^ (x >> 31u);
	}

	[[nodiscard]] inline uint32_t HashU32(uint32_t x) noexcept
	{
		x ^= x >> 16u;
		x *= 0x7FEB352Du;
		x ^= x >> 15u;
		x *= 0x846CA68Bu;
		x ^= x >> 16u;
		return x;
	}

	[[nodiscard]] inline uint32_t HashCombine(const uint32_t seed, const uint32_t value) noexcept
	{
		return HashU32(seed ^ (value + 0x9E3779B9u + (seed << 6u) + (seed >> 2u)));
	}

	[[nodiscard]] inline uint32_t HashCoords2D(const int32_t x, const int32_t z, const uint32_t seed = 0u) noexcept
	{
		uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u + seed * 1442695041u;
		h = (h ^ (h >> 13u)) * 1274126177u;
		return h ^ (h >> 16u);
	}

	[[nodiscard]] inline uint32_t HashCoords3D(const int32_t x, const int32_t y, const int32_t z, const uint32_t seed = 0u) noexcept
	{
		uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + static_cast<uint32_t>(z) * 2246822519u + seed * 1442695041u;
		h = (h ^ (h >> 13u)) * 1274126177u;
		return h ^ (h >> 16u);
	}

	[[nodiscard]] inline uint32_t HashEntityId(const uint64_t entityId, const uint32_t seed = 0u) noexcept
	{
		const uint64_t mixed = SplitMix64(entityId ^ (static_cast<uint64_t>(seed) * 0xD6E8FEB86659FD93ull));
		return static_cast<uint32_t>(mixed ^ (mixed >> 32u));
	}

	[[nodiscard]] inline uint32_t DeriveSeed(const uint64_t masterSeed, const RandomDomain domain, const uint64_t subStreamId = 0u) noexcept
	{
		const uint64_t domainMix = (static_cast<uint64_t>(domain) + 1ull) * 0x9E3779B97F4A7C15ull;
		const uint64_t subMix = (subStreamId + 1ull) * 0xBF58476D1CE4E5B9ull;
		const uint64_t h = SplitMix64(masterSeed ^ SplitMix64(domainMix) ^ SplitMix64(subMix));
		const uint32_t folded = static_cast<uint32_t>(h ^ (h >> 32u));
		return folded == 0u ? kSeededRngZeroFallback : folded;
	}

	// Deterministic Xorshift32 PRNG. Not suitable for cryptographic use.
	// Note: seed == 0u is remapped to kSeededRngZeroFallback because Xorshift32's
	// zero state is a fixed point, so SeededRng(0u) and SeededRng(kSeededRngZeroFallback)
	// produce identical sequences.
	class SeededRng
	{
	public:
		explicit SeededRng(const uint32_t seed = kSeededRngDefaultSeed) noexcept : m_state(seed == 0u ? kSeededRngZeroFallback : seed) {}

		[[nodiscard]] uint32_t NextU32() noexcept
		{
			uint32_t x = m_state;
			x ^= x << 13;
			x ^= x >> 17;
			x ^= x << 5;
			m_state = x;
			return x;
		}

		[[nodiscard]] float NextFloat() noexcept { return static_cast<float>(NextU32() >> 8) * (1.0f / 16777216.0f); }

		[[nodiscard]] float NextRange(const float minVal, const float maxVal) noexcept { return minVal + NextFloat() * (maxVal - minVal); }

		// Returns a uniform integer in [minVal, maxVal] (inclusive) using Lemire
		// rejection sampling. Returns minVal when minVal >= maxVal.
		[[nodiscard]] int32_t NextInt(const int32_t minVal, const int32_t maxVal) noexcept
		{
			if (minVal >= maxVal)
				return minVal;

			const uint64_t span = static_cast<uint64_t>(static_cast<int64_t>(maxVal) - static_cast<int64_t>(minVal)) + 1ull;
			if (span >= (1ull << 32u))
				return static_cast<int32_t>(NextU32());

			const uint32_t s = static_cast<uint32_t>(span);
			const uint32_t threshold = static_cast<uint32_t>((1ull << 32u) % span);
			for (;;)
			{
				const uint64_t product = static_cast<uint64_t>(NextU32()) * s;
				if (static_cast<uint32_t>(product) >= threshold)
					return static_cast<int32_t>(static_cast<int64_t>(minVal) + static_cast<int64_t>(product >> 32u));
			}
		}

		// Returns false for probability <= 0.0f or NaN, and true for >= 1.0f,
		// without consuming an RNG draw in those degenerate cases.
		[[nodiscard]] bool NextBool(const float probability = 0.5f) noexcept
		{
			if (!(probability > 0.0f))
				return false;
			if (probability >= 1.0f)
				return true;
			return NextFloat() < probability;
		}

		[[nodiscard]] uint32_t GetState() const noexcept { return m_state; }

	private:
		uint32_t m_state;
	};

	// Independent deterministic random stream scoped to a master seed, domain,
	// and optional sub-stream ID (e.g., entity ID or ParallelFor index).
	class RandomStream
	{
	public:
		explicit RandomStream(const uint64_t masterSeed = kDefaultMasterSeed, const RandomDomain domain = RandomDomain::Gameplay, const uint64_t subStreamId = 0u) noexcept
			: m_masterSeed(masterSeed), m_domain(domain), m_subStreamId(subStreamId), m_derivedSeed(DeriveSeed(masterSeed, domain, subStreamId)), m_rng(m_derivedSeed)
		{}

		[[nodiscard]] uint32_t NextU32() noexcept { return m_rng.NextU32(); }
		[[nodiscard]] float	   NextFloat() noexcept { return m_rng.NextFloat(); }
		[[nodiscard]] float	   NextRange(const float minVal, const float maxVal) noexcept { return m_rng.NextRange(minVal, maxVal); }
		[[nodiscard]] int32_t  NextInt(const int32_t minVal, const int32_t maxVal) noexcept { return m_rng.NextInt(minVal, maxVal); }
		[[nodiscard]] bool	   NextBool(const float probability = 0.5f) noexcept { return m_rng.NextBool(probability); }

		// Derive an independent child stream without mutating this stream's state.
		[[nodiscard]] RandomStream Fork(const uint64_t childId) const noexcept
		{
			const uint64_t childSubStreamId = SplitMix64(m_subStreamId ^ SplitMix64(childId + 0x9E3779B97F4A7C15ull));
			return RandomStream(m_masterSeed, m_domain, childSubStreamId);
		}

		[[nodiscard]] uint64_t	   GetMasterSeed() const noexcept { return m_masterSeed; }
		[[nodiscard]] RandomDomain GetDomain() const noexcept { return m_domain; }
		[[nodiscard]] uint64_t	   GetSubStreamId() const noexcept { return m_subStreamId; }
		[[nodiscard]] uint32_t	   GetDerivedSeed() const noexcept { return m_derivedSeed; }
		[[nodiscard]] uint32_t	   GetState() const noexcept { return m_rng.GetState(); }

	private:
		uint64_t	 m_masterSeed;
		RandomDomain m_domain;
		uint64_t	 m_subStreamId;
		uint32_t	 m_derivedSeed;
		SeededRng	 m_rng;
	};

	// Non-global master seed configuration passed explicitly to systems/applications.
	class RandomContext
	{
	public:
		explicit RandomContext(const uint64_t masterSeed = kDefaultMasterSeed, const bool overridden = false) noexcept
			: m_masterSeed(masterSeed), m_overridden(overridden)
		{}

		void SetMasterSeed(const uint64_t seed, const bool overridden = true) noexcept
		{
			m_masterSeed = seed;
			m_overridden = overridden;
		}

		[[nodiscard]] uint64_t GetMasterSeed() const noexcept { return m_masterSeed; }
		[[nodiscard]] bool	   IsOverridden() const noexcept { return m_overridden; }

		[[nodiscard]] uint32_t DeriveDomainSeed(const RandomDomain domain, const uint64_t subStreamId = 0u) const noexcept
		{
			return DeriveSeed(m_masterSeed, domain, subStreamId);
		}

		[[nodiscard]] RandomStream CreateStream(const RandomDomain domain, const uint64_t subStreamId = 0u) const noexcept
		{
			return RandomStream(m_masterSeed, domain, subStreamId);
		}

	private:
		uint64_t m_masterSeed;
		bool	 m_overridden;
	};
}
