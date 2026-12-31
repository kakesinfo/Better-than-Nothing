#include <Common/Random.hpp>
#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <unordered_set>
#include <vector>

using namespace BetterThanNothing;

TEST(RandomTest, SeededRngSameSeedProducesIdenticalSequence)
{
	SeededRng a(42u);
	SeededRng b(42u);

	for (int i = 0; i < 128; ++i)
	{
		EXPECT_EQ(a.NextU32(), b.NextU32());
	}
	EXPECT_EQ(a.GetState(), b.GetState());
}

TEST(RandomTest, SeededRngZeroSeedUsesNonZeroFallback)
{
	SeededRng rng(0u);
	EXPECT_EQ(rng.GetState(), kSeededRngZeroFallback);
	EXPECT_NE(rng.NextU32(), 0u);
}

TEST(RandomTest, SeededRngNextFloatAndNextRangeAreBounded)
{
	SeededRng rng(123456u);
	for (int i = 0; i < 1000; ++i)
	{
		const float f = rng.NextFloat();
		EXPECT_GE(f, 0.0f);
		EXPECT_LT(f, 1.0f);

		const float r = rng.NextRange(-12.5f, 7.25f);
		EXPECT_GE(r, -12.5f);
		EXPECT_LE(r, 7.25f);
	}
}

TEST(RandomTest, SeededRngNextIntHandlesBoundsAndDegenerateRanges)
{
	SeededRng rng(777u);
	EXPECT_EQ(rng.NextInt(5, 5), 5);
	EXPECT_EQ(rng.NextInt(10, 3), 10);

	std::unordered_set<int32_t> seen;
	for (int i = 0; i < 512; ++i)
	{
		const int32_t v = rng.NextInt(-3, 3);
		EXPECT_GE(v, -3);
		EXPECT_LE(v, 3);
		seen.insert(v);
	}
	EXPECT_EQ(seen.size(), 7u);
}

TEST(RandomTest, SeededRngNextBoolRespectsProbabilities)
{
	SeededRng	   rng(99u);
	const uint32_t stateBefore = rng.GetState();
	for (int i = 0; i < 64; ++i)
	{
		EXPECT_FALSE(rng.NextBool(0.0f));
		EXPECT_FALSE(rng.NextBool(-0.5f));
		EXPECT_FALSE(rng.NextBool(std::numeric_limits<float>::quiet_NaN()));
		EXPECT_TRUE(rng.NextBool(1.0f));
		EXPECT_TRUE(rng.NextBool(1.5f));
	}
	EXPECT_EQ(rng.GetState(), stateBefore);

	int trueCount = 0;
	for (int i = 0; i < 1000; ++i)
	{
		if (rng.NextBool(0.5f))
			++trueCount;
	}
	EXPECT_GT(trueCount, 350);
	EXPECT_LT(trueCount, 650);
}

TEST(RandomTest, SeededRngNextIntFullRangeAndGoldenValues)
{
	SeededRng a(5150u);
	SeededRng b(5150u);
	for (int i = 0; i < 128; ++i)
	{
		EXPECT_EQ(a.NextInt(std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()), b.NextInt(std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()));
	}

	EXPECT_EQ(SplitMix64(0ull), 0xE220A8397B1DCDAFull);

	SeededRng rng(0x12345678u);
	EXPECT_EQ(rng.NextU32(), 0x87985AA5u);
	EXPECT_EQ(rng.NextU32(), 0x155B24A3u);
	EXPECT_EQ(rng.NextU32(), 0x4820F4C4u);
	EXPECT_EQ(rng.NextU32(), 0x81B3AC98u);
	EXPECT_EQ(rng.NextU32(), 0x703A0788u);

	SeededRng rng42(42u);
	EXPECT_EQ(rng42.NextU32(), 0x00AD4528u);

	EXPECT_EQ(DeriveSeed(kDefaultMasterSeed, RandomDomain::Rendering, 1u), 2761007141u);
	EXPECT_EQ(DeriveSeed(kDefaultMasterSeed, RandomDomain::ProceduralGeneration, 3u), 1477986182u);
}

TEST(RandomTest, RandomStreamSameParametersRepeatAndDifferentDomainsDiffer)
{
	constexpr uint64_t kMasterSeed = 0xDEADBEEFCAFEBABEull;

	RandomStream a1(kMasterSeed, RandomDomain::Gameplay, 0u);
	RandomStream a2(kMasterSeed, RandomDomain::Gameplay, 0u);
	for (int i = 0; i < 64; ++i)
		EXPECT_EQ(a1.NextU32(), a2.NextU32());

	const std::array<RandomDomain, 5> domains = {
		RandomDomain::Gameplay, RandomDomain::ProceduralGeneration, RandomDomain::VFX, RandomDomain::Audio, RandomDomain::Rendering,
	};

	std::unordered_set<uint32_t> derivedSeeds;
	std::unordered_set<uint32_t> firstValues;
	for (const RandomDomain domain : domains)
	{
		RandomStream stream(kMasterSeed, domain, 0u);
		derivedSeeds.insert(stream.GetDerivedSeed());
		firstValues.insert(stream.NextU32());
	}
	EXPECT_EQ(derivedSeeds.size(), domains.size());
	EXPECT_EQ(firstValues.size(), domains.size());
}

