// Automation tests: Session Frontend -> Automation -> "WindField", or
// UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests WindField; Quit" -unattended -nullrhi

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "WindFieldInterface.h"
#include "WindFieldSettings.h"
#include "WindFieldSubsystem.h"
#include "WindFieldTypes.h"
#include "WindListenerComponent.h"

namespace WindFieldTestsPrivate
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

// The gust front profile: amplitude at the front, steep leading edge, long tail.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldFrontProfileTest, "WindField.Front.Profile", WindFieldTestsPrivate::Flags)
bool FWindFieldFrontProfileTest::RunTest(const FString& Parameters)
{
	FWindFront Front;
	Front.bActive = true;
	Front.Amplitude = 0.8f;
	Front.Position_cm = 1000.f;
	Front.LeadWidth_cm = 400.f;
	Front.TailWidth_cm = 1500.f;

	TestEqual(TEXT("peak at the front"), Front.ProfileAt(1000.f), 0.8f, 1e-4f);
	TestEqual(TEXT("one lead width ahead = A/e"), Front.ProfileAt(1400.f), 0.8f / UE_EULERS_NUMBER, 1e-3f);
	TestEqual(TEXT("one tail width behind = A/e"), Front.ProfileAt(-500.f), 0.8f / UE_EULERS_NUMBER, 1e-3f);
	TestTrue(TEXT("leading edge is steeper than the tail"), Front.ProfileAt(1600.f) < Front.ProfileAt(400.f));

	Front.bActive = false;
	TestEqual(TEXT("inactive front is silent"), Front.ProfileAt(1000.f), 0.f);
	return true;
}

// Gusts depend only on the seed and the gust index: nothing to replicate, takes can be repeated.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldDeterminismTest, "WindField.Gusts.Determinism", WindFieldTestsPrivate::Flags)
bool FWindFieldDeterminismTest::RunTest(const FString& Parameters)
{
	const FWindProfileRow Profile;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const FWindGustDraw A = UWindFieldSubsystem::DrawGust(7, Index, Profile);
		const FWindGustDraw B = UWindFieldSubsystem::DrawGust(7, Index, Profile);
		TestEqual(FString::Printf(TEXT("gust %d pause"), Index), A.Pause_s, B.Pause_s);
		TestEqual(FString::Printf(TEXT("gust %d yaw"), Index), A.YawOffset_deg, B.YawOffset_deg);
		TestEqual(FString::Printf(TEXT("gust %d strength"), Index), A.Strength, B.Strength);
		TestTrue(TEXT("pause within the clamp"), A.Pause_s >= 0.3f * Profile.IntervalMin_s && A.Pause_s <= 2.5f * Profile.IntervalMax_s);
		TestTrue(TEXT("yaw within the jitter limit"), FMath::Abs(A.YawOffset_deg) <= Profile.YawJitter_deg);
		TestTrue(TEXT("strength within the clamp"), A.Strength >= 0.15f && A.Strength <= 1.6f);
	}
	const FWindGustDraw Seed7 = UWindFieldSubsystem::DrawGust(7, 0, Profile);
	const FWindGustDraw Seed8 = UWindFieldSubsystem::DrawGust(8, 0, Profile);
	TestTrue(TEXT("another seed gives another gust"), Seed7.YawOffset_deg != Seed8.YawOffset_deg || Seed7.Pause_s != Seed8.Pause_s);
	return true;
}

