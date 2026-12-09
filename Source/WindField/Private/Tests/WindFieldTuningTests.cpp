// Simple knobs of the wind profile: what a sound designer turns, and the physics numbers they produce.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "WindFieldTypes.h"

namespace WindFieldTuningTestsPrivate
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldSimpleDefaultsTest, "WindField.Tuning.SimpleDefaults", WindFieldTuningTestsPrivate::Flags)
bool FWindFieldSimpleDefaultsTest::RunTest(const FString& Parameters)
{
	// A new row is Simple, and its default knobs give the demo's physics (open field, gust every ~14 s, lee 0.35).
	const FWindProfileRow Row;
	TestEqual(TEXT("new rows are Simple"), Row.Mode, EWindProfileMode::Simple);
	const FWindProfileRow R = Row.Resolved();
	TestEqual(TEXT("open field roughness"), R.RoughnessLength_m, 0.03f, 1e-5f);
	TestEqual(TEXT("turbulence of open country"), R.TurbulenceIntensity, 0.2f, 0.01f);
	TestEqual(TEXT("mean pause ~13.5 s (the demo's 14)"), 0.5f * (R.IntervalMin_s + R.IntervalMax_s), 13.5f, 0.5f);
	TestEqual(TEXT("the knob is what you get: 2.4 a minute"), R.GustsPerMinuteActual(), 2.4f, 0.05f);
	TestEqual(TEXT("lee speed 0.35"), R.LeeSpeedFactor, 0.35f, 0.01f);
	TestEqual(TEXT("hidden element 0.3"), R.HiddenEdgeGain, 0.3f, 0.02f);
	TestEqual(TEXT("natural loudness law"), R.LoudnessExponent, 2.f);
	TestEqual(TEXT("player movement fully heard"), R.MovementAirflow, 1.f);
	TestEqual(TEXT("ear facing the wind 0.5"), R.WindSideBalance, 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldSimpleKnobsTest, "WindField.Tuning.Knobs", WindFieldTuningTestsPrivate::Flags)
bool FWindFieldSimpleKnobsTest::RunTest(const FString& Parameters)
{
	FWindProfileRow Calm, Gusty;
	Calm.Gustiness = 0.1f;
	Gusty.Gustiness = 0.9f;
	const FWindProfileRow C = Calm.Resolved(), G = Gusty.Resolved();
	TestTrue(TEXT("gustier = more turbulence"), G.TurbulenceIntensity > C.TurbulenceIntensity);
	TestTrue(TEXT("gustier = shorter gusts"), G.GustDuration_s < C.GustDuration_s);
	TestTrue(TEXT("gustier = direction wanders more"), G.YawJitter_deg > C.YawJitter_deg);

	FWindProfileRow Frequent;
	Frequent.GustsPerMinute = 6.f;
	const FWindProfileRow F = Frequent.Resolved();
	TestEqual(TEXT("6 a minute really gives 6 (shorter path)"), F.GustsPerMinuteActual(), 6.f, 0.05f);
	TestTrue(TEXT("the path got shorter for frequent gusts"), F.Span_cm < Frequent.Span_cm);
	FWindProfileRow TooMany;
	TooMany.GustsPerMinute = 30.f;
	TestTrue(TEXT("unreachable rate is capped, not faked"), TooMany.Resolved().GustsPerMinuteActual() < 30.f);

	FWindProfileRow Sheltered;
	Sheltered.WallShelter = 1.f;
	TestTrue(TEXT("stronger shelter = slower flow in the lee"), Sheltered.Resolved().LeeSpeedFactor < Calm.Resolved().LeeSpeedFactor);

	FWindProfileRow City;
	City.Terrain = EWindTerrain::City;
	TestEqual(TEXT("city roughness 2 m"), City.Resolved().RoughnessLength_m, 2.f);

	FWindProfileRow Fixed;
	Fixed.LoudnessFollowsWind = EWindLoudnessResponse::Fixed;
	TestEqual(TEXT("Fixed loudness = exponent 0"), Fixed.Resolved().LoudnessExponent, 0.f);

	FWindProfileRow Advanced;
	Advanced.Mode = EWindProfileMode::Advanced;
	Advanced.Gustiness = 1.f;
	Advanced.TurbulenceIntensity = 0.123f;
	TestEqual(TEXT("Advanced rows ignore the knobs"), Advanced.Resolved().TurbulenceIntensity, 0.123f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
