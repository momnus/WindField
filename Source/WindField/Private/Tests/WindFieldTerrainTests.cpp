// Terrain relief (Stage D): crest speed-up, hollow shelter, lee slopes, clamps, no-ring fallback, and Simple/Advanced config.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "WindFieldTypes.h"
#include "WindListenerComponent.h"

namespace WindFieldTerrainTestsPrivate
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	TArray<FWindTerrainRingSample> MakeRing(TFunctionRef<float(const FVector2D& Dir)> HeightFn, bool bAllValid = true)
	{
		TArray<FWindTerrainRingSample> Samples;
		Samples.SetNum(UWindListenerComponent::TerrainRingCount);
		for (int32 i = 0; i < UWindListenerComponent::TerrainRingCount; ++i)
		{
			const float AngleRad = FMath::DegreesToRadians(i * (360.f / UWindListenerComponent::TerrainRingCount));
			const FVector2D Dir(FMath::Cos(AngleRad), FMath::Sin(AngleRad));
			Samples[i].Direction = Dir;
			Samples[i].GroundZ_m = HeightFn(Dir);
			Samples[i].bValid = bAllValid;
		}
		return Samples;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldTerrainFlatAndNoRingTest, "WindField.Terrain.FlatAndNoRing", WindFieldTerrainTestsPrivate::Flags)
