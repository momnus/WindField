// Shelter behind obstacles (lee length by height and porosity) and the wind profile over trees and towns.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "WindFieldTypes.h"
#include "WindListenerComponent.h"

namespace WindFieldShelterTestsPrivate
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldLeeLengthTest, "WindField.Shelter.LeeLength", WindFieldShelterTestsPrivate::Flags)
bool FWindFieldLeeLengthTest::RunTest(const FString& Parameters)
{
	const float L = 8.f;
	// Same distance, different heights: an 8 m wall still shelters at 15 m, a 1 m fence no longer does.
	const float Wall = UWindListenerComponent::LeeOpenness(15.f, 8.f, 0.f, L);
	const float Fence = UWindListenerComponent::LeeOpenness(15.f, 1.f, 0.f, L);
	TestTrue(TEXT("8 m wall at 15 m: deep in its lee"), Wall < 0.3f);
	TestEqual(TEXT("1 m fence at 15 m: open"), Fence, 1.f);
	TestTrue(TEXT("at 4 m both shelter, the wall more"), UWindListenerComponent::LeeOpenness(4.f, 8.f, 0.f, L)
		< UWindListenerComponent::LeeOpenness(4.f, 1.f, 0.f, L));
	TestEqual(TEXT("right behind it: closed"), UWindListenerComponent::LeeOpenness(0.f, 3.f, 0.f, L), 0.f);
	TestEqual(TEXT("the lee ends at L x H"), UWindListenerComponent::LeeOpenness(24.f, 3.f, 0.f, L), 1.f, 1e-4f);
	TestEqual(TEXT("half way: half open"), UWindListenerComponent::LeeOpenness(12.f, 3.f, 0.f, L), 0.5f, 1e-4f);
	TestEqual(TEXT("no height, no lee"), UWindListenerComponent::LeeOpenness(1.f, 0.f, 0.f, L), 1.f);

	// Monotonic: walking away from a wall never gets more sheltered.
	float Prev = -1.f;
	bool bMonotonic = true;
	for (float X = 0.f; X <= 80.f; X += 0.5f)
	{
		const float O = UWindListenerComponent::LeeOpenness(X, 8.f, 0.f, L);
		bMonotonic &= O >= Prev;
		Prev = O;
	}
	TestTrue(TEXT("openness grows with distance"), bMonotonic);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldPorosityTest, "WindField.Shelter.Porosity", WindFieldShelterTestsPrivate::Flags)
