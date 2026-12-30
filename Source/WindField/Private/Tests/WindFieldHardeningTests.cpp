#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "WindAudioDriverComponent.h"
#include "WindFieldSettings.h"
#include "WindFieldTypes.h"
#include "WindListenerComponent.h"
#include "WindObstacleUserData.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldFrontClampTest, "WindField.Hardening.FrontProfileClamped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldFrontClampTest::RunTest(const FString& Parameters)
{
	FWindFront Front;
	Front.bActive = true;
	Front.Amplitude = 1.92f;
	Front.Position_cm = 0.f;
	Front.LeadWidth_cm = 400.f;
	Front.TailWidth_cm = 1500.f;
	Front.HalfWidth_cm = 0.f;

	const float Peak = Front.ProfileAt(0.f, 0.f);
	TestTrue(TEXT("ProfileAt never exceeds 1.0 even if Amplitude > 1"), Peak <= 1.f + KINDA_SMALL_NUMBER);
	TestEqual(TEXT("ProfileAt clamps high Amplitude to 1.0"), Peak, 1.f, 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldRoomHysteresisTest, "WindField.Hardening.RoomHysteresis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldRoomHysteresisTest::RunTest(const FString& Parameters)
{
	// Outdoors -> enters only below (0.30, 0.40)
	TestFalse(TEXT("outdoors at 0.35 / 0.35 stays outdoors"), UWindListenerComponent::IsInRoomWithHysteresis(false, 0.35f, 0.35f));
	TestTrue(TEXT("outdoors at 0.25 / 0.35 enters room"), UWindListenerComponent::IsInRoomWithHysteresis(false, 0.25f, 0.35f));

	// Indoors -> stays indoors inside the +0.10 margin (0.35 / 0.45)
	TestTrue(TEXT("indoors at 0.35 / 0.45 stays indoors (hysteresis)"), UWindListenerComponent::IsInRoomWithHysteresis(true, 0.35f, 0.45f));
	TestFalse(TEXT("indoors at 0.42 / 0.35 exits room (sky)"), UWindListenerComponent::IsInRoomWithHysteresis(true, 0.42f, 0.35f));
	TestFalse(TEXT("indoors at 0.20 / 0.52 exits room (omni)"), UWindListenerComponent::IsInRoomWithHysteresis(true, 0.20f, 0.52f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldVoidFallbackTest, "WindField.Hardening.VoidHeightFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldVoidFallbackTest::RunTest(const FString& Parameters)
{
	// Over void, GroundHeight_m falls back to ReferenceHeight_m -> HeightSpeedFactor must be 1.0 across all presets.
	TestEqual(TEXT("Default void fallback = 1.0"), UWindListenerComponent::HeightSpeedFactor(2.f, 0.03f, 2.f, 0.f), 1.f, 1e-4f);
	TestEqual(TEXT("City void fallback = 1.0"), UWindListenerComponent::HeightSpeedFactor(2.f, 1.0f, 2.f, 15.f), 1.f, 1e-4f);
	TestEqual(TEXT("Forest void fallback = 1.0"), UWindListenerComponent::HeightSpeedFactor(2.f, 0.5f, 2.f, 10.f), 1.f, 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldOverlapFrontsTest, "WindField.Hardening.TwoOverlappingFrontsBounded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldOverlapFrontsTest::RunTest(const FString& Parameters)
{
	FWindFront A, B;
	A.bActive = true; A.Amplitude = 0.8f; A.Position_cm = 0.f; A.LeadWidth_cm = 400.f; A.TailWidth_cm = 1500.f;
	B.bActive = true; B.Amplitude = 0.7f; B.Position_cm = 0.f; B.LeadWidth_cm = 400.f; B.TailWidth_cm = 1500.f;
	const float Combined = FMath::Clamp(A.ProfileAt(0.f, 0.f) + B.ProfileAt(0.f, 0.f), 0.f, 1.f);
	TestEqual(TEXT("Two overlapping fronts sum clamped to 1.0"), Combined, 1.f, 1e-4f);

	// Far apart: each front contributes independently without cancelling the other.
	B.Position_cm = -3000.f;
	const float TailSum = FMath::Clamp(A.ProfileAt(0.f, 0.f) + B.ProfileAt(0.f, 0.f), 0.f, 1.f);
	TestTrue(TEXT("Separated fronts stay strictly > single front A or equal at peak"), TailSum >= 0.8f - 1e-4f && TailSum <= 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldWindowPanTest, "WindField.V2.WindowOpeningPan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldWindowPanTest::RunTest(const FString& Parameters)
{
	// Listener facing +Y -> Right vector is +X.
	const FVector2D Right(1.f, 0.f);

	FWindRoomOpening RightWin;
	RightWin.Direction = FVector2D(1.f, 0.f);
	RightWin.Openness = 1.f;
	RightWin.WindWeight = 1.f;
	TestEqual(TEXT("Window on right -> pan +1"), UWindListenerComponent::ComputeOpeningPan({ RightWin }, Right), 1.f, 1e-4f);

	FWindRoomOpening LeftWin;
	LeftWin.Direction = FVector2D(-1.f, 0.f);
	LeftWin.Openness = 1.f;
	LeftWin.WindWeight = 1.f;
	TestEqual(TEXT("Window on left -> pan -1"), UWindListenerComponent::ComputeOpeningPan({ LeftWin }, Right), -1.f, 1e-4f);

	// Stronger upwind window on right dominates weaker downwind opening on left.
	LeftWin.WindWeight = 0.2f;
	const float WeightedPan = UWindListenerComponent::ComputeOpeningPan({ RightWin, LeftWin }, Right);
	TestTrue(TEXT("Windward right window dominates leeward left window"), WeightedPan > 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldSkyConeTest, "WindField.V21.SkyConeBalcony",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldSkyConeTest::RunTest(const FString& Parameters)
{
	const float AllClosed[4] = { 0.f, 0.f, 0.f, 0.f };
	const float AllOpen[4] = { 1.f, 1.f, 1.f, 1.f };
	const float BalconyUpwind[4] = { 1.f, 1.f, 0.f, 1.f }; // upwind + sides open, building behind closed
	const float LeewardOnly[4] = { 0.f, 0.f, 1.f, 0.f };

	TestEqual(TEXT("Sealed ceiling = 0"), UWindListenerComponent::ComputeSkyCone(0.f, AllClosed), 0.f, 1e-4f);
	TestEqual(TEXT("Open sky = 1"), UWindListenerComponent::ComputeSkyCone(1.f, AllOpen), 1.f, 1e-4f);

	const float BalconySky = UWindListenerComponent::ComputeSkyCone(0.f, BalconyUpwind);
	TestEqual(TEXT("Covered upwind balcony sky cone = 0.50"), BalconySky, 0.50f, 1e-4f);
	TestFalse(TEXT("Covered upwind balcony is not classified as indoors"),
		UWindListenerComponent::IsInRoom(BalconySky, 0.35f, 0.30f, 0.40f));

	const float LeeSky = UWindListenerComponent::ComputeSkyCone(0.f, LeewardOnly);
	TestTrue(TEXT("Upwind open canopy scores higher than leeward-only"), BalconySky > LeeSky);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldSecondaryOpeningTest, "WindField.V21.SecondaryCoupledOpening",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldSecondaryOpeningTest::RunTest(const FString& Parameters)
{
	const FVector2D WindDir(1.f, 0.f); // blowing +X -> upwind is -X
	const FVector2D ListenerRight(0.f, 1.f);

	FWindRoomOpening Direct;
	Direct.Direction = FVector2D(-1.f, 0.f);
	Direct.Openness = 1.f;
	Direct.Width_m = 1.5f;
	Direct.Height_m = 2.f;
	Direct.WindWeight = 1.f;
	Direct.TransmissionScale = 1.f;
	Direct.bRefined = true;

	FWindRoomOpening Coupled = Direct;
	Coupled.bIsSecondary = true;
	Coupled.TransmissionScale = 0.35f;

	const float DirectOpen = UWindListenerComponent::ComputeRoomOpening(true, { Direct }, WindDir, 0.2f, 1.f);
	const float CoupledOpen = UWindListenerComponent::ComputeRoomOpening(true, { Coupled }, WindDir, 0.2f, 1.f);
	TestTrue(TEXT("Coupled 1-bounce opening > 0"), CoupledOpen > 0.2f);
	TestTrue(TEXT("Coupled 1-bounce opening strictly quieter than direct window"), CoupledOpen < DirectOpen * 0.5f);

	// Secondary doorway on listener's right pans toward the doorway.
	Coupled.Direction = FVector2D(0.f, 1.f);
	TestEqual(TEXT("Secondary doorway on right pans +1"), UWindListenerComponent::ComputeOpeningPan({ Coupled }, ListenerRight), 1.f, 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldGlassTransmissionTest, "WindField.V21.GlassTransmissionAndResonance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldGlassTransmissionTest::RunTest(const FString& Parameters)
{
	const FVector2D WindDir(1.f, 0.f);
	const FVector2D ListenerRight(0.f, 1.f);

	const float GlassScale = UWindListenerComponent::ComputeGlassOpeningContribution(0.35f, 1.f);
	TestEqual(TEXT("Closed glass contribution = 0.35 * 0.30"), GlassScale, 0.105f, 1e-4f);

	FWindRoomOpening Glass;
	Glass.Direction = FVector2D(-1.f, 0.f);
	Glass.Openness = 1.f;
	Glass.Width_m = 1.5f;
	Glass.Height_m = 1.5f;
	Glass.WallThickness_m = 0.05f;
	Glass.WindWeight = 1.f;
	Glass.bIsGlass = true;
	Glass.TransmissionScale = GlassScale;
	Glass.bRefined = true;

	const float GlassOpen = UWindListenerComponent::ComputeRoomOpening(true, { Glass }, WindDir, 0.2f, 1.f);
	TestEqual(TEXT("Glass room opening matches AcousticTransmission * 0.30"), GlassOpen, 0.105f, 1e-4f);

	const float ResHz = UWindListenerComponent::ComputeRoomResonance_Hz(true, { Glass }, 80.f);
	TestEqual(TEXT("Closed glass does not trigger Helmholtz resonance"), ResHz, 0.f, 1e-4f);

	Glass.Direction = FVector2D(0.f, -1.f);
	TestEqual(TEXT("Closed glass on left pans -1"), UWindListenerComponent::ComputeOpeningPan({ Glass }, ListenerRight), -1.f, 1e-4f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldChannelVenturiTest, "WindField.V21.DirectionalChannelVenturi",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldChannelVenturiTest::RunTest(const FString& Parameters)
{
	const FVector2D WindX(1.f, 0.f);
	const FVector2D AlongWind(1.f, 0.f);
	const FVector2D AcrossWind(0.f, 1.f);
	const FVector2D DiagWind(0.70710678f, 0.70710678f);

	TestEqual(TEXT("Full canyon along wind -> MaxVenturi 1.20"),
		UWindListenerComponent::ComputeChannelVenturiFactor(1.f, AlongWind, WindX, 1.20f), 1.20f, 1e-4f);
	TestEqual(TEXT("Full canyon across wind -> 1.0 (no Venturi)"),
		UWindListenerComponent::ComputeChannelVenturiFactor(1.f, AcrossWind, WindX, 1.20f), 1.0f, 1e-4f);
	TestEqual(TEXT("No canyon -> 1.0"),
		UWindListenerComponent::ComputeChannelVenturiFactor(0.f, AlongWind, WindX, 1.20f), 1.0f, 1e-4f);
	TestEqual(TEXT("45-deg canyon -> cos^2=0.5 -> 1.10"),
		UWindListenerComponent::ComputeChannelVenturiFactor(1.f, DiagWind, WindX, 1.20f), 1.10f, 1e-3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldV21DefaultsTest, "WindField.V21.DefaultsAndTPSOrigin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldV21DefaultsTest::RunTest(const FString& Parameters)
{
	const FWindProfileRow DefaultProfile;
	TestEqual(TEXT("Default SecondaryOpeningScale = 0.35"), DefaultProfile.SecondaryOpeningScale, 0.35f, 1e-4f);
	TestEqual(TEXT("Default SkyConeAngle_deg = 25"), DefaultProfile.SkyConeAngle_deg, 25.f, 1e-4f);
	TestEqual(TEXT("Default ChannelVenturiMax = 1.20"), DefaultProfile.ChannelVenturiMax, 1.20f, 1e-4f);

	const UWindObstacleUserData* Obstacle = GetDefault<UWindObstacleUserData>();
	TestEqual(TEXT("Default AcousticTransmission = 0"), Obstacle->AcousticTransmission, 0.f, 1e-4f);

	const UWindListenerComponent* Listener = GetDefault<UWindListenerComponent>();
	TestFalse(TEXT("Default bSubterranean = false"), Listener->bSubterranean);
	TestEqual(TEXT("Default ChannelSpeedFactor = 1.0"), Listener->ChannelSpeedFactor, 1.f, 1e-4f);
	TestTrue(TEXT("TPS probe origin enum distinct from AudioListener"),
		EWindProbeOrigin::CharacterPositionCameraRotation != EWindProbeOrigin::AudioListener);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldV22AudioDriverAndVehicleTest, "WindField.V22.AudioDriverAndVehicleScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldV22AudioDriverAndVehicleTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("AudioDriver open calm -> 0.50"),
		UWindAudioDriverComponent::ComputeDrive(0.5f, 0.f, 0.45f, 1.f), 0.5f, 1e-4f);
	TestEqual(TEXT("AudioDriver open + full gust -> 0.95"),
		UWindAudioDriverComponent::ComputeDrive(0.5f, 1.f, 0.45f, 1.f), 0.95f, 1e-4f);
	TestEqual(TEXT("AudioDriver sheltered (exp=0) -> 0.0"),
		UWindAudioDriverComponent::ComputeDrive(0.8f, 1.f, 0.45f, 0.f), 0.f, 1e-4f);
	TestEqual(TEXT("AudioDriver clamped <= 1.0"),
		UWindAudioDriverComponent::ComputeDrive(0.9f, 1.f, 0.5f, 1.f), 1.f, 1e-4f);

	const UWindAudioDriverComponent* DriverCDO = GetDefault<UWindAudioDriverComponent>();
	TestTrue(TEXT("AudioDriver checks shelter by default"), DriverCDO->bCheckShelter);
	TestTrue(TEXT("AudioDriver drives volume by default"), DriverCDO->bDriveVolume);

	const UWindListenerComponent* ListenerCDO = GetDefault<UWindListenerComponent>();
	TestEqual(TEXT("Listener default MovementAirflowScale = 1.0"), ListenerCDO->MovementAirflowScale, 1.f, 1e-4f);
	return true;
}

// A slow frame at high speed must not look like a teleport: the wind of the movement would drop out and swell back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldListenerTeleportTest, "WindField.Hardening.ListenerTeleport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldListenerTeleportTest::RunTest(const FString& Parameters)
{
	FVector Velocity, LastRaw;
	const auto Reset = [&](const FVector& V) { Velocity = V; LastRaw = V; };
	const auto Step = [&](const FVector& Step_cm, float Dt) { return UWindListenerComponent::UpdateListenerVelocity(Velocity, LastRaw, Step_cm, Dt); };

	// Frame times recorded in PIE at a steady 120 km/h; the steps of 172 and 187 ms are longer than 5 m.
	const FVector Car(12000.f / 3.6f, 0.f, 0.f);
	Reset(Car);
	for (const float Dt : { 0.016f, 0.109f, 0.125f, 0.172f, 0.172f, 0.078f, 0.125f, 0.187f, 0.016f })
	{
		TestFalse(FString::Printf(TEXT("120 km/h, %.0f ms frame is not a teleport"), Dt * 1000.f), Step(Car * Dt, Dt));
		TestEqual(TEXT("120 km/h: the velocity holds through slow frames"), Velocity, Car, 1.f);
	}

	const FVector Fast(0.f, 30000.f / 3.6f, 0.f);
	Reset(Fast);
	TestFalse(TEXT("300 km/h, 200 ms hitch is not a teleport"), Step(Fast * 0.2f, 0.2f));
	TestEqual(TEXT("300 km/h: the velocity holds through the hitch"), Velocity, Fast, 1.f);

	// Constant 5 fps from a standstill: one frame at most is taken for a teleport, then the velocity builds up.
	Reset(FVector::ZeroVector);
	Step(Car * 0.2f, 0.2f);
	for (int32 i = 0; i < 10; ++i)
	{
		TestFalse(TEXT("steady 5 fps travel is motion"), Step(Car * 0.2f, 0.2f));
	}
	TestTrue(TEXT("steady 5 fps travel reaches the car speed"), Velocity.Equals(Car, 10.f));

	// Real teleports still reset, also in a slow frame and while driving.
	Reset(FVector::ZeroVector);
	TestTrue(TEXT("18 m jump in a 16 ms frame"), Step(FVector(1800.f, 0.f, 0.f), 0.016f));
	TestFalse(TEXT("standing after the jump"), Step(FVector::ZeroVector, 0.016f));
	TestTrue(TEXT("no velocity is left after the jump"), Velocity.IsNearlyZero());
	Reset(FVector::ZeroVector);
	TestTrue(TEXT("10 m jump in a 172 ms frame from a standstill"), Step(FVector(0.f, 1000.f, 0.f), 0.172f));
	Reset(Car);
	TestTrue(TEXT("10 m sideways jump in a 172 ms frame at 120 km/h"), Step(Car * 0.172f + FVector(0.f, 1000.f, 0.f), 0.172f));
	TestTrue(TEXT("the jump zeroes the driving velocity"), Velocity.IsZero());
	return true;
}

// Assets named only in the settings are invisible to the cooker: the list handed over to it must hold all of them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldSettingsAssetsTest, "WindField.Hardening.SettingsAssetsReachTheGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldSettingsAssetsTest::RunTest(const FString& Parameters)
{
	UWindFieldSettings* Settings = NewObject<UWindFieldSettings>();
	Settings->ProfileTable = FSoftObjectPath(TEXT("/WindField/Profiles/DT_WindProfile.DT_WindProfile"));
	Settings->FrontSound = FSoftObjectPath(TEXT("/WindField/MetaSounds/MS_Amb_GustFront.MS_Amb_GustFront"));
	Settings->FrontAttenuation = FSoftObjectPath(TEXT("/WindField/Audio/ATT_GustFront.ATT_GustFront"));
	Settings->ParameterCollection = FSoftObjectPath(TEXT("/WindField/Materials/MPC_Wind.MPC_Wind"));
	Settings->NiagaraParameterCollection = nullptr;

	TArray<FName> Packages = Settings->GetAssetPackages();
	TestEqual(TEXT("the four default assets"), Packages.Num(), 4);
	for (const FName Package : Packages)
	{
		TestTrue(FString::Printf(TEXT("%s is in the plugin"), *Package.ToString()), FPackageName::DoesPackageExist(Package.ToString()));
	}

	Settings->FrontSound = nullptr;
	Settings->ProfileTable = FSoftObjectPath(TEXT("/Game/Wind/DT_MyWind.DT_MyWind"));
	Packages = Settings->GetAssetPackages();
	TestEqual(TEXT("a cleared field is left out"), Packages.Num(), 3);
	TestTrue(TEXT("the project's own table is in"), Packages.Contains(FName(TEXT("/Game/Wind/DT_MyWind"))));
	TestFalse(TEXT("the replaced table is not"), Packages.Contains(FName(TEXT("/WindField/Profiles/DT_WindProfile"))));
	return true;
}

#endif