bool FWindFieldTerrainFlatAndNoRingTest::RunTest(const FString& Parameters)
{
	using namespace WindFieldTerrainTestsPrivate;
	const FVector2D WindDir(0.f, 1.f);

	// Flat ground: deltaH = 0, upwind slope = 0, speed factor = 1.
	const TArray<FWindTerrainRingSample> FlatRing = MakeRing([](const FVector2D&) { return 12.f; });
	const FWindTerrainResult Flat = UWindListenerComponent::EvaluateTerrainRing(12.f, FlatRing, WindDir, 60.f, 1.6f);
	TestTrue(TEXT("flat ring is valid"), Flat.bValid);
	TestEqual(TEXT("flat ring has 8 hits"), Flat.ValidCount, 8);
	TestEqual(TEXT("flat deltaH is 0"), Flat.DeltaH_m, 0.f, 1e-4f);
	TestEqual(TEXT("flat upwind slope is 0"), Flat.UpwindSlope, 0.f, 1e-4f);
	TestEqual(TEXT("flat terrain speed factor is 1"), Flat.SpeedFactor, 1.f, 1e-4f);

	// No ring (all invalid or empty): ring is ignored and multiplier stays 1.
	const TArray<FWindTerrainRingSample> MissedRing = MakeRing([](const FVector2D&) { return 0.f; }, false);
	const FWindTerrainResult NoHit = UWindListenerComponent::EvaluateTerrainRing(20.f, MissedRing, WindDir, 60.f, 1.6f);
	TestFalse(TEXT("all-miss ring is invalid"), NoHit.bValid);
	TestEqual(TEXT("all-miss valid count is 0"), NoHit.ValidCount, 0);
	TestEqual(TEXT("all-miss speed factor is 1"), NoHit.SpeedFactor, 1.f);

	const FWindTerrainResult Empty = UWindListenerComponent::EvaluateTerrainRing(20.f, {}, WindDir, 60.f, 1.6f);
	TestFalse(TEXT("empty ring is invalid"), Empty.bValid);
	TestEqual(TEXT("empty ring speed factor is 1"), Empty.SpeedFactor, 1.f);

	// Disabled via Radius = 0 or TerrainSpeedUp = 0 -> 1.
	const TArray<FWindTerrainRingSample> CrestRing = MakeRing([](const FVector2D&) { return 0.f; });
	TestEqual(TEXT("radius 0 disables terrain relief"), UWindListenerComponent::EvaluateTerrainRing(20.f, CrestRing, WindDir, 0.f, 1.6f).SpeedFactor, 1.f);
	TestEqual(TEXT("speedUp 0 disables terrain relief"), UWindListenerComponent::EvaluateTerrainRing(20.f, CrestRing, WindDir, 60.f, 0.f).SpeedFactor, 1.f);

	// Partial boundary coverage (1..3 hits): fades smoothly toward 1 instead of jumping at terrain edges.
	TArray<FWindTerrainRingSample> PartialRing = MakeRing([](const FVector2D&) { return 0.f; }, false);
	PartialRing[0].bValid = true;
	PartialRing[1].bValid = true;
	const FWindTerrainResult Partial2 = UWindListenerComponent::EvaluateTerrainRing(20.f, PartialRing, WindDir, 60.f, 1.6f);
	const float FullCrest = UWindListenerComponent::EvaluateTerrainRing(20.f, CrestRing, WindDir, 60.f, 1.6f).SpeedFactor;
	TestTrue(TEXT("2/8 hits is valid"), Partial2.bValid && Partial2.ValidCount == 2);
	TestEqual(TEXT("2/8 hits blends halfway between 1 and full crest factor"), Partial2.SpeedFactor, FMath::Lerp(1.f, FullCrest, 0.5f), 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldTerrainCrestAndHollowTest, "WindField.Terrain.CrestAndHollow", WindFieldTerrainTestsPrivate::Flags)
bool FWindFieldTerrainCrestAndHollowTest::RunTest(const FString& Parameters)
{
	using namespace WindFieldTerrainTestsPrivate;
	const FVector2D WindDir(0.f, 1.f);

	// Hilltop / crest: listener at +20 m while ring sits at 0 m -> DeltaH = +20 m, UpwindSlope = -20/60 < 0.
	const TArray<FWindTerrainRingSample> CrestRing = MakeRing([](const FVector2D&) { return 0.f; });
	const FWindTerrainResult Crest = UWindListenerComponent::EvaluateTerrainRing(20.f, CrestRing, WindDir, 60.f, 1.6f);
	const float ExpectedCrest = 1.f + 1.6f * (20.f / 60.f);
	TestTrue(TEXT("crest factor > 1"), Crest.SpeedFactor > 1.f);
	TestEqual(TEXT("crest matches Jackson-Hunt 1 + 1.6*20/60"), Crest.SpeedFactor, ExpectedCrest, 1e-4f);
	TestEqual(TEXT("crest deltaH is +20 m"), Crest.DeltaH_m, 20.f, 1e-4f);
	TestTrue(TEXT("crest upwind slope is negative"), Crest.UpwindSlope < 0.f);

	// Hollow / basin: listener at 0 m while ring sits at +15 m -> DeltaH = -15 m, factor < 1.
	const TArray<FWindTerrainRingSample> HollowRing = MakeRing([](const FVector2D&) { return 15.f; });
	const FWindTerrainResult Hollow = UWindListenerComponent::EvaluateTerrainRing(0.f, HollowRing, WindDir, 60.f, 1.6f);
	TestTrue(TEXT("hollow factor < 1"), Hollow.SpeedFactor < 1.f);
	TestEqual(TEXT("hollow deltaH is -15 m"), Hollow.DeltaH_m, -15.f, 1e-4f);

	// Monotonic in DeltaH when upwind slope <= 0.
	float Prev = 0.f;
	bool bMonotonic = true;
	for (float Dh = -30.f; Dh <= 40.f; Dh += 2.f)
	{
		const float F = UWindListenerComponent::TerrainReliefSpeedFactor(Dh, FMath::Min(-Dh / 60.f, 0.f), 60.f, 1.6f);
		bMonotonic &= F >= Prev;
		Prev = F;
	}
	TestTrue(TEXT("speed factor increases monotonically with crest height"), bMonotonic);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldTerrainClampsTest, "WindField.Terrain.Clamps", WindFieldTerrainTestsPrivate::Flags)
bool FWindFieldTerrainClampsTest::RunTest(const FString& Parameters)
{
	using namespace WindFieldTerrainTestsPrivate;
	const FVector2D WindDir(1.f, 0.f);

	// Extreme crest (+100 m above 60 m ring) clamps at 1.8.
	const TArray<FWindTerrainRingSample> ExtremeCrest = MakeRing([](const FVector2D&) { return 0.f; });
	const FWindTerrainResult High = UWindListenerComponent::EvaluateTerrainRing(100.f, ExtremeCrest, WindDir, 60.f, 1.6f);
	TestEqual(TEXT("crest speed factor caps at 1.8"), High.SpeedFactor, 1.8f, 1e-4f);

	// Extreme hollow (-100 m below 60 m ring) clamps at 0.5.
	const TArray<FWindTerrainRingSample> ExtremeHollow = MakeRing([](const FVector2D&) { return 100.f; });
	const FWindTerrainResult Low = UWindListenerComponent::EvaluateTerrainRing(0.f, ExtremeHollow, WindDir, 60.f, 1.6f);
	TestEqual(TEXT("hollow speed factor floors at 0.5"), Low.SpeedFactor, 0.5f, 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldTerrainLeeSlopeTest, "WindField.Terrain.LeeVsWindwardSlope", WindFieldTerrainTestsPrivate::Flags)
bool FWindFieldTerrainLeeSlopeTest::RunTest(const FString& Parameters)
{
	using namespace WindFieldTerrainTestsPrivate;
	// Linear slope along +Y: Z(y) = 15 - 15 * y / R (north is lower, south is higher).
	// Listener sits at Z = 15 m, so DeltaH = 0 for both wind directions, isolating upwind vs downwind slope.
	const TArray<FWindTerrainRingSample> SlopeRing = MakeRing([](const FVector2D& Dir)
	{
		return 15.f - 15.f * Dir.Y;
	});

	// Wind blows toward +Y (from -Y, where Z = 30 m > 15 m): listener is on the lee slope behind the ridge.
	const FWindTerrainResult Lee = UWindListenerComponent::EvaluateTerrainRing(15.f, SlopeRing, FVector2D(0.f, 1.f), 60.f, 1.6f);
	// Wind blows toward -Y (from +Y, where Z = 0 m < 15 m): listener is on the windward slope.
	const FWindTerrainResult Windward = UWindListenerComponent::EvaluateTerrainRing(15.f, SlopeRing, FVector2D(0.f, -1.f), 60.f, 1.6f);

	TestEqual(TEXT("same DeltaH on both slopes"), Lee.DeltaH_m, Windward.DeltaH_m, 1e-4f);
	TestTrue(TEXT("lee slope has positive upwind slope"), Lee.UpwindSlope > 0.1f);
	TestTrue(TEXT("windward slope has negative upwind slope"), Windward.UpwindSlope < -0.1f);
	TestTrue(TEXT("lee slope is quieter than windward slope"), Lee.SpeedFactor < Windward.SpeedFactor);
	TestEqual(TEXT("windward slope at DeltaH=0 has factor 1"), Windward.SpeedFactor, 1.f, 1e-4f);

	// Crosswind ridge (wind along +X while slope is along +Y): zero upwind slope -> factor 1.
	const FWindTerrainResult Crosswind = UWindListenerComponent::EvaluateTerrainRing(15.f, SlopeRing, FVector2D(1.f, 0.f), 60.f, 1.6f);
	TestEqual(TEXT("crosswind slope has zero upwind slope"), Crosswind.UpwindSlope, 0.f, 1e-4f);
	TestEqual(TEXT("crosswind slope at DeltaH=0 stays 1"), Crosswind.SpeedFactor, 1.f, 1e-4f);

	// Smoothness sweep of UpwindSlope: no steps, monotonically non-increasing for UpwindSlope >= 0.
	float Prev = UWindListenerComponent::TerrainReliefSpeedFactor(0.f, -0.5f, 60.f, 1.6f);
	float MaxDrop = 0.f;
	bool bSmoothAndMonotonic = true;
	for (int32 Step = -49; Step <= 50; ++Step)
	{
		const float Slope = Step * 0.01f;
		const float F = UWindListenerComponent::TerrainReliefSpeedFactor(0.f, Slope, 60.f, 1.6f);
		if (Slope <= 0.f && !FMath::IsNearlyEqual(F, 1.f, 1e-5f))
		{
			bSmoothAndMonotonic = false;
		}
		if (F > Prev + 1e-5f)
		{
			bSmoothAndMonotonic = false;
		}
		MaxDrop = FMath::Max(MaxDrop, Prev - F);
		Prev = F;
	}
	TestTrue(TEXT("lee shadow is smooth and monotonic"), bSmoothAndMonotonic);
	TestTrue(TEXT("no step discontinuity across 0.01 slope steps"), MaxDrop < 0.025f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldTerrainProfileAndNoDoubleCountTest, "WindField.Terrain.ProfileAndNoDoubleCount", WindFieldTerrainTestsPrivate::Flags)
bool FWindFieldTerrainProfileAndNoDoubleCountTest::RunTest(const FString& Parameters)
{
	// Simple mode enforces default 60 m and 1.6 regardless of leftover Advanced edits.
	FWindProfileRow Simple;
	Simple.Mode = EWindProfileMode::Simple;
	Simple.TerrainSampleRadius_m = 120.f;
	Simple.TerrainSpeedUp = 0.4f;
	const FWindProfileRow SimpleResolved = Simple.Resolved();
	TestEqual(TEXT("Simple keeps default TerrainSampleRadius_m = 60"), SimpleResolved.TerrainSampleRadius_m, 60.f);
	TestEqual(TEXT("Simple keeps default TerrainSpeedUp = 1.6"), SimpleResolved.TerrainSpeedUp, 1.6f);

	// Advanced mode keeps its custom values.
	FWindProfileRow Advanced;
	Advanced.Mode = EWindProfileMode::Advanced;
	Advanced.TerrainSampleRadius_m = 95.f;
	Advanced.TerrainSpeedUp = 2.1f;
	const FWindProfileRow AdvResolved = Advanced.Resolved();
	TestEqual(TEXT("Advanced preserves TerrainSampleRadius_m"), AdvResolved.TerrainSampleRadius_m, 95.f);
	TestEqual(TEXT("Advanced preserves TerrainSpeedUp"), AdvResolved.TerrainSpeedUp, 2.1f);

	// No double counting between HeightFactor (local height above ground) and TerrainSpeedFactor (neighborhood relief):
	// 1. 20 m tower on flat ground: HeightFactor > 1, TerrainSpeedFactor == 1.
	const float TowerHeightFactor = UWindListenerComponent::HeightSpeedFactor(20.f, 0.03f, 1.7f, 0.f);
	const float FlatTerrainFactor = UWindListenerComponent::TerrainReliefSpeedFactor(0.f, 0.f, 60.f, 1.6f);
	TestTrue(TEXT("tower height factor > 1"), TowerHeightFactor > 1.3f);
	TestEqual(TEXT("flat terrain relief stays 1 on tower"), FlatTerrainFactor, 1.f);

	// 2. Ear height (1.7 m) standing on a 20 m hilltop: HeightFactor == 1, TerrainSpeedFactor > 1.
	const float CrestEarHeightFactor = UWindListenerComponent::HeightSpeedFactor(1.7f, 0.03f, 1.7f, 0.f);
	const float CrestTerrainFactor = UWindListenerComponent::TerrainReliefSpeedFactor(20.f, -20.f / 60.f, 60.f, 1.6f);
	TestEqual(TEXT("ear height on hilltop keeps HeightFactor = 1"), CrestEarHeightFactor, 1.f, 1e-4f);
	TestTrue(TEXT("hilltop crest relief > 1"), CrestTerrainFactor > 1.5f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
