// Resonance (vortex lock-in), 3-voice singing chorus with hysteresis, multi-reactor glow and diameter jitter.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "WindFieldSubsystem.h"
#include "WindListenerComponent.h"
#include "WindReactorUserData.h"

namespace WindFieldResonanceTestsPrivate
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

// Resonance curve (peak on harmonics, drop to floor off-band), lock-in pitch holding and d_eff Strouhal identity.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldResonanceCurveTest, "WindField.Resonance.CurveAndLockIn", WindFieldResonanceTestsPrivate::Flags)
bool FWindFieldResonanceCurveTest::RunTest(const FString& Parameters)
{
	const float D = 14.f;         // power line diameter, mm
	const float F1 = 75.f;        // fundamental, Hz
	const float Width = 0.15f;    // +-15% lock-in band
	const int32 Harmonics = 4;

	// 1. Peaks on each harmonic 1..Harmonics: Gain = 1, locked, exact harmonic frequency, d_eff == physical d.
	for (int32 n = 1; n <= Harmonics; ++n)
	{
		const float TargetFreq = n * F1;
		const float SpeedPeak = TargetFreq * D / 200.f;
		const FWindResonanceResult Res = UWindListenerComponent::EvaluateResonance(SpeedPeak, D, F1, Width, Harmonics);
		TestEqual(FString::Printf(TEXT("h%d peak gain = 1"), n), Res.Gain, 1.f, 1e-4f);
		TestTrue(FString::Printf(TEXT("h%d peak locked"), n), Res.bLocked);
		TestEqual(FString::Printf(TEXT("h%d locked harmonic index"), n), Res.LockedHarmonic, n);
		TestEqual(FString::Printf(TEXT("h%d output freq = n*f1"), n), Res.OutputFreq_Hz, TargetFreq, 1e-3f);
		TestEqual(FString::Printf(TEXT("h%d peak d_eff = physical d"), n), Res.EffectiveDiameter_mm, D, 1e-3f);
	}

	// 2. Inside the +-15% lock-in band around h2 (150 Hz): pitch sticks to 150 Hz and 200*U/d_eff == 150 Hz.
	const float H2 = 2.f * F1;
	for (const float Factor : { 0.90f, 0.95f, 1.05f, 1.12f })
	{
		const float Speed = (H2 * Factor) * D / 200.f;
		const FWindResonanceResult Res = UWindListenerComponent::EvaluateResonance(Speed, D, F1, Width, Harmonics);
		TestTrue(FString::Printf(TEXT("factor %.2f: locked"), Factor), Res.bLocked);
		TestEqual(FString::Printf(TEXT("factor %.2f: locked to h2"), Factor), Res.LockedHarmonic, 2);
		TestEqual(FString::Printf(TEXT("factor %.2f: held at 150 Hz"), Factor), Res.OutputFreq_Hz, H2, 1e-3f);
		const float StrouhalFreq = 200.f * Speed / Res.EffectiveDiameter_mm;
		TestEqual(FString::Printf(TEXT("factor %.2f: d_eff reproduces 150 Hz via Strouhal"), Factor), StrouhalFreq, H2, 1e-2f);
		TestTrue(FString::Printf(TEXT("factor %.2f: gain above floor and below peak"), Factor),
			Res.Gain > UWindListenerComponent::ResonanceFloor + 0.1f && Res.Gain < 1.f);
	}

	// 3. Off-resonance (halfway between h1=75 and h2=150 -> ~106 Hz, and far above h4=300 -> 500 Hz): drops near floor, unlocked.
	const float MidFreq = FMath::Sqrt(F1 * H2);
	const float MidSpeed = MidFreq * D / 200.f;
	const FWindResonanceResult Trough = UWindListenerComponent::EvaluateResonance(MidSpeed, D, F1, Width, Harmonics);
	TestFalse(TEXT("trough between h1 and h2: not locked"), Trough.bLocked);
	TestEqual(TEXT("trough harmonic = 0"), Trough.LockedHarmonic, 0);
	TestTrue(TEXT("trough gain drops near floor"), Trough.Gain < UWindListenerComponent::ResonanceFloor + 0.05f);
	TestEqual(TEXT("trough pitch follows raw Strouhal"), Trough.OutputFreq_Hz, MidFreq, 1e-2f);
	TestEqual(TEXT("trough d_eff = physical d"), Trough.EffectiveDiameter_mm, D, 1e-3f);

	const float AboveSpeed = 500.f * D / 200.f;
	const FWindResonanceResult Above = UWindListenerComponent::EvaluateResonance(AboveSpeed, D, F1, Width, Harmonics);
	TestFalse(TEXT("above max harmonic: not locked"), Above.bLocked);
	TestTrue(TEXT("above max harmonic: near floor"), Above.Gain < UWindListenerComponent::ResonanceFloor + 0.05f);

	// 4. CompensatedDiameter: compensates MetaSound EdgeFront x1.5 / speed ramp so Strouhal still hits f_locked.
	const float GraphSpeedFront = 10.5f * 1.5f; // EdgeFront = 1.0 -> x1.5 speed in the graph
	const float CompD = UWindListenerComponent::CompensatedDiameter(H2, GraphSpeedFront);
	TestEqual(TEXT("compensated d_eff holds 150 Hz under EdgeFront x1.5"), 200.f * GraphSpeedFront / CompD, H2, 1e-2f);

	// 5. Regression: NaturalFrequency_Hz = 0 keeps exact legacy behavior across all speeds.
	for (const float U : { 4.f, 8.f, 11.2f, 16.f, 25.f })
	{
		const FWindResonanceResult Legacy = UWindListenerComponent::EvaluateResonance(U, D, 0.f, Width, Harmonics);
		TestEqual(FString::Printf(TEXT("f1=0 at %.1f m/s: gain = 1"), U), Legacy.Gain, 1.f);
		TestFalse(FString::Printf(TEXT("f1=0 at %.1f m/s: unlocked"), U), Legacy.bLocked);
		TestFalse(FString::Printf(TEXT("f1=0 at %.1f m/s: not pulling pitch"), U), Legacy.bPullingPitch);
		TestEqual(FString::Printf(TEXT("f1=0 at %.1f m/s: d_eff = raw d"), U), Legacy.EffectiveDiameter_mm, D);
		TestEqual(FString::Printf(TEXT("f1=0 at %.1f m/s: raw Strouhal freq"), U), Legacy.OutputFreq_Hz, 200.f * U / D, 1e-3f);
	}
	return true;
}