// Physical gust statistics: Poisson arrivals, gust factor from the turbulence intensity, Gaussian direction.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldGustStatisticsTest, "WindField.Gusts.Statistics", WindFieldTestsPrivate::Flags)
bool FWindFieldGustStatisticsTest::RunTest(const FString& Parameters)
{
	FWindProfileRow Profile;
	Profile.TurbulenceIntensity = 0.2f;
	constexpr int32 N = 4000;
	double SumPause = 0.0, SumPause2 = 0.0, SumYaw2 = 0.0, SumStrength = 0.0;
	for (int32 i = 0; i < N; ++i)
	{
		const FWindGustDraw D = UWindFieldSubsystem::DrawGust(42, i, Profile);
		SumPause += D.Pause_s;
		SumPause2 += D.Pause_s * D.Pause_s;
		SumYaw2 += D.YawOffset_deg * D.YawOffset_deg;
		SumStrength += D.Strength;
	}
	const double MeanPause = SumPause / N;
	const double CoV = FMath::Sqrt(SumPause2 / N - MeanPause * MeanPause) / MeanPause;
	const double SigmaYaw = FMath::Sqrt(SumYaw2 / N);
	const double ExpectedMean = 0.5 * (Profile.IntervalMin_s + Profile.IntervalMax_s);
	const double ExpectedSigma = FMath::RadiansToDegrees(FMath::Atan(0.75 * Profile.TurbulenceIntensity));
	AddInfo(FString::Printf(TEXT("mean pause %.2f s (expected ~%.2f), CoV %.2f, yaw sigma %.1f deg (expected %.1f), mean strength %.2f"),
		MeanPause, ExpectedMean, CoV, SigmaYaw, ExpectedSigma, SumStrength / N));
	// The clamp trims the exponential tails a little, so the mean sits within 15 %.
	TestTrue(TEXT("mean interval near (Min + Max) / 2"), FMath::Abs(MeanPause - ExpectedMean) < 0.15 * ExpectedMean);
	// Exponential pauses vary as much as their mean (CoV ~ 1); a uniform 8..20 s draw would give ~0.25.
	TestTrue(TEXT("pauses are Poisson-like (CoV > 0.7)"), CoV > 0.7);
	TestTrue(TEXT("yaw sigma = atan(0.75 Iu)"), FMath::Abs(SigmaYaw - ExpectedSigma) < 0.15 * ExpectedSigma);
	TestTrue(TEXT("mean strength ~1 at Iu 0.2 (g = 3)"), FMath::Abs(SumStrength / N - 1.0) < 0.1);

	// Rougher terrain, stronger gusts.
	Profile.TurbulenceIntensity = 0.3f;
	double SumRough = 0.0;
	for (int32 i = 0; i < N; ++i)
	{
		SumRough += UWindFieldSubsystem::DrawGust(42, i, Profile).Strength;
	}
	TestTrue(TEXT("town (Iu 0.3) gusts stronger than open country (Iu 0.2)"), SumRough / N > SumStrength / N * 1.3);
	return true;
}

// Air at the head: log wind profile, loudness law, flow across an element.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldAirflowTest, "WindField.Physics.Airflow", WindFieldTestsPrivate::Flags)
bool FWindFieldAirflowTest::RunTest(const FString& Parameters)
{
	// Log profile, open country (z0 = 3 cm), reference 2 m: 1 at ear height, ~1.55 on a 20 m tower, weaker near the ground.
	TestEqual(TEXT("height 2 m = reference"), UWindListenerComponent::HeightSpeedFactor(2.f, 0.03f, 2.f), 1.f, 1e-4f);
	TestEqual(TEXT("height 20 m"), UWindListenerComponent::HeightSpeedFactor(20.f, 0.03f, 2.f), FMath::Loge(20.f / 0.03f) / FMath::Loge(2.f / 0.03f), 1e-4f);
	TestTrue(TEXT("0.5 m is slower"), UWindListenerComponent::HeightSpeedFactor(0.5f, 0.03f, 2.f) < 0.75f);
	TestTrue(TEXT("town (z0 1 m) grows faster with height"),
		UWindListenerComponent::HeightSpeedFactor(20.f, 1.f, 2.f) > UWindListenerComponent::HeightSpeedFactor(20.f, 0.03f, 2.f));
	TestEqual(TEXT("z0 = 0 switches the profile off"), UWindListenerComponent::HeightSpeedFactor(30.f, 0.f, 2.f), 1.f);

	// Loudness: standing in the 0.6 wind sends 0.6; double the airflow = x4 amplitude (+12 dB); exponent 0 = game intensity.
	FWindProfileRow Profile;
	const float URef = FMath::Lerp(Profile.WindMin_ms, Profile.WindMax_ms, 0.6f);
	TestEqual(TEXT("standing in the reference wind"), UWindListenerComponent::HeadIntensity(URef, Profile, 0.3f), 0.6f, 1e-4f);
	TestEqual(TEXT("half the airflow = a quarter"), UWindListenerComponent::HeadIntensity(URef * 0.5f, Profile, 0.3f), 0.15f, 1e-4f);
	TestEqual(TEXT("clamped at 2"), UWindListenerComponent::HeadIntensity(URef * 3.f, Profile, 0.3f), 2.f, 1e-4f);
	Profile.LoudnessExponent = 0.f;
	TestEqual(TEXT("exponent 0 keeps the game's intensity"), UWindListenerComponent::HeadIntensity(URef * 3.f, Profile, 0.3f), 0.3f);

	// Flow across an element.
	const FVector Wind = FVector::YAxisVector;
	TestEqual(TEXT("cable along the wind is silent"), UWindFieldSubsystem::CrossFlowFactor(FVector::YAxisVector, Wind), 0.f, 1e-4f);
	TestEqual(TEXT("cable across the wind sings"), UWindFieldSubsystem::CrossFlowFactor(FVector::XAxisVector, Wind), 1.f, 1e-4f);
	TestEqual(TEXT("vertical rod sings in any horizontal wind"), UWindFieldSubsystem::CrossFlowFactor(FVector::ZAxisVector, Wind), 1.f, 1e-4f);
	TestEqual(TEXT("45 degrees"), UWindFieldSubsystem::CrossFlowFactor(FVector(1.f, 1.f, 0.f).GetSafeNormal(), Wind), UE_INV_SQRT_2, 1e-3f);
	TestEqual(TEXT("omni (zero axis)"), UWindFieldSubsystem::CrossFlowFactor(FVector::ZeroVector, Wind), 1.f);
	return true;
}

