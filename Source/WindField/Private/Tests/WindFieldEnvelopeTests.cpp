// Automation tests for Stage C: finite lateral front width, unified von Karman gust envelope, and front coincidence.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "WindFieldSubsystem.h"
#include "WindFieldTypes.h"

namespace WindFieldEnvelopeTestsPrivate
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
}

// 1. Lateral profile: center = 1, +-HalfWidth = 1/e, +-60 m ~ 0 at default width, shifted center, deterministic offset.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldLateralWidthTest, "WindField.Front.LateralWidth", WindFieldEnvelopeTestsPrivate::Flags)
bool FWindFieldLateralWidthTest::RunTest(const FString& Parameters)
{
	const FWindProfileRow DefaultProfile = FWindProfileRow().Resolved();
	TestEqual(TEXT("Simple default Gustiness 0.5 resolves FrontWidthFactor to 1.5"), DefaultProfile.FrontWidthFactor, 1.5f, 1e-4f);

	FWindProfileRow Smooth, Ragged;
	Smooth.Gustiness = 0.1f;
	Ragged.Gustiness = 0.9f;
	TestTrue(TEXT("smoother wind gives wider fronts"), Smooth.Resolved().FrontWidthFactor > Ragged.Resolved().FrontWidthFactor);

	FWindProfileRow Advanced;
	Advanced.Mode = EWindProfileMode::Advanced;
	Advanced.Gustiness = 0.9f;
	Advanced.FrontWidthFactor = 3.25f;
	TestEqual(TEXT("Advanced mode keeps manual FrontWidthFactor"), Advanced.Resolved().FrontWidthFactor, 3.25f, 1e-4f);

	// Default wind U = 11.2 m/s, GustDuration = 3 s => total length = 33.6 m, FrontWidthFactor = 1.5 => width = 50.4 m, half-width = 25.2 m.
	const float Length_cm = 11.2f * 100.f * 3.f;
	FWindFront Front;
	Front.bActive = true;
	Front.Amplitude = 1.f;
	Front.Position_cm = 1000.f;
	Front.LeadWidth_cm = 0.25f * Length_cm;
	Front.TailWidth_cm = 0.75f * Length_cm;
	Front.HalfWidth_cm = 0.5f * DefaultProfile.FrontWidthFactor * Length_cm;
	Front.LateralOffset_cm = 0.f;

	TestEqual(TEXT("peak at center (cross = 0)"), Front.ProfileAt(1000.f, 0.f), 1.f, 1e-4f);
	TestEqual(TEXT("1/e at +HalfWidth"), Front.ProfileAt(1000.f, Front.HalfWidth_cm), 1.f / UE_EULERS_NUMBER, 1e-3f);
	TestEqual(TEXT("1/e at -HalfWidth"), Front.ProfileAt(1000.f, -Front.HalfWidth_cm), 1.f / UE_EULERS_NUMBER, 1e-3f);
	TestTrue(TEXT("+60 m laterally is nearly 0 at default width"), Front.ProfileAt(1000.f, 6000.f) < 0.01f);
	TestTrue(TEXT("-60 m laterally is nearly 0 at default width"), Front.ProfileAt(1000.f, -6000.f) < 0.01f);

	// Shifted band center & rotated direction in world coordinates.
	Front.Yaw_deg = 90.f;
	Front.Direction = FVector(0.f, 1.f, 0.f);
	Front.Origin = FVector::ZeroVector;
	Front.LateralOffset_cm = 1500.f; // shifted 15 m toward Right = (-1, 0, 0)
	const FVector BandCenter = Front.Origin + Front.Direction * Front.Position_cm + Front.Right() * Front.LateralOffset_cm;
	TestEqual(TEXT("world ProfileAt peaks at shifted band center"), Front.ProfileAt(BandCenter), 1.f, 1e-4f);
	TestTrue(TEXT("60 m to the right of shifted center is ~0"), Front.ProfileAt(BandCenter + Front.Right() * 6000.f) < 0.01f);
	TestTrue(TEXT("60 m to the left of shifted center is ~0"), Front.ProfileAt(BandCenter - Front.Right() * 6000.f) < 0.01f);

	// HalfWidth_cm = 0 preserves infinite plane.
	Front.HalfWidth_cm = 0.f;
	TestEqual(TEXT("HalfWidth 0 keeps infinite plane at 60 m side"), Front.ProfileAt(1000.f, 6000.f), 1.f, 1e-4f);

	// LateralOffsetNorm is deterministic per (Seed, Index) and varies across indices / seeds.
	const FWindGustDraw G0A = UWindFieldSubsystem::DrawGust(1234, 0, DefaultProfile);
	const FWindGustDraw G0B = UWindFieldSubsystem::DrawGust(1234, 0, DefaultProfile);
	const FWindGustDraw G1 = UWindFieldSubsystem::DrawGust(1234, 1, DefaultProfile);
	const FWindGustDraw G0Seed2 = UWindFieldSubsystem::DrawGust(1235, 0, DefaultProfile);
	TestEqual(TEXT("lateral offset draw is deterministic"), G0A.LateralOffsetNorm, G0B.LateralOffsetNorm, 1e-6f);
	TestTrue(TEXT("lateral offset draw is bounded in [-1, 1]"), FMath::Abs(G0A.LateralOffsetNorm) <= 1.f);
	TestTrue(TEXT("different gust indices or seeds give different offsets"),
		!FMath::IsNearlyEqual(G0A.LateralOffsetNorm, G1.LateralOffsetNorm, 1e-4f)
		|| !FMath::IsNearlyEqual(G0A.LateralOffsetNorm, G0Seed2.LateralOffsetNorm, 1e-4f));
	return true;
}

