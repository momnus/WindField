#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "WindAudioDriverComponent.h"
#include "WindFieldSubsystem.h"
#include "WindFieldTypes.h"
#include "WindNiagaraDriverComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	FWindSample MakeSample(float Speed_ms, float Intensity, float FrontGust)
	{
		FWindSample S;
		S.Direction = FVector(0.f, 1.f, 0.f);
		S.Speed_ms = Speed_ms;
		S.Intensity = Intensity;
		S.FrontGust = FrontGust;
		return S;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldNiagaraDriverEvaluateTest, "WindField.V24.NiagaraDriverEvaluate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldNiagaraDriverEvaluateTest::RunTest(const FString& Parameters)
{
	const UWindNiagaraDriverComponent* D = GetDefault<UWindNiagaraDriverComponent>();

	const FWindNiagaraDrive Calm = D->Evaluate(MakeSample(0.f, 0.f, 0.f), 1.f);
	TestEqual(TEXT("Calm: no velocity"), (float)Calm.Velocity.Size(), 0.f, 1e-3f);
	TestEqual(TEXT("Calm: drive 0"), Calm.Drive, 0.f, 1e-4f);
	TestEqual(TEXT("Calm: spawn rate = MinSpawnRate"), Calm.SpawnRate, D->MinSpawnRate, 1e-3f);
	TestEqual(TEXT("Calm: turbulence = TurbulenceMin"), Calm.Turbulence, D->TurbulenceMin, 1e-3f);

	const FWindNiagaraDrive Open = D->Evaluate(MakeSample(10.f, 0.5f, 0.f), 1.f);
	TestEqual(TEXT("Open 10 m/s: 1000 cm/s along the wind"), (float)Open.Velocity.Y, 1000.f, 1e-2f);
	TestEqual(TEXT("Open: velocity stays horizontal"), (float)Open.Velocity.Z, 0.f, 1e-4f);
	TestEqual(TEXT("Open: drive matches the audio driver"), Open.Drive,
		UWindAudioDriverComponent::ComputeDrive(0.5f, 0.f, D->GustBoost, 1.f), 1e-4f);

	const FWindNiagaraDrive Gust = D->Evaluate(MakeSample(10.f, 0.5f, 1.f), 1.f);
	TestTrue(TEXT("Gust: faster than open"), Gust.Velocity.Y > Open.Velocity.Y);
	TestTrue(TEXT("Gust: more particles than open"), Gust.SpawnRate > Open.SpawnRate);
	TestEqual(TEXT("Gust: gust passed through"), Gust.Gust, 1.f, 1e-4f);

	// Sheltered sample as SampleWindWithShelter returns it: intensity and gust already scaled by exposure.
	const FWindNiagaraDrive Sheltered = D->Evaluate(MakeSample(3.f, 0.5f * 0.1f, 1.f * 0.1f), 0.1f);
	TestTrue(TEXT("Sheltered: much slower than open"), Sheltered.Velocity.Size() < 0.15f * Open.Velocity.Size());
	TestTrue(TEXT("Sheltered: few particles"), Sheltered.SpawnRate < 0.1f * D->MaxSpawnRate);

	const FWindNiagaraDrive Storm = D->Evaluate(MakeSample(30.f, 1.f, 1.f), 1.f);
	TestEqual(TEXT("Storm: drive clamped to 1"), Storm.Drive, 1.f, 1e-4f);
	TestEqual(TEXT("Storm: spawn rate = MaxSpawnRate"), Storm.SpawnRate, D->MaxSpawnRate, 1e-3f);
	TestEqual(TEXT("Storm: turbulence = TurbulenceMax"), Storm.Turbulence, D->TurbulenceMax, 1e-3f);

	const FWindNiagaraDrive Bad = D->Evaluate(MakeSample(-5.f, 2.f, -1.f), 3.f);
	TestEqual(TEXT("Negative speed gives no velocity"), (float)Bad.Velocity.Size(), 0.f, 1e-3f);
	TestTrue(TEXT("Out-of-range inputs stay in 0..1"), Bad.Drive <= 1.f && Bad.Gust >= 0.f && Bad.Exposure <= 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldNiagaraDriverDefaultsTest, "WindField.V24.NiagaraDriverDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldNiagaraDriverDefaultsTest::RunTest(const FString& Parameters)
{
	const UWindNiagaraDriverComponent* D = GetDefault<UWindNiagaraDriverComponent>();
	TestTrue(TEXT("Checks shelter by default"), D->bCheckShelter);
	TestEqual(TEXT("Velocity parameter name"), D->VelocityParameter, FName(TEXT("WindVelocity")));
	TestEqual(TEXT("Drive parameter name"), D->DriveParameter, FName(TEXT("WindDrive")));
	TestEqual(TEXT("Spawn rate parameter name"), D->SpawnRateParameter, FName(TEXT("WindSpawnRate")));
	TestTrue(TEXT("Max spawn rate above min"), D->MaxSpawnRate > D->MinSpawnRate);
	return true;
}

// Two Wind Listeners in one world: only the first drives the shared state, and the second leaving does not reset it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldPrimaryListenerTest, "WindField.V24.PrimaryListener",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWindFieldPrimaryListenerTest::RunTest(const FString& Parameters)
{
	UWindFieldSubsystem* Wind = NewObject<UWindFieldSubsystem>(GetTransientPackage());
	const UObject* First = NewObject<UWindAudioDriverComponent>(GetTransientPackage());
	const UObject* Second = NewObject<UWindAudioDriverComponent>(GetTransientPackage());

	TestFalse(TEXT("Null never becomes primary"), Wind->ClaimPrimaryListener(nullptr));
	TestTrue(TEXT("First listener becomes primary"), Wind->ClaimPrimaryListener(First));
	TestFalse(TEXT("Second listener does not take over"), Wind->ClaimPrimaryListener(Second));
	TestTrue(TEXT("First listener stays primary"), Wind->ClaimPrimaryListener(First));

	Wind->ReleasePrimaryListener(Second);
	TestTrue(TEXT("Second listener leaving keeps the first primary"), Wind->IsPrimaryListener(First));

	Wind->ReleasePrimaryListener(First);
	TestFalse(TEXT("Released listener is not primary"), Wind->IsPrimaryListener(First));
	TestTrue(TEXT("Second listener takes over after the first leaves"), Wind->ClaimPrimaryListener(Second));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