// The contract for sound designers: interface name and the ten inputs of v1.0.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldInterfaceTest, "WindField.Interface.Contract", WindFieldTestsPrivate::Flags)
bool FWindFieldInterfaceTest::RunTest(const FString& Parameters)
{
	Audio::FParameterInterfacePtr Interface = WindFieldInterface::GetInterface(0);
	if (!TestTrue(TEXT("interface exists"), Interface.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("interface name"), Interface->GetName(), FName(TEXT("Wind")));
	TestEqual(TEXT("ten inputs"), Interface->GetInputs().Num(), 10);
	TSet<FName> Names;
	for (const Audio::FParameterInterface::FInput& Input : Interface->GetInputs())
	{
		Names.Add(Input.InitValue.ParamName);
	}
	for (const FName& Expected : { WindFieldInterface::Inputs::Intensity, WindFieldInterface::Inputs::Speed,
		WindFieldInterface::Inputs::Exposure, WindFieldInterface::Inputs::Channel, WindFieldInterface::Inputs::Balance,
		WindFieldInterface::Inputs::EdgeAmount, WindFieldInterface::Inputs::EdgeDiameter, WindFieldInterface::Inputs::FrontGust,
		WindFieldInterface::Inputs::EdgeFront, WindFieldInterface::Inputs::FrontStrength })
	{
		TestTrue(FString::Printf(TEXT("input %s"), *Expected.ToString()), Names.Contains(Expected));
	}
	return true;
}

// Versions side by side: 1.0 and 1.1 registered at once, 1.1 = 1.0 untouched + seven new inputs whose defaults
// keep a v1.1 sound without a listener identical to v1.0. Expected values are literals on purpose: a changed
// default or name in the code must fail here, not silently move the contract.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldInterfaceVersionsTest, "WindField.Interface.Versions", WindFieldTestsPrivate::Flags)
bool FWindFieldInterfaceVersionsTest::RunTest(const FString& Parameters)
{
	using FInput = Audio::FParameterInterface::FInput;
	namespace Inputs = WindFieldInterface::Inputs;

	// 1. Both versions are in the audio parameter interface registry, once each, and they are the plugin's own
	// objects (the MetaSound frontend mirrors this registry through RegisterExternalInterfaces, keyed
	// "Wind_1.0" / "Wind_1.1"; a second object with the same version would overwrite the frontend entry).
	TMap<int32, int32> RegisteredMinor;
	int32 ForeignObjects = 0;
	Audio::IAudioParameterInterfaceRegistry::Get().IterateInterfaces([&RegisteredMinor, &ForeignObjects](Audio::FParameterInterfacePtr Interface)
	{
		if (Interface.IsValid() && Interface->GetName() == FName(TEXT("Wind")))
		{
			RegisteredMinor.FindOrAdd(Interface->GetVersion().Major * 100 + Interface->GetVersion().Minor)++;
			if (Interface != WindFieldInterface::GetInterface(Interface->GetVersion().Minor))
			{
				++ForeignObjects;
			}
		}
	});
	TestEqual(TEXT("Wind 1.0 registered once"), RegisteredMinor.FindRef(100), 1);
	TestEqual(TEXT("Wind 1.1 registered once"), RegisteredMinor.FindRef(101), 1);
	TestEqual(TEXT("no other Wind versions"), RegisteredMinor.Num(), 2);
	TestEqual(TEXT("registered objects are the plugin's GetInterface() objects"), ForeignObjects, 0);
	TestEqual(TEXT("latest minor version"), WindFieldInterface::LatestMinorVersion, 1);
	TestEqual(TEXT("the listener's v1.1 gate is minor 1"), WindFieldInterface::MinorVersionRoomAndChorus, 1);
	TestFalse(TEXT("no version 1.2"), WindFieldInterface::GetInterface(2).IsValid());

	Audio::FParameterInterfacePtr V10 = WindFieldInterface::GetInterface(0);
	Audio::FParameterInterfacePtr V11 = WindFieldInterface::GetInterface(1);
	if (!TestTrue(TEXT("both versions exist"), V10.IsValid() && V11.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("1.0 version number"), V10->GetVersion().Major * 100 + V10->GetVersion().Minor, 100);
	TestEqual(TEXT("1.1 version number"), V11->GetVersion().Major * 100 + V11->GetVersion().Minor, 101);
	TestEqual(TEXT("1.1 name"), V11->GetName(), FName(TEXT("Wind")));

	// 2. Input counts.
	TestEqual(TEXT("1.0 has 10 inputs"), V10->GetInputs().Num(), 10);
	TestEqual(TEXT("1.1 has 17 inputs"), V11->GetInputs().Num(), 17);

	// 3. Names and defaults. Every input is a Float.
	struct FExpected { const TCHAR* Name; const FName& Constant; float Default; };
	const FExpected ExpectedV10[] =
	{
		{ TEXT("Wind.Intensity"), Inputs::Intensity, 0.6f },
		{ TEXT("Wind.Speed"), Inputs::Speed, 11.2f },
		{ TEXT("Wind.Exposure"), Inputs::Exposure, 1.f },
		{ TEXT("Wind.Channel"), Inputs::Channel, 0.f },
		{ TEXT("Wind.Balance"), Inputs::Balance, 0.f },
		{ TEXT("Wind.EdgeAmount"), Inputs::EdgeAmount, 0.f },
		{ TEXT("Wind.EdgeDiameter"), Inputs::EdgeDiameter, 3.f },
		{ TEXT("Wind.FrontGust"), Inputs::FrontGust, 0.f },
		{ TEXT("Wind.EdgeFront"), Inputs::EdgeFront, 0.f },
		{ TEXT("Wind.FrontStrength"), Inputs::FrontStrength, 0.f },
	};
	const FExpected ExpectedNew[] =
	{
		{ TEXT("Wind.Edge2Amount"), Inputs::Edge2Amount, 0.f },
		{ TEXT("Wind.Edge2Diameter"), Inputs::Edge2Diameter, 3.f },
		{ TEXT("Wind.Edge3Amount"), Inputs::Edge3Amount, 0.f },
		{ TEXT("Wind.Edge3Diameter"), Inputs::Edge3Diameter, 3.f },
		{ TEXT("Wind.GustEnvelope"), Inputs::GustEnvelope, -1.f },
		{ TEXT("Wind.Opening"), Inputs::Opening, 0.f },
		{ TEXT("Wind.RoomResonance"), Inputs::RoomResonance, 0.f },
	};

	auto FindInput = [](const Audio::FParameterInterfacePtr& Interface, FName Name) -> const FInput*
	{
		return Interface->GetInputs().FindByPredicate([Name](const FInput& Input) { return Input.InitValue.ParamName == Name; });
	};
	auto CheckInput = [this, &FindInput](const Audio::FParameterInterfacePtr& Interface, const TCHAR* Version, const FExpected& Expected)
	{
		const FName Name(Expected.Name);
		TestEqual(FString::Printf(TEXT("%s: constant for %s"), Version, Expected.Name), Expected.Constant, Name);
		const FInput* Input = FindInput(Interface, Name);
		if (TestNotNull(FString::Printf(TEXT("%s: has %s"), Version, Expected.Name), Input))
		{
			TestEqual(FString::Printf(TEXT("%s: %s is Float"), Version, Expected.Name), Input->InitValue.ParamType, EAudioParameterType::Float);
			TestEqual(FString::Printf(TEXT("%s: %s default"), Version, Expected.Name), Input->InitValue.FloatParam, Expected.Default, 1e-6f);
		}
	};

	for (const FExpected& Expected : ExpectedV10)
	{
		CheckInput(V10, TEXT("1.0"), Expected);
		CheckInput(V11, TEXT("1.1"), Expected);
	}
	for (const FExpected& Expected : ExpectedNew)
	{
		CheckInput(V11, TEXT("1.1"), Expected);
		TestNull(FString::Printf(TEXT("1.0 does not have %s"), Expected.Name), FindInput(V10, FName(Expected.Name)));
	}

	// 4. The listener sends the same defaults the interface declares (Defaults:: is what it sends today).
	TestEqual(TEXT("sent Edge amount = declared"), WindFieldInterface::Defaults::EdgeAmount, 0.f);
	TestEqual(TEXT("sent Edge diameter = declared"), WindFieldInterface::Defaults::EdgeDiameter_mm, 3.f);
	TestEqual(TEXT("sent GustEnvelope = declared"), WindFieldInterface::Defaults::GustEnvelope, -1.f);
	TestEqual(TEXT("sent Opening = declared"), WindFieldInterface::Defaults::Opening, 0.f);
	TestEqual(TEXT("sent RoomResonance = declared"), WindFieldInterface::Defaults::RoomResonance_Hz, 0.f);

	// 5. A null sound implements nothing.
	TestEqual(TEXT("null sound: no version"), WindFieldInterface::GetImplementedMinorVersion(nullptr), static_cast<int32>(INDEX_NONE));
	TestFalse(TEXT("null sound: not implemented"), WindFieldInterface::IsImplementedBy(nullptr));
	return true;
}

// Reactor registry: plain components and instances, the spatial grid finds exactly those within the cull distance.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldReactorGridTest, "WindField.Reactors.GridAndInstances", WindFieldTestsPrivate::Flags)
bool FWindFieldReactorGridTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("WindFieldTestWorld"));
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);

	UWindFieldSubsystem* Wind = World->GetSubsystem<UWindFieldSubsystem>();
	if (TestNotNull(TEXT("subsystem in a game world"), Wind))
	{
		const float Cull = GetDefault<UWindFieldSettings>()->ReactorCullDistance_cm;
		auto SpawnMesh = [World](const FVector& Location)
		{
			AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator);
			return Actor ? Actor->GetStaticMeshComponent() : nullptr;
		};
		Wind->RegisterReactor(SpawnMesh(FVector(0.2f * Cull, 0.f, 0.f)), 3.f, 900.f, nullptr);   // near
		Wind->RegisterReactor(SpawnMesh(FVector(5.f * Cull, 0.f, 0.f)), 3.f, 900.f, nullptr);    // far

		AActor* Host = World->SpawnActor<AActor>();
		UInstancedStaticMeshComponent* ISM = NewObject<UInstancedStaticMeshComponent>(Host);
		Host->SetRootComponent(ISM);
		ISM->RegisterComponent();
		ISM->AddInstance(FTransform(FVector(0.f, 0.3f * Cull, 0.f)), true);   // near
		ISM->AddInstance(FTransform(FVector(0.f, -0.5f * Cull, 0.f)), true);  // near
		ISM->AddInstance(FTransform(FVector(0.f, 3.f * Cull, 0.f)), true);    // far
		Wind->RegisterReactor(ISM, 12.f, 600.f, nullptr);

		int32 InRange = 0;
		TestEqual(TEXT("registered: 2 components + 3 instances"), Wind->GetReactorCount(InRange), 5);

		Wind->SetListenerView(FVector::ZeroVector, FRotator::ZeroRotator);
		Wind->Tick(0.1f);
		Wind->GetReactorCount(InRange);
		TestEqual(TEXT("in range: 1 component + 2 instances"), InRange, 3);

		Wind->SetListenerView(FVector(5.f * Cull, 0.f, 0.f), FRotator::ZeroRotator);
		Wind->Tick(0.1f);
		Wind->GetReactorCount(InRange);
		TestEqual(TEXT("listener moved: only the far component"), InRange, 1);

		Wind->UnregisterReactor(ISM);
		TestEqual(TEXT("unregistering the ISM removes its instances"), Wind->GetReactorCount(InRange), 2);
	}

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

