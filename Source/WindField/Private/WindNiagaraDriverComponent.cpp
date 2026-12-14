#include "WindNiagaraDriverComponent.h"

#include "GameFramework/Actor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "WindAudioDriverComponent.h"
#include "WindFieldLog.h"
#include "WindFieldSubsystem.h"

UWindNiagaraDriverComponent::UWindNiagaraDriverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

FWindNiagaraDrive UWindNiagaraDriverComponent::Evaluate(const FWindSample& Sample, float Exposure) const
{
	FWindNiagaraDrive Out;
	Out.Exposure = FMath::Clamp(Exposure, 0.f, 1.f);
	Out.Gust = FMath::Clamp(Sample.FrontGust, 0.f, 1.f);
	// Same curve as the audio driver, so rustle and flying leaves rise together.
	Out.Drive = UWindAudioDriverComponent::ComputeDrive(Sample.Intensity, Sample.FrontGust, GustBoost, 1.f);

	// Speed behind a wall is already reduced to the lee speed; exposure takes the rest down so sheltered leaves settle.
	const float Speed_cms = FMath::Max(Sample.Speed_ms, 0.f) * 100.f * FMath::Max(VelocityScale, 0.f);
	const float Open = FMath::Lerp(0.2f, 1.f, Out.Exposure);
	const FVector Dir = Sample.Direction.GetSafeNormal2D();
	Out.Velocity = Dir * Speed_cms * Open * (1.f + FMath::Clamp(GustBoost, 0.f, 1.f) * Out.Gust);

	Out.Turbulence = FMath::Lerp(TurbulenceMin, TurbulenceMax, Out.Drive);
	// Leaves stay put in a breeze and tear off in a gust: rate grows faster than the drive.
	Out.SpawnRate = FMath::Lerp(MinSpawnRate, MaxSpawnRate, FMath::Pow(Out.Drive, 1.5f));
	return Out;
}

void UWindNiagaraDriverComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!TargetNiagara && GetOwner())
	{
		TargetNiagara = GetOwner()->FindComponentByClass<UNiagaraComponent>();
	}
	Accumulator = UpdateInterval_s; // sample on the first tick
}

void UWindNiagaraDriverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	Accumulator += DeltaTime;
	if (Accumulator < UpdateInterval_s)
	{
		return;
	}
	const float Step = Accumulator;
	Accumulator = 0.f;

	if (!IsValid(TargetNiagara) || !IsValid(GetOwner()))
	{
		if (!bWarnedNoTarget)
		{
			UE_LOG(LogWindField, Warning, TEXT("WindNiagaraDriver on %s: no Niagara Component to drive (none set and none on the actor), idle until Target Niagara is set"),
				*GetNameSafe(GetOwner()));
			bWarnedNoTarget = true;
		}
		return;
	}
	bWarnedNoTarget = false;
	if (!bParametersChecked)
	{
		CheckParameters();
	}
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (!Wind)
	{
		return;
	}

	float Exposure = 1.f;
	const FVector Loc = TargetNiagara->GetComponentLocation();
	const FWindSample Sample = bCheckShelter ? Wind->SampleWindWithShelter(Loc, Exposure, true, GetOwner()) : Wind->SampleWind(Loc);
	const FWindNiagaraDrive Target = Evaluate(Sample, Exposure);

	if (SmoothTime_s <= KINDA_SMALL_NUMBER)
	{
		Current = Target;
	}
	else
	{
		const float Speed = 3.f / SmoothTime_s;
		Current.Velocity = FMath::VInterpTo(Current.Velocity, Target.Velocity, Step, Speed);
		Current.Drive = FMath::FInterpTo(Current.Drive, Target.Drive, Step, Speed);
		Current.Gust = FMath::FInterpTo(Current.Gust, Target.Gust, Step, Speed);
		Current.Exposure = FMath::FInterpTo(Current.Exposure, Target.Exposure, Step, Speed);
		Current.Turbulence = FMath::FInterpTo(Current.Turbulence, Target.Turbulence, Step, Speed);
		Current.SpawnRate = FMath::FInterpTo(Current.SpawnRate, Target.SpawnRate, Step, Speed);
	}
	Push();
}

void UWindNiagaraDriverComponent::CheckParameters()
{
	bParametersChecked = true;
	const UNiagaraSystem* System = TargetNiagara ? TargetNiagara->GetAsset() : nullptr;
	if (!System)
	{
		UE_LOG(LogWindField, Warning, TEXT("WindNiagaraDriver on %s: %s has no Niagara System asset"), *GetNameSafe(GetOwner()), *GetNameSafe(TargetNiagara));
		return;
	}
	const TArrayView<const FNiagaraVariableWithOffset> Exposed = System->GetExposedParameters().ReadParameterVariables();
	FString Missing;
	for (const FName Name : { VelocityParameter, DriveParameter, GustParameter, ExposureParameter, TurbulenceParameter, SpawnRateParameter })
	{
		if (Name.IsNone())
		{
			continue;
		}
		const FName UserName(*(TEXT("User.") + Name.ToString()));
		const bool bFound = Exposed.ContainsByPredicate([Name, UserName](const FNiagaraVariableWithOffset& V)
		{
			return V.GetName() == Name || V.GetName() == UserName;
		});
		if (!bFound)
		{
			Missing += (Missing.IsEmpty() ? TEXT("") : TEXT(", ")) + Name.ToString();
		}
	}
	if (!Missing.IsEmpty())
	{
		UE_LOG(LogWindField, Warning,
			TEXT("WindNiagaraDriver on %s: Niagara System %s has no User parameter %s, these values are not sent. Fix the name or clear the field."),
			*GetNameSafe(GetOwner()), *GetNameSafe(System), *Missing);
	}
}

void UWindNiagaraDriverComponent::Push() const
{
	UNiagaraComponent* NC = TargetNiagara.Get();
	if (!VelocityParameter.IsNone())
	{
		NC->SetVariableVec3(VelocityParameter, Current.Velocity);
	}
	if (!DriveParameter.IsNone())
	{
		NC->SetVariableFloat(DriveParameter, Current.Drive);
	}
	if (!GustParameter.IsNone())
	{
		NC->SetVariableFloat(GustParameter, Current.Gust);
	}
	if (!ExposureParameter.IsNone())
	{
		NC->SetVariableFloat(ExposureParameter, Current.Exposure);
	}
	if (!TurbulenceParameter.IsNone())
	{
		NC->SetVariableFloat(TurbulenceParameter, Current.Turbulence);
	}
	if (!SpawnRateParameter.IsNone())
	{
		NC->SetVariableFloat(SpawnRateParameter, Current.SpawnRate);
	}
}