// 2. Unified gust envelope: deterministic in (Seed, Time), EN 1991-1-4 length scale, sigma ~ Iu * U, -5/3 high-frequency slope.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldEnvelopeSpectrumTest, "WindField.Envelope.DeterminismAndSpectrum", WindFieldEnvelopeTestsPrivate::Flags)
bool FWindFieldEnvelopeSpectrumTest::RunTest(const FString& Parameters)
{
	// EN 1991-1-4 length scale: L(z) = 300 * (z / 200)^alpha, alpha = 0.67 + 0.05 ln(z0).
	const float AlphaOpen = 0.67f + 0.05f * FMath::Loge(0.03f);
	const float ExpectedLuOpen = 300.f * FMath::Pow(2.f / 200.f, AlphaOpen);
	TestEqual(TEXT("EN 1991-1-4 L_u(2 m, z0=0.03)"), UWindFieldSubsystem::IntegralLengthScale_m(2.f, 0.03f), ExpectedLuOpen, 1e-3f);
	TestTrue(TEXT("higher z gives larger L_u"), UWindFieldSubsystem::IntegralLengthScale_m(20.f, 0.03f) > ExpectedLuOpen);
	TestTrue(TEXT("rougher terrain gives smaller L_u at 2 m"),
		UWindFieldSubsystem::IntegralLengthScale_m(2.f, 1.f) < ExpectedLuOpen);

	const FWindProfileRow Profile = FWindProfileRow().Resolved();
	const float U = 11.2f;

	// Determinism of SampleTurbulence_ms and ComputeGustEnvelope.
	for (float T : { 0.f, 3.7f, 25.4f, 118.2f })
	{
		const float A = UWindFieldSubsystem::SampleTurbulence_ms(1234, T, U, 0.2f, ExpectedLuOpen);
		const float B = UWindFieldSubsystem::SampleTurbulence_ms(1234, T, U, 0.2f, ExpectedLuOpen);
		TestEqual(FString::Printf(TEXT("turbulence deterministic at t=%.1f"), T), A, B, 1e-6f);
		const float EnvA = UWindFieldSubsystem::ComputeGustEnvelope(1234, T, Profile, U, 0.4f);
		const float EnvB = UWindFieldSubsystem::ComputeGustEnvelope(1234, T, Profile, U, 0.4f);
		TestEqual(FString::Printf(TEXT("envelope deterministic at t=%.1f"), T), EnvA, EnvB, 1e-6f);
		TestTrue(TEXT("envelope clamped in [0, 1]"), EnvA >= 0.f && EnvA <= 1.f);
	}
	const float Seed1 = UWindFieldSubsystem::SampleTurbulence_ms(1234, 12.5f, U, 0.2f, ExpectedLuOpen);
	const float Seed2 = UWindFieldSubsystem::SampleTurbulence_ms(5678, 12.5f, U, 0.2f, ExpectedLuOpen);
	TestTrue(TEXT("different seeds give different turbulence"), !FMath::IsNearlyEqual(Seed1, Seed2, 1e-4f));

	// Standard deviation sigma_u ~ Iu * U and scaling with Iu.
	constexpr int32 N = 8000;
	constexpr float Dt = 0.05f; // 20 Hz, 400 s
	auto MeasureStats = [&](float Iu, float& OutStdMs, float& OutEnvStd)
	{
		FWindProfileRow P = Profile;
		P.TurbulenceIntensity = Iu;
		double SumU = 0.0, SumU2 = 0.0, SumE = 0.0, SumE2 = 0.0;
		for (int32 i = 0; i < N; ++i)
		{
			const float T = i * Dt;
			const float Du = UWindFieldSubsystem::SampleTurbulence_ms(1234, T, U, Iu, ExpectedLuOpen);
			const float Env = UWindFieldSubsystem::ComputeGustEnvelope(1234, T, P, U, 0.f);
			SumU += Du;
			SumU2 += static_cast<double>(Du) * Du;
			SumE += Env;
			SumE2 += static_cast<double>(Env) * Env;
		}
		const double MeanU = SumU / N;
		const double MeanE = SumE / N;
		OutStdMs = static_cast<float>(FMath::Sqrt(FMath::Max(0.0, SumU2 / N - MeanU * MeanU)));
		OutEnvStd = static_cast<float>(FMath::Sqrt(FMath::Max(0.0, SumE2 / N - MeanE * MeanE)));
	};

	float Std02 = 0.f, EnvStd02 = 0.f, Std03 = 0.f, EnvStd03 = 0.f;
	MeasureStats(0.2f, Std02, EnvStd02);
	MeasureStats(0.3f, Std03, EnvStd03);
	const float ExpectedSigma02 = 0.2f * U;
	const float ExpectedSigma03 = 0.3f * U;
	AddInfo(FString::Printf(TEXT("sigma_u(Iu=0.2)=%.3f (target %.3f), sigma_u(Iu=0.3)=%.3f (target %.3f), env_std=%.3f"),
		Std02, ExpectedSigma02, Std03, ExpectedSigma03, EnvStd02));
	TestTrue(TEXT("sigma_u matches Iu * U within 15% (Iu=0.2)"), FMath::Abs(Std02 - ExpectedSigma02) < 0.15f * ExpectedSigma02);
	TestTrue(TEXT("sigma_u matches Iu * U within 15% (Iu=0.3)"), FMath::Abs(Std03 - ExpectedSigma03) < 0.15f * ExpectedSigma03);
	TestTrue(TEXT("higher Iu scales sigma proportionally"), FMath::Abs((Std03 / Std02) - 1.5f) < 0.05f);
	TestTrue(TEXT("background envelope std consistent with 0.5 * Iu"), FMath::Abs(EnvStd02 - 0.1f) < 0.02f);

	// High-frequency spectrum slope ~ -5/3 via Hann-windowed DFT over 2048 samples at 20 Hz.
	constexpr int32 L = 2048;
	TArray<float> WinSamples;
	WinSamples.SetNumUninitialized(L);
	for (int32 i = 0; i < L; ++i)
	{
		const float Hann = 0.5f - 0.5f * FMath::Cos(UE_TWO_PI * i / (L - 1));
		WinSamples[i] = UWindFieldSubsystem::SampleTurbulence_ms(1234, i * Dt, U, 0.2f, ExpectedLuOpen) * Hann;
	}
	const float TScale = ExpectedLuOpen / U;
	const float Fs = 1.f / Dt;
	TArray<FVector2D> LogPts;
	for (int32 b = 0; b < 6; ++b)
	{
		const float FLo = (0.3f / TScale) * FMath::Pow(1.6f, static_cast<float>(b));
		const float FHi = FLo * 1.6f;
		const int32 KLo = FMath::Max(1, FMath::FloorToInt(FLo * L / Fs));
		const int32 KHi = FMath::Min(L / 2, FMath::CeilToInt(FHi * L / Fs));
		double PSum = 0.0;
		for (int32 k = KLo; k < KHi; ++k)
		{
			const double Ang = static_cast<double>(UE_TWO_PI) * k / L;
			double Re = 0.0, Im = 0.0;
			for (int32 i = 0; i < L; ++i)
			{
				Re += WinSamples[i] * FMath::Cos(Ang * i);
				Im += WinSamples[i] * FMath::Sin(Ang * i);
			}
			PSum += Re * Re + Im * Im;
		}
		const double PAvg = PSum / FMath::Max(1, KHi - KLo);
		if (PAvg > 0.0)
		{
			LogPts.Add(FVector2D(FMath::LogX(10.f, FMath::Sqrt(FLo * FHi)), FMath::LogX(10.0, PAvg)));
		}
	}
	double Mx = 0.0, My = 0.0;
	for (const FVector2D& Pt : LogPts) { Mx += Pt.X; My += Pt.Y; }
	Mx /= LogPts.Num();
	My /= LogPts.Num();
	double Num = 0.0, Den = 0.0;
	for (const FVector2D& Pt : LogPts)
	{
		Num += (Pt.X - Mx) * (Pt.Y - My);
		Den += (Pt.X - Mx) * (Pt.X - Mx);
	}
	const double Slope = Den > 0.0 ? Num / Den : 0.0;
	AddInfo(FString::Printf(TEXT("von Karman high-freq PSD slope = %.3f (theoretical -1.667)"), Slope));
	TestTrue(TEXT("high-frequency PSD slope follows Kolmogorov -5/3"), Slope > -2.1 && Slope < -1.2);
	return true;
}