bool FWindFieldPorosityTest::RunTest(const FString& Parameters)
{
	const float L = 8.f;
	const float Solid = UWindListenerComponent::LeeOpenness(10.f, 2.f, 0.f, L);
	const float Slatted = UWindListenerComponent::LeeOpenness(10.f, 2.f, 0.4f, L);
	TestTrue(TEXT("a slatted fence shelters less at the same spot"), Slatted > Solid);
	TestEqual(TEXT("porosity 0.4: lee 0.6 as long"), Slatted, FMath::Min(10.f / (L * 2.f * 0.6f), 1.f), 1e-4f);
	TestEqual(TEXT("porosity 1: no shelter at all"), UWindListenerComponent::LeeOpenness(0.5f, 5.f, 1.f, L), 1.f);
	TestEqual(TEXT("porosity is clamped"), UWindListenerComponent::LeeOpenness(10.f, 2.f, -1.f, L), Solid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldDisplacementTest, "WindField.Shelter.Displacement", WindFieldShelterTestsPrivate::Flags)
bool FWindFieldDisplacementTest::RunTest(const FString& Parameters)
{
	struct FCase { const TCHAR* Name; EWindTerrain Terrain; };
	const FCase Cases[] = { { TEXT("Town"), EWindTerrain::Town }, { TEXT("Forest"), EWindTerrain::Forest }, { TEXT("City"), EWindTerrain::City } };
	const float Ref = 1.7f;
	for (const FCase& Case : Cases)
	{
		const float Z0 = FWindProfileRow::TerrainRoughness_m(Case.Terrain);
		const float D = FWindProfileRow::TerrainDisplacement_m(Case.Terrain);
		TestEqual(FString::Printf(TEXT("%s: x1 at the ears"), Case.Name), UWindListenerComponent::HeightSpeedFactor(Ref, Z0, Ref, D), 1.f, 1e-4f);

		// From the ground to 150 m: rising all the way, no step anywhere, capped at 3.
		float Prev = UWindListenerComponent::HeightSpeedFactor(0.f, Z0, Ref, D);
		float MaxJump = 0.f, MinStep = 1.f;
		for (float Z = 0.25f; Z <= 150.f; Z += 0.25f)
		{
			const float F = UWindListenerComponent::HeightSpeedFactor(Z, Z0, Ref, D);
			MaxJump = FMath::Max(MaxJump, F - Prev);
			if (F < 2.999f)
			{
				MinStep = FMath::Min(MinStep, F - Prev);
			}
			Prev = F;
		}
		TestTrue(FString::Printf(TEXT("%s: rises with height below the cap (min step %g)"), Case.Name, MinStep), MinStep > 0.f);
		TestTrue(FString::Printf(TEXT("%s: no step (largest 25 cm change %.3f)"), Case.Name, MaxJump), MaxJump < 0.03f);
		TestTrue(FString::Printf(TEXT("%s: never above x3"), Case.Name), UWindListenerComponent::HeightSpeedFactor(1000.f, Z0, Ref, D) <= 3.f);

		// Not at the cap already on a 20 m roof (it was, before the displacement height): there is room above.
		const float Roof = UWindListenerComponent::HeightSpeedFactor(20.f, Z0, Ref, D);
		TestTrue(FString::Printf(TEXT("%s: 20 m roof %.2f is stronger, below the cap"), Case.Name, Roof), Roof > 1.2f && Roof < 2.5f);
		TestTrue(FString::Printf(TEXT("%s: 50 m above 20 m"), Case.Name), UWindListenerComponent::HeightSpeedFactor(50.f, Z0, Ref, D) > Roof);
	}

	// d = 0 is the profile without displacement, exactly.
	TestEqual(TEXT("d = 0: plain log profile"), UWindListenerComponent::HeightSpeedFactor(20.f, 0.03f, 2.f, 0.f),
		FMath::Loge(20.f / 0.03f) / FMath::Loge(2.f / 0.03f), 1e-4f);
	TestEqual(TEXT("d is ignored without roughness"), UWindListenerComponent::HeightSpeedFactor(30.f, 0.f, 2.f, 10.f), 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldShelterKnobsTest, "WindField.Shelter.SimpleKnobs", WindFieldShelterTestsPrivate::Flags)
bool FWindFieldShelterKnobsTest::RunTest(const FString& Parameters)
{
	// Shelter of walls -> lee length 4 .. 10 heights; the default 0.7 gives ~8.
	FWindProfileRow Row;
	TestEqual(TEXT("default shelter: lee ~8 heights"), Row.Resolved().LeeLengthFactor, 8.2f, 0.01f);
	Row.WallShelter = 0.f;
	TestEqual(TEXT("shelter 0: 4 heights"), Row.Resolved().LeeLengthFactor, 4.f, 0.01f);
	Row.WallShelter = 1.f;
	TestEqual(TEXT("shelter 1: 10 heights"), Row.Resolved().LeeLengthFactor, 10.f, 0.01f);

	// Terrain -> displacement height.
	const TPair<EWindTerrain, float> Expected[] = {
		{ EWindTerrain::Sea, 0.f }, { EWindTerrain::Sand, 0.f }, { EWindTerrain::OpenField, 0.f }, { EWindTerrain::Farmland, 0.f },
		{ EWindTerrain::Town, 5.f }, { EWindTerrain::Forest, 10.f }, { EWindTerrain::City, 15.f } };
	for (const TPair<EWindTerrain, float>& E : Expected)
	{
		FWindProfileRow T;
		T.Terrain = E.Key;
		TestEqual(FString::Printf(TEXT("terrain %d: displacement"), static_cast<int32>(E.Key)), T.Resolved().DisplacementHeight_m, E.Value);
	}

	// Advanced rows keep their own numbers.
	FWindProfileRow Advanced;
	Advanced.Mode = EWindProfileMode::Advanced;
	Advanced.Terrain = EWindTerrain::City;
	Advanced.LeeLengthFactor = 5.5f;
	Advanced.DisplacementHeight_m = 3.f;
	TestEqual(TEXT("Advanced: own lee length"), Advanced.Resolved().LeeLengthFactor, 5.5f);
	TestEqual(TEXT("Advanced: own displacement"), Advanced.Resolved().DisplacementHeight_m, 3.f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