// Top-3 chorus selection, 1-second hold hysteresis, replacement margin and multi-reactor glow.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldChorusHysteresisTest, "WindField.Resonance.ChorusAndHysteresis", WindFieldResonanceTestsPrivate::Flags)
bool FWindFieldChorusHysteresisTest::RunTest(const FString& Parameters)
{
	TArray<FWindChorusSlot> Slots;

	// 1. Initial pick: top 3 of 5 candidates.
	TArray<FWindChorusCandidate> Cands = { { 1, 0.8f }, { 2, 0.7f }, { 3, 0.6f }, { 4, 0.5f }, { 5, 0.4f } };
	UWindListenerComponent::SelectChorusVoices(Slots, Cands, 0.2f);
	TestEqual(TEXT("3 slots"), Slots.Num(), UWindListenerComponent::MaxSingingVoices);
	TestEqual(TEXT("slot 0 = id 1"), Slots[0].ReactorId, 1);
	TestEqual(TEXT("slot 1 = id 2"), Slots[1].ReactorId, 2);
	TestEqual(TEXT("slot 2 = id 3"), Slots[2].ReactorId, 3);

	// 2. Within the 1 s hold window (dt = 0.2 s): even a much louder challenger does not evict active slots.
	Cands = { { 1, 0.8f }, { 2, 0.7f }, { 3, 0.6f }, { 4, 0.95f } };
	UWindListenerComponent::SelectChorusVoices(Slots, Cands, 0.2f);
	TestEqual(TEXT("during hold: slot 2 stays id 3"), Slots[2].ReactorId, 3);

	// 3. After >= 1 s hold expires: a marginally louder challenger (+10%, below 1.25x margin) still does not evict.
	Cands = { { 1, 0.8f }, { 2, 0.7f }, { 3, 0.6f }, { 4, 0.66f } };
	UWindListenerComponent::SelectChorusVoices(Slots, Cands, 1.0f);
	TestEqual(TEXT("after hold, +10% challenger rejected"), Slots[2].ReactorId, 3);

	// 4. After hold expires, a noticeably louder challenger (+40%, above 1.25x margin) replaces the weakest slot.
	Cands = { { 1, 0.8f }, { 2, 0.7f }, { 3, 0.6f }, { 4, 0.85f } };
	UWindListenerComponent::SelectChorusVoices(Slots, Cands, 0.2f);
	TestEqual(TEXT("after hold, +40% challenger takes weakest slot"), Slots[2].ReactorId, 4);
	TestTrue(TEXT("newly assigned slot gets a fresh hold"), Slots[2].HoldRemaining_s >= 0.99f);

	// 5. If an active voice goes silent, it vacates immediately even during its hold.
	Cands = { { 1, 0.8f }, { 2, 0.7f } };
	UWindListenerComponent::SelectChorusVoices(Slots, Cands, 0.2f);
	TestEqual(TEXT("slot 2 vacated when id 4 leaves range"), Slots[2].ReactorId, 0);

	// 6. Subsystem multi-reactor glow: up to 3 reactors sing at once (plain + ISM instances), dropped ones reset to 0.
	if (!TestNotNull(TEXT("GEngine"), GEngine))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("WindFieldChorusGlowTestWorld"));
	if (TestNotNull(TEXT("test world"), World))
	{
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		UWindFieldSubsystem* Wind = World->GetSubsystem<UWindFieldSubsystem>();
		if (TestNotNull(TEXT("subsystem"), Wind))
		{
			UWindReactorUserData* Data = NewObject<UWindReactorUserData>();
			Data->Diameter_mm = 2.f;
			Data->Radius_cm = 500.f;
			Data->GlowParameter = FName(TEXT("Glow"));
			Data->GlowCustomDataIndex = 0;
			Data->GlowBase = 1.f;
			Data->GlowScale = 10.f;
			Data->DiameterJitter = 0.15f;

			AActor* Host = World->SpawnActor<AActor>();
			UInstancedStaticMeshComponent* ISM = NewObject<UInstancedStaticMeshComponent>(Host);
			Host->SetRootComponent(ISM);
			ISM->RegisterComponent();
			for (int32 i = 0; i < 4; ++i)
			{
				ISM->AddInstance(FTransform(FVector(i * 100.f, 0.f, 0.f)), true);
			}
			Wind->RegisterReactor(ISM, 2.f, 500.f, nullptr, Data);
			const TArray<FWindReactorEntry>& Reactors = Wind->GetReactors();
			if (TestEqual(TEXT("4 ISM instances registered"), Reactors.Num(), 4))
			{
				const UWindFieldSubsystem::FWindSingingState Three[] = {
					{ Reactors[0].Id, 0.9f },
					{ Reactors[1].Id, 0.6f },
					{ Reactors[2].Id, 0.3f }
				};
				Wind->SetSingingReactors(Three);
				TestEqual(TEXT("instance 0 sings 0.9"), Wind->GetReactors()[0].Sing, 0.9f, 1e-4f);
				TestEqual(TEXT("instance 1 sings 0.6"), Wind->GetReactors()[1].Sing, 0.6f, 1e-4f);
				TestEqual(TEXT("instance 2 sings 0.3"), Wind->GetReactors()[2].Sing, 0.3f, 1e-4f);
				TestEqual(TEXT("instance 3 silent"), Wind->GetReactors()[3].Sing, 0.f, 1e-4f);
				// Custom data slot 0 updated for all three singing instances (GlowBase + GlowScale * Sing).
				if (TestEqual(TEXT("4 custom data entries"), ISM->PerInstanceSMCustomData.Num(), 4))
				{
					TestEqual(TEXT("instance 0 custom data glow"), ISM->PerInstanceSMCustomData[0], 1.f + 10.f * 0.9f, 0.05f);
					TestEqual(TEXT("instance 1 custom data glow"), ISM->PerInstanceSMCustomData[1], 1.f + 10.f * 0.6f, 0.05f);
					TestEqual(TEXT("instance 2 custom data glow"), ISM->PerInstanceSMCustomData[2], 1.f + 10.f * 0.3f, 0.05f);
					TestEqual(TEXT("instance 3 custom data at rest"), ISM->PerInstanceSMCustomData[3], 1.f, 0.05f);
				}

				// Wrapper SetSingingReactor silences the old chorus and lights only the single target.
				Wind->SetSingingReactor(Reactors[3].Id, 0.8f);
				TestEqual(TEXT("old instance 0 silenced"), Wind->GetReactors()[0].Sing, 0.f, 1e-4f);
				TestEqual(TEXT("old instance 1 silenced"), Wind->GetReactors()[1].Sing, 0.f, 1e-4f);
				TestEqual(TEXT("old instance 2 silenced"), Wind->GetReactors()[2].Sing, 0.f, 1e-4f);
				TestEqual(TEXT("new instance 3 sings 0.8"), Wind->GetReactors()[3].Sing, 0.8f, 1e-4f);
			}
		}
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	}
	return true;
}