// 3. Coincidence: envelope peaks coincide with passing fronts, and a 60 m lateral listener stays calm.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindFieldEnvelopeFrontCoincidenceTest, "WindField.Envelope.FrontCoincidence", WindFieldEnvelopeTestsPrivate::Flags)
bool FWindFieldEnvelopeFrontCoincidenceTest::RunTest(const FString& Parameters)
{
	// Part A: Pure 120 s simulation matching the subsystem front timeline (centered front for direct crossing).
	const FWindProfileRow Profile = FWindProfileRow().Resolved();
	const float U = FMath::Lerp(Profile.WindMin_ms, Profile.WindMax_ms, 0.6f);
	const float Speed_cms = U * 100.f * Profile.SpeedScale;
	const float Len_cm = Speed_cms * Profile.GustDuration_s;

	constexpr float Dt = 0.05f;
	constexpr int32 Steps = 2400; // 120 s at 20 Hz
	TArray<float> EnvArr, FrontArr;
	EnvArr.Reserve(Steps);
	FrontArr.Reserve(Steps);

	int32 GustIdx = 0;
	float Wait = UWindFieldSubsystem::DrawGust(1234, GustIdx, Profile).Pause_s * FMath::Lerp(1.6f, 0.7f, 0.6f);
	FWindFront ActiveFront;
	for (int32 s = 0; s < Steps; ++s)
	{
		const float T = s * Dt;
		if (!ActiveFront.bActive)
		{
			Wait -= Dt;
			if (Wait <= 0.f)
			{
				const FWindGustDraw D = UWindFieldSubsystem::DrawGust(1234, GustIdx++, Profile);
				ActiveFront.bActive = true;
				ActiveFront.Position_cm = -Profile.Span_cm;
				ActiveFront.Strength = D.Strength * FMath::Lerp(0.4f, 1.2f, 0.6f);
				ActiveFront.LeadWidth_cm = FMath::Max(Profile.LeadWidth_cm, 0.25f * Len_cm);
				ActiveFront.TailWidth_cm = FMath::Max(Profile.TailWidth_cm, 0.75f * Len_cm);
				ActiveFront.HalfWidth_cm = 0.5f * Profile.FrontWidthFactor * (ActiveFront.LeadWidth_cm + ActiveFront.TailWidth_cm);
				ActiveFront.LateralOffset_cm = 0.f;
			}
		}
		else
		{
			ActiveFront.Position_cm += Speed_cms * Dt;
			if (ActiveFront.Position_cm > Profile.Span_cm)
			{
				ActiveFront.bActive = false;
				Wait = UWindFieldSubsystem::DrawGust(1234, GustIdx, Profile).Pause_s * FMath::Lerp(1.6f, 0.7f, 0.6f);
			}
			else
			{
				const float Ramp = FMath::Clamp(FMath::Min(ActiveFront.Position_cm + Profile.Span_cm, Profile.Span_cm - ActiveFront.Position_cm) / Profile.FadeDist_cm, 0.f, 1.f);
				ActiveFront.Amplitude = ActiveFront.Strength * Ramp;
			}
		}
		const float FG = ActiveFront.ProfileAt(0.f, 0.f);
		const float Env = UWindFieldSubsystem::ComputeGustEnvelope(1234, T, Profile, U, FG);
		FrontArr.Add(FG);
		EnvArr.Add(Env);
	}

	int32 FrontPeaks = 0, CoincidentPeaks = 0;
	for (int32 s = 2; s < Steps - 2; ++s)
	{
		if (FrontArr[s] > 0.5f && FrontArr[s] >= FrontArr[s - 1] && FrontArr[s] > FrontArr[s + 1])
		{
			++FrontPeaks;
			float MaxEnvNear = 0.f;
			for (int32 k = FMath::Max(0, s - 10); k <= FMath::Min(Steps - 1, s + 10); ++k)
			{
				MaxEnvNear = FMath::Max(MaxEnvNear, EnvArr[k]);
			}
			if (MaxEnvNear > 0.65f)
			{
				++CoincidentPeaks;
			}
		}
	}
	TestTrue(TEXT("at least 3 front peaks occurred in 120 s"), FrontPeaks >= 3);
	TestEqual(TEXT("every front peak coincides with a high envelope peak"), CoincidentPeaks, FrontPeaks);

	// Pearson correlation between FrontGust and GustEnvelope over 120 s.
	double MeanF = 0.0, MeanE = 0.0;
	for (int32 s = 0; s < Steps; ++s) { MeanF += FrontArr[s]; MeanE += EnvArr[s]; }
	MeanF /= Steps;
	MeanE /= Steps;
	double Cov = 0.0, VarF = 0.0, VarE = 0.0;
	for (int32 s = 0; s < Steps; ++s)
	{
		const double DF = FrontArr[s] - MeanF;
		const double DE = EnvArr[s] - MeanE;
		Cov += DF * DE;
		VarF += DF * DF;
		VarE += DE * DE;
	}
	const double Corr = (VarF > 0.0 && VarE > 0.0) ? Cov / FMath::Sqrt(VarF * VarE) : 0.0;
	AddInfo(FString::Printf(TEXT("%d/%d front peaks coincided with envelope peaks, r=%.3f"), CoincidentPeaks, FrontPeaks, Corr));
	TestTrue(TEXT("GustEnvelope correlates strongly with FrontGust (r > 0.65)"), Corr > 0.65);

	// Part B: Live subsystem check — tick a triggered front across the listener and verify GetGustEnvelope() lifts
	// at the band center while 60 m laterally stays ~0, plus SetSeed() determinism replay.
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("WindFieldEnvelopeTestWorld"));
	if (!TestNotNull(TEXT("test world"), World))
	{
		return false;
	}
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);
	if (UWindFieldSubsystem* Wind = World->GetSubsystem<UWindFieldSubsystem>())
	{
		Wind->SetBypassFronts(false);
		Wind->SetIntensity(0.6f);
		Wind->SetSeed(1234);
		Wind->SetListenerView(FVector::ZeroVector, FRotator::ZeroRotator);
		Wind->Tick(0.05f);
		const float BaselineEnv = Wind->GetGustEnvelope();
		TestTrue(TEXT("subsystem baseline GetGustEnvelope is in [0, 1]"), BaselineEnv >= 0.f && BaselineEnv <= 1.f);

		// Replaying the same seed resets the envelope timeline deterministically.
		Wind->SetSeed(1234);
		Wind->Tick(0.05f);
		TestEqual(TEXT("SetSeed replays identical envelope"), Wind->GetGustEnvelope(), BaselineEnv, 1e-4f);

		Wind->TriggerGust();
		const FWindFront Front = Wind->GetActiveFront();
		TestTrue(TEXT("triggered front is active"), Front.bActive);
		TestTrue(TEXT("active front has finite HalfWidth_cm > 0"), Front.HalfWidth_cm > 0.f);

		// Advance the front across Origin (from -60 m to 0 m takes ~5.4 s at 11.2 m/s).
		float MaxFrontAtCenter = 0.f;
		float MaxEnvAtCenter = 0.f;
		for (int32 TickIdx = 0; TickIdx < 160; ++TickIdx)
		{
			const FWindFront Cur = Wind->GetActiveFront();
			if (Cur.bActive)
			{
				// Keep the listener centered inside the active band so we measure direct crossing.
				const FVector BandCenter = Cur.Origin + Cur.Right() * Cur.LateralOffset_cm;
				Wind->SetListenerView(BandCenter, FRotator::ZeroRotator);
			}
			Wind->Tick(0.05f);
			MaxFrontAtCenter = FMath::Max(MaxFrontAtCenter, Wind->FrontGustAt(Wind->GetActiveFront().Origin + Wind->GetActiveFront().Right() * Wind->GetActiveFront().LateralOffset_cm));
			MaxEnvAtCenter = FMath::Max(MaxEnvAtCenter, Wind->GetGustEnvelope());
		}
		TestTrue(TEXT("ticked front reaches band center (> 0.3)"), MaxFrontAtCenter > 0.3f);
		TestTrue(TEXT("ticked front lifts GetGustEnvelope() above 0.6"), MaxEnvAtCenter > 0.6f);

		// Lateral 60 m check on an active front at Origin.
		FWindFront Centered = Front;
		Centered.Position_cm = 0.f;
		Centered.Amplitude = Centered.Strength;
		const FVector BandCenter = Centered.Origin + Centered.Right() * Centered.LateralOffset_cm;
		const FVector Side60m = BandCenter + Centered.Right() * 6000.f;
		TestTrue(TEXT("band center receives strong front"), Centered.ProfileAt(BandCenter) > 0.3f);
		TestTrue(TEXT("60 m to the side receives ~0 front"), Centered.ProfileAt(Side60m) < 0.02f);
	}
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
