// Room acoustics (Stage E): enclosure threshold, directional openings, Helmholtz resonance, slit whistles, and profile config.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "WindFieldTypes.h"
#include "WindListenerComponent.h"

namespace WindFieldRoomTestsPrivate
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldRoomDetectionTest, "WindField.Room.Detection", WindFieldRoomTestsPrivate::Flags)
bool FWindFieldRoomDetectionTest::RunTest(const FString& Parameters)
{
	// Default thresholds: Sky < 0.3 and OmniOpen < 0.4.
	TestTrue(TEXT("low sky + enclosed omni = room"), UWindListenerComponent::IsInRoom(0.0f, 0.15f));
	TestTrue(TEXT("just below both thresholds = room"), UWindListenerComponent::IsInRoom(0.29f, 0.39f));
	TestFalse(TEXT("at Sky threshold = not room"), UWindListenerComponent::IsInRoom(0.30f, 0.15f));
	TestFalse(TEXT("at OmniOpen threshold = not room"), UWindListenerComponent::IsInRoom(0.0f, 0.40f));
	TestFalse(TEXT("under canopy with open sides = not room"), UWindListenerComponent::IsInRoom(0.0f, 0.75f));
	TestFalse(TEXT("open sky in courtyard = not room"), UWindListenerComponent::IsInRoom(0.95f, 0.20f));

	// Custom Advanced thresholds.
	TestTrue(TEXT("custom thresholds accept 0.4 / 0.5"), UWindListenerComponent::IsInRoom(0.4f, 0.5f, 0.5f, 0.6f));
	TestFalse(TEXT("custom thresholds reject 0.55 / 0.5"), UWindListenerComponent::IsInRoom(0.55f, 0.5f, 0.5f, 0.6f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldRoomHelmholtzTest, "WindField.Room.HelmholtzFormula", WindFieldRoomTestsPrivate::Flags)
bool FWindFieldRoomHelmholtzTest::RunTest(const FString& Parameters)
{
	// Hand-calculated reference room: 5 x 5 x 3 m -> V = 75 m^3; window 1.6 x 1.5 m -> A = 2.4 m^2; wall L = 0.30 m.
	// L_eff = 0.30 + 1.7 * sqrt(2.4 / pi) = 1.786022 m.
	// f = (343 / (2*pi)) * sqrt(2.4 / (75 * 1.786022)) = 7.3069 Hz.
	const float Freq = UWindListenerComponent::HelmholtzFrequency_Hz(2.4f, 75.f, 0.30f);
	TestEqual(TEXT("5x5x3 m room with 1.6x1.5 m window matches hand-calculated 7.31 Hz"), Freq, 7.307f, 0.02f);
	TestTrue(TEXT("typical room resonance sits in buffeting band (< 30 Hz)"), Freq > 3.f && Freq < 30.f);

	// Small cavity: 1 x 1 x 1.2 m (V = 1.2 m^3), 0.5 x 0.5 m opening (A = 0.25 m^2), L = 0.10 m -> > 30 Hz hum band.
	const float SmallFreq = UWindListenerComponent::HelmholtzFrequency_Hz(0.25f, 1.2f, 0.10f);
	const float ExpectedSmallLeff = 0.10f + 1.7f * FMath::Sqrt(0.25f / PI);
	const float ExpectedSmallFreq = (343.f / (2.f * PI)) * FMath::Sqrt(0.25f / (1.2f * ExpectedSmallLeff));
	TestEqual(TEXT("small cavity matches hand calculation"), SmallFreq, ExpectedSmallFreq, 0.05f);
	TestTrue(TEXT("small cavity crosses into >= 30 Hz hum range"), SmallFreq > 30.f);

	// Volume estimation from 8 rays in an exact 6 x 6 x 3 m square room (cardinals 3 m, diagonals 3*sqrt(2) m).
	const float D = 3.f * UE_SQRT_2;
	const float SquareRays[8] = { 3.f, D, 3.f, D, 3.f, D, 3.f, D };
	const float Vol = UWindListenerComponent::EstimateRoomVolume_m3(SquareRays, 3.f);
	TestEqual(TEXT("8-ray polygon area of 6x6x3 m room gives exact 108 m^3"), Vol, 108.f, 0.05f);

	// ComputeRoomResonance_Hz with one opening matches HelmholtzFrequency_Hz, and drops to 0 when closed or outdoors.
	FWindRoomOpening Win;
	Win.Width_m = 1.6f;
	Win.Height_m = 1.5f;
	Win.WallThickness_m = 0.30f;
	const FWindRoomOpening Single[1] = { Win };
	TestEqual(TEXT("ComputeRoomResonance matches HelmholtzFrequency_Hz"),
		UWindListenerComponent::ComputeRoomResonance_Hz(true, Single, 75.f), Freq, 0.01f);

	// Two identical openings double the acoustic conductivity sum(A_k / L_eff_k), raising f by sqrt(2).
	const FWindRoomOpening TwoSame[2] = { Win, Win };
	const float TwoFreq = UWindListenerComponent::ComputeRoomResonance_Hz(true, TwoSame, 75.f);
	TestEqual(TEXT("two identical openings raise Helmholtz resonance by sqrt(2)"), TwoFreq, Freq * UE_SQRT_2, 0.02f);

	TestEqual(TEXT("outdoors returns 0 Hz"), UWindListenerComponent::ComputeRoomResonance_Hz(false, Single, 75.f), 0.f);
	TestEqual(TEXT("closed room (no openings) returns 0 Hz"), UWindListenerComponent::ComputeRoomResonance_Hz(true, {}, 75.f), 0.f);
	TestEqual(TEXT("zero area returns 0 Hz"), UWindListenerComponent::HelmholtzFrequency_Hz(0.f, 75.f, 0.3f), 0.f);
	TestEqual(TEXT("zero volume returns 0 Hz"), UWindListenerComponent::HelmholtzFrequency_Hz(2.4f, 0.f, 0.3f), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldRoomOpeningWeightsTest, "WindField.Room.OpeningWeights", WindFieldRoomTestsPrivate::Flags)
bool FWindFieldRoomOpeningWeightsTest::RunTest(const FString& Parameters)
{
	// Wind blows toward +Y (from -Y). An opening facing -Y looks directly into the wind.
	const FVector2D WindToNorth(0.f, 1.f);
	const float UpwindWeight = UWindListenerComponent::OpeningWindWeight(FVector2D(0.f, -1.f), WindToNorth, 0.2f);
	const float SideWeight = UWindListenerComponent::OpeningWindWeight(FVector2D(1.f, 0.f), WindToNorth, 0.2f);
	const float DownwindWeight = UWindListenerComponent::OpeningWindWeight(FVector2D(0.f, 1.f), WindToNorth, 0.2f);
	const float DiagonalWeight = UWindListenerComponent::OpeningWindWeight(FVector2D(1.f, -1.f).GetSafeNormal(), WindToNorth, 0.2f);

	TestEqual(TEXT("upwind opening weight = 1.0"), UpwindWeight, 1.f, 1e-4f);
	TestEqual(TEXT("downwind opening keeps wake-suction share 0.2"), DownwindWeight, 0.2f, 1e-4f);
	TestEqual(TEXT("crosswind opening also gets 0.2"), SideWeight, 0.2f, 1e-4f);
	TestEqual(TEXT("45-deg upwind follows cos^2 -> lerp(0.2, 1, 0.5) = 0.6"), DiagonalWeight, 0.6f, 1e-4f);
	TestTrue(TEXT("upwind weight > downwind weight"), UpwindWeight > DownwindWeight);

	FWindRoomOpening WinUp;
	WinUp.Direction = FVector2D(0.f, -1.f);
	WinUp.Openness = 0.9f;
	WinUp.Width_m = 1.6f;

	FWindRoomOpening WinDown = WinUp;
	WinDown.Direction = FVector2D(0.f, 1.f);

	const float OpenUp = UWindListenerComponent::ComputeRoomOpening(true, MakeArrayView(&WinUp, 1), WindToNorth, 0.2f, 1.f);
	const float OpenDown = UWindListenerComponent::ComputeRoomOpening(true, MakeArrayView(&WinDown, 1), WindToNorth, 0.2f, 1.f);
	TestTrue(TEXT("windward window admits much more wind than leeward window"), OpenUp > OpenDown * 3.f);

	// Narrow slit admits much less overall Opening than a full 1.6 m window.
	FWindRoomOpening Slit = WinUp;
	Slit.Width_m = 0.025f;
	const float OpenSlit = UWindListenerComponent::ComputeRoomOpening(true, MakeArrayView(&Slit, 1), WindToNorth, 0.2f, 1.f);
	TestTrue(TEXT("narrow slit admits far less bulk Opening than full window"), OpenSlit > 0.f && OpenSlit < OpenUp * 0.2f);

	// Closed room -> 0; outdoors -> 0 even with opening structs passed.
	TestEqual(TEXT("closed room Opening is 0"), UWindListenerComponent::ComputeRoomOpening(true, {}, WindToNorth), 0.f);
	TestEqual(TEXT("outdoors Opening is 0"), UWindListenerComponent::ComputeRoomOpening(false, MakeArrayView(&WinUp, 1), WindToNorth), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldRoomSlitWhistleTest, "WindField.Room.SlitWhistleAndChorus", WindFieldRoomTestsPrivate::Flags)
bool FWindFieldRoomSlitWhistleTest::RunTest(const FString& Parameters)
{
	// Strouhal whistle: f = 0.2 * U / w. At U = 11.2 m/s and w = 2.5 cm -> f = 89.6 Hz.
	TestEqual(TEXT("2.5 cm slit at 11.2 m/s whistles at 89.6 Hz"),
		UWindListenerComponent::SlitWhistleFrequency_Hz(11.2f, 0.025f), 89.6f, 1e-2f);
	TestEqual(TEXT("5 cm slit at 11.2 m/s whistles at 44.8 Hz"),
		UWindListenerComponent::SlitWhistleFrequency_Hz(11.2f, 0.05f), 44.8f, 1e-2f);
	TestEqual(TEXT("1 cm slit at 11.2 m/s whistles at 224 Hz"),
		UWindListenerComponent::SlitWhistleFrequency_Hz(11.2f, 0.01f), 224.f, 1e-2f);
	TestEqual(TEXT("zero speed gives 0 Hz"), UWindListenerComponent::SlitWhistleFrequency_Hz(0.f, 0.025f), 0.f);

	FWindRoomOpening Slit;
	Slit.Width_m = 0.025f;
	Slit.Distance_m = 2.5f;
	Slit.bIsSlit = true;
	const float ScoreUp = UWindListenerComponent::EvaluateSlitScore(Slit, 0.10f, 1.0f);
	const float ScoreDown = UWindListenerComponent::EvaluateSlitScore(Slit, 0.10f, 0.2f);
	TestTrue(TEXT("upwind slit has strong chorus score"), ScoreUp > 0.5f);
	TestTrue(TEXT("upwind slit outscores downwind slit"), ScoreUp > ScoreDown);

	Slit.Width_m = 0.12f; // wider than SlitMaxWidth_m (0.10 m) -> not a whistling slit
	TestEqual(TEXT("opening >= SlitMaxWidth_m scores 0"), UWindListenerComponent::EvaluateSlitScore(Slit, 0.10f, 1.0f), 0.f);

	// Slit enters Stage B chorus alongside positive-ID reactors using a negative ID.
	TArray<FWindChorusSlot> Slots;
	const FWindChorusCandidate Candidates[] = { { 10, 0.80f }, { -500, ScoreUp }, { 20, 0.30f } };
	UWindListenerComponent::SelectChorusVoices(Slots, Candidates, 0.2f);
	const bool bSlitSelected = Slots.ContainsByPredicate([](const FWindChorusSlot& S) { return S.ReactorId == -500; });
	TestTrue(TEXT("slit enters 3-voice chorus with negative virtual ID"), bSlitSelected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldRoomGlassAirflowTest, "WindField.Room.GlassAirflow", WindFieldRoomTestsPrivate::Flags)
bool FWindFieldRoomGlassAirflowTest::RunTest(const FString& Parameters)
{
	// Closed glass keeps the room sealed for Wind.Opening/whistles, but admits soft wind into the indoor airflow factor.
	const float GlassScale = UWindListenerComponent::ComputeGlassOpeningContribution(0.35f, 1.f);
	FWindRoomOpening Windward;
	Windward.Direction = FVector2D(-1.f, 0.f);
	Windward.Openness = 1.f;
	Windward.Width_m = 1.5f;
	Windward.Height_m = 1.5f;
	Windward.bIsGlass = true;
	Windward.TransmissionScale = GlassScale;
	Windward.WindWeight = 1.f;

	const float Share = UWindListenerComponent::ComputeGlassAirflowShare(MakeArrayView(&Windward, 1));
	TestEqual(TEXT("closed glass 0.35 facing upwind admits 0.525 airflow share"), Share, 0.525f, 1e-4f);
	TestTrue(TEXT("glass airflow share rises above the sealed-room shelter floor"), Share > 0.4f);

	const float Open = UWindListenerComponent::ComputeRoomOpening(true, MakeArrayView(&Windward, 1), FVector2D(-1.f, 0.f), 0.2f, 1.f);
	TestTrue(TEXT("glass share stays below an open window's 0.6 share"), Share < 0.6f);
	TestTrue(TEXT("glass Wind.Opening stays much smaller than its airflow share"), Open < Share * 0.5f);

	FWindRoomOpening Leeward = Windward;
	Leeward.WindWeight = 0.2f;
	const float LeewardShare = UWindListenerComponent::ComputeGlassAirflowShare(MakeArrayView(&Leeward, 1));
	TestEqual(TEXT("leeward/crosswind glass keeps a 0.357 soft airflow share"), LeewardShare, 0.357f, 1e-4f);
	TestTrue(TEXT("leeward glass stays audible above the sealed-room shelter floor"), LeewardShare > 0.3f);
	TestTrue(TEXT("leeward glass is quieter than upwind glass"), LeewardShare < Share);

	FWindRoomOpening ZeroWeight = Windward;
	ZeroWeight.WindWeight = 0.f;
	TestEqual(TEXT("zero wind weight still keeps a 0.315 glass share"), UWindListenerComponent::ComputeGlassAirflowShare(MakeArrayView(&ZeroWeight, 1)), 0.315f, 1e-4f);

	FWindRoomOpening OpenPane = Windward;
	OpenPane.bIsGlass = false;
	TestEqual(TEXT("non-glass openings do not contribute glass airflow"), UWindListenerComponent::ComputeGlassAirflowShare(MakeArrayView(&OpenPane, 1)), 0.f, 1e-4f);
	TestEqual(TEXT("no openings give zero glass airflow"), UWindListenerComponent::ComputeGlassAirflowShare({}), 0.f, 1e-4f);

	FWindRoomOpening FullPane = Windward;
	FullPane.TransmissionScale = UWindListenerComponent::ComputeGlassOpeningContribution(1.f, 1.f);
	TestEqual(TEXT("full transmission clamps the airflow share to 1"), UWindListenerComponent::ComputeGlassAirflowShare(MakeArrayView(&FullPane, 1)), 1.f, 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldRoomProfileTest, "WindField.Room.ProfileSimpleVsAdvanced", WindFieldRoomTestsPrivate::Flags)
bool FWindFieldRoomProfileTest::RunTest(const FString& Parameters)
{
	FWindProfileRow Simple;
	Simple.Mode = EWindProfileMode::Simple;
	Simple.WallShelter = 0.7f;
	Simple.RoomSkyThreshold = 0.85f;
	Simple.RoomOpeningGain = 0.1f;
	const FWindProfileRow SimpleResolved = Simple.Resolved();
	TestEqual(TEXT("Simple fixes RoomSkyThreshold = 0.3"), SimpleResolved.RoomSkyThreshold, 0.3f);
	TestEqual(TEXT("Simple fixes RoomOpenThreshold = 0.4"), SimpleResolved.RoomOpenThreshold, 0.4f);
	TestEqual(TEXT("Simple fixes OpeningRayThreshold = 0.6"), SimpleResolved.OpeningRayThreshold, 0.6f);
	TestEqual(TEXT("Simple fixes DownwindOpeningShare = 0.2"), SimpleResolved.DownwindOpeningShare, 0.2f);
	TestEqual(TEXT("Simple fixes SlitMaxWidth_m = 0.10"), SimpleResolved.SlitMaxWidth_m, 0.10f);
	TestEqual(TEXT("Simple at default WallShelter 0.7 gives RoomOpeningGain ~1.0"), SimpleResolved.RoomOpeningGain, 0.995f, 0.02f);

	FWindProfileRow HighShelter = Simple;
	HighShelter.WallShelter = 1.0f;
	FWindProfileRow LowShelter = Simple;
	LowShelter.WallShelter = 0.0f;
	TestTrue(TEXT("higher WallShelter increases RoomOpeningGain"),
		HighShelter.Resolved().RoomOpeningGain > LowShelter.Resolved().RoomOpeningGain);

	FWindProfileRow Advanced;
	Advanced.Mode = EWindProfileMode::Advanced;
	Advanced.RoomSkyThreshold = 0.45f;
	Advanced.RoomOpenThreshold = 0.55f;
	Advanced.OpeningRayThreshold = 0.75f;
	Advanced.DownwindOpeningShare = 0.15f;
	Advanced.SlitMaxWidth_m = 0.08f;
	Advanced.RoomOpeningGain = 1.5f;
	const FWindProfileRow AdvResolved = Advanced.Resolved();
	TestEqual(TEXT("Advanced preserves RoomSkyThreshold"), AdvResolved.RoomSkyThreshold, 0.45f);
	TestEqual(TEXT("Advanced preserves RoomOpenThreshold"), AdvResolved.RoomOpenThreshold, 0.55f);
	TestEqual(TEXT("Advanced preserves OpeningRayThreshold"), AdvResolved.OpeningRayThreshold, 0.75f);
	TestEqual(TEXT("Advanced preserves DownwindOpeningShare"), AdvResolved.DownwindOpeningShare, 0.15f);
	TestEqual(TEXT("Advanced preserves SlitMaxWidth_m"), AdvResolved.SlitMaxWidth_m, 0.08f);
	TestEqual(TEXT("Advanced preserves RoomOpeningGain"), AdvResolved.RoomOpeningGain, 1.5f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