// The first distance query of a run waits for the disk, so every different reactor mesh is asked once when the level starts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldReactorWarmUpTest, "WindField.Reactors.WarmUp", WindFieldTestsPrivate::Flags)
bool FWindFieldReactorWarmUpTest::RunTest(const FString& Parameters)
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("WindFieldWarmUpWorld"));
	if (!TestNotNull(TEXT("cube"), Cube) || !TestNotNull(TEXT("cylinder"), Cylinder) || !TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);

	UWindFieldSubsystem* Wind = World->GetSubsystem<UWindFieldSubsystem>();
	if (TestNotNull(TEXT("subsystem in a game world"), Wind))
	{
		TestEqual(TEXT("no reactors: nothing to ask"), Wind->WarmUpReactorQueries(), 0);

		auto SpawnMesh = [World](UStaticMesh* Mesh, const FVector& Location)
		{
			AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator);
			Actor->SetMobility(EComponentMobility::Movable);
			Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
			return Actor;
		};
		AStaticMeshActor* CubeActor = SpawnMesh(Cube, FVector::ZeroVector);
		AStaticMeshActor* CylinderActor = SpawnMesh(Cylinder, FVector(1000.f, 0.f, 0.f));
		Wind->RegisterReactor(CubeActor->GetStaticMeshComponent(), 3.f, 900.f, nullptr);
		Wind->RegisterReactor(CylinderActor->GetStaticMeshComponent(), 3.f, 900.f, nullptr);
		Wind->RegisterReactor(SpawnMesh(Cube, FVector(2000.f, 0.f, 0.f))->GetStaticMeshComponent(), 3.f, 900.f, nullptr);

		AActor* Host = World->SpawnActor<AActor>();
		UInstancedStaticMeshComponent* ISM = NewObject<UInstancedStaticMeshComponent>(Host);
		ISM->SetStaticMesh(Cube);
		Host->SetRootComponent(ISM);
		ISM->RegisterComponent();
		ISM->AddInstance(FTransform(FVector(0.f, 1000.f, 0.f)), true);
		ISM->AddInstance(FTransform(FVector(0.f, 2000.f, 0.f)), true);
		Wind->RegisterReactor(ISM, 12.f, 600.f, nullptr);

		TestEqual(TEXT("5 reactors of 2 meshes: 2 queries"), Wind->WarmUpReactorQueries(), 2);

		// The query really reaches the collision (150 cm to the cube's face), not the fallback to the pivot (200 cm).
		FVector Point;
		TestEqual(TEXT("distance to the face"), Wind->GetReactorClosestPoint(Wind->GetReactors()[0], FVector(200.f, 0.f, 0.f), Point), 150.f, 1.f);

		CylinderActor->Destroy();
		TestEqual(TEXT("a destroyed reactor is not asked"), Wind->WarmUpReactorQueries(), 1);
	}

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