// Per-instance diameter jitter: deterministic by instance index, bounded within +-DiameterJitter, spread across instances.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldDiameterJitterTest, "WindField.Resonance.DiameterJitter", WindFieldResonanceTestsPrivate::Flags)
bool FWindFieldDiameterJitterTest::RunTest(const FString& Parameters)
{
	const float Base = 2.f;
	const float Jitter = 0.15f;
	const float Lo = Base * (1.f - Jitter);
	const float Hi = Base * (1.f + Jitter);

	TestEqual(TEXT("INDEX_NONE: no jitter"), UWindFieldSubsystem::JitteredDiameter(Base, Jitter, INDEX_NONE), Base);
	TestEqual(TEXT("jitter 0: no jitter"), UWindFieldSubsystem::JitteredDiameter(Base, 0.f, 7), Base);

	float MinSeen = Hi + 1.f, MaxSeen = Lo - 1.f;
	TSet<int32> DistinctRounded;
	for (int32 i = 0; i < 144; ++i)
	{
		const float A = UWindFieldSubsystem::JitteredDiameter(Base, Jitter, i);
		const float B = UWindFieldSubsystem::JitteredDiameter(Base, Jitter, i);
		TestEqual(FString::Printf(TEXT("instance %d deterministic"), i), A, B);
		TestTrue(FString::Printf(TEXT("instance %d within [%.2f, %.2f] (got %.3f)"), i, Lo, Hi, A), A >= Lo - 1e-4f && A <= Hi + 1e-4f);
		MinSeen = FMath::Min(MinSeen, A);
		MaxSeen = FMath::Max(MaxSeen, A);
		DistinctRounded.Add(FMath::RoundToInt(A * 100.f));
	}
	TestTrue(TEXT("spread covers lower half of jitter band"), MinSeen < Base * (1.f - 0.7f * Jitter));
	TestTrue(TEXT("spread covers upper half of jitter band"), MaxSeen > Base * (1.f + 0.7f * Jitter));
	TestTrue(TEXT("many distinct diameters across 144 rods"), DistinctRounded.Num() >= 25);

	// Clamping at physical limits (0.5..100 mm).
	TestTrue(TEXT("clamped >= 0.5 mm"), UWindFieldSubsystem::JitteredDiameter(0.5f, 0.3f, 0) >= 0.5f);
	TestTrue(TEXT("clamped <= 100 mm"), UWindFieldSubsystem::JitteredDiameter(100.f, 0.3f, 0) <= 100.f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