TEST(RandomTest, RandomStreamIsolationAcrossDomains)
{
	constexpr uint64_t kMasterSeed = 42074207ull;

	RandomStream refProcGen(kMasterSeed, RandomDomain::ProceduralGeneration);
	RandomStream refVfx(kMasterSeed, RandomDomain::VFX);
	RandomStream refAudio(kMasterSeed, RandomDomain::Audio);
	RandomStream refRendering(kMasterSeed, RandomDomain::Rendering);

	RandomStream gameplay(kMasterSeed, RandomDomain::Gameplay);
	RandomStream procGen(kMasterSeed, RandomDomain::ProceduralGeneration);
	RandomStream vfx(kMasterSeed, RandomDomain::VFX);
	RandomStream audio(kMasterSeed, RandomDomain::Audio);
	RandomStream rendering(kMasterSeed, RandomDomain::Rendering);

	// Heavily consume the Gameplay stream — unrelated domains must be unaffected.
	for (int i = 0; i < 500; ++i)
		(void)gameplay.NextU32();

	for (int i = 0; i < 32; ++i)
	{
		EXPECT_EQ(procGen.NextU32(), refProcGen.NextU32());
		EXPECT_EQ(vfx.NextU32(), refVfx.NextU32());
		EXPECT_EQ(audio.NextU32(), refAudio.NextU32());
		EXPECT_EQ(rendering.NextU32(), refRendering.NextU32());
	}
}

TEST(RandomTest, RandomStreamSubStreamsAndForkAreIndependent)
{
	constexpr uint64_t kMasterSeed = 1337ull;

	RandomStream s0(kMasterSeed, RandomDomain::ProceduralGeneration, 0u);
	RandomStream s1(kMasterSeed, RandomDomain::ProceduralGeneration, 1u);
	RandomStream s2(kMasterSeed, RandomDomain::ProceduralGeneration, 2u);
	EXPECT_NE(s0.GetDerivedSeed(), s1.GetDerivedSeed());
	EXPECT_NE(s1.GetDerivedSeed(), s2.GetDerivedSeed());

	const uint32_t stateBeforeFork = s0.GetState();
	RandomStream   childA1 = s0.Fork(10u);
	RandomStream   childA2 = s0.Fork(10u);
	RandomStream   childB = s0.Fork(11u);
	EXPECT_EQ(s0.GetState(), stateBeforeFork);

	EXPECT_EQ(childA1.GetDerivedSeed(), childA2.GetDerivedSeed());
	EXPECT_NE(childA1.GetDerivedSeed(), childB.GetDerivedSeed());
	for (int i = 0; i < 16; ++i)
		EXPECT_EQ(childA1.NextU32(), childA2.NextU32());
}

TEST(RandomTest, StatelessHashingIsOrderIndependentAndDeterministic)
{
	constexpr int32_t	  kW = 8;
	constexpr int32_t	  kH = 8;
	std::vector<uint32_t> gridForward(static_cast<size_t>(kW * kH));
	std::vector<uint32_t> gridReverse(static_cast<size_t>(kW * kH));

	for (int32_t z = -4; z < 4; ++z)
	{
		for (int32_t x = -4; x < 4; ++x)
			gridForward[static_cast<size_t>((z + 4) * kW + (x + 4))] = HashCoords2D(x, z, 77u);
	}
	for (int32_t z = 3; z >= -4; --z)
	{
		for (int32_t x = 3; x >= -4; --x)
			gridReverse[static_cast<size_t>((z + 4) * kW + (x + 4))] = HashCoords2D(x, z, 77u);
	}

	EXPECT_EQ(gridForward, gridReverse);
	EXPECT_NE(HashCoords2D(12, -7, 1u), HashCoords2D(12, -7, 2u));

	EXPECT_EQ(HashCoords3D(3, -4, 5, 9u), HashCoords3D(3, -4, 5, 9u));
	EXPECT_NE(HashCoords3D(3, -4, 5, 9u), HashCoords3D(3, -4, 6, 9u));

	EXPECT_EQ(HashEntityId(42ull, 11u), HashEntityId(42ull, 11u));
	EXPECT_NE(HashEntityId(42ull, 11u), HashEntityId(43ull, 11u));
	EXPECT_NE(HashEntityId(42ull, 11u), HashEntityId(42ull, 12u));
}

TEST(RandomTest, RandomContextTracksMasterSeedAndOverride)
{
	RandomContext ctx;
	EXPECT_EQ(ctx.GetMasterSeed(), kDefaultMasterSeed);
	EXPECT_FALSE(ctx.IsOverridden());

	ctx.SetMasterSeed(9876543210ull);
	EXPECT_EQ(ctx.GetMasterSeed(), 9876543210ull);
	EXPECT_TRUE(ctx.IsOverridden());

	RandomStream sA = ctx.CreateStream(RandomDomain::Audio, 3u);
	RandomStream sB(9876543210ull, RandomDomain::Audio, 3u);
	EXPECT_EQ(sA.GetDerivedSeed(), sB.GetDerivedSeed());
	EXPECT_EQ(sA.NextU32(), sB.NextU32());
}
