#include "WindAudioDriverComponent.h"

#include "Components/AudioComponent.h"
#include "GameFramework/Actor.h"
#include "MetasoundSource.h"
#include "WindFieldLog.h"
#include "WindFieldSubsystem.h"

UWindAudioDriverComponent::UWindAudioDriverComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

float UWindAudioDriverComponent::ComputeDrive(float Intensity, float FrontGust, float InGustBoost, float Exposure)
{
	const float Raw = FMath::Clamp(Intensity, 0.f, 1.f) + FMath::Clamp(FrontGust, 0.f, 1.f) * FMath::Clamp(InGustBoost, 0.f, 1.f);
	return FMath::Clamp(Raw * FMath::Clamp(Exposure, 0.f, 1.f), 0.f, 1.f);
}

void UWindAudioDriverComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!TargetAudio && GetOwner())
	{
		TargetAudio = GetOwner()->FindComponentByClass<UAudioComponent>();
	}
	Accumulator = UpdateInterval_s; // sample immediately on first tick
}

void UWindAudioDriverComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	Accumulator += DeltaTime;
	if (Accumulator < UpdateInterval_s)
	{
		return;
	}
	const float Step = Accumulator;
	Accumulator = 0.f;

	if (!IsValid(TargetAudio) || !IsValid(GetOwner()))
	{
		if (!bWarnedNoTarget)
		{
			UE_LOG(LogWindField, Warning, TEXT("WindAudioDriver on %s: no Audio Component to drive (none set and none on the actor), idle until Target Audio is set"),
				*GetNameSafe(GetOwner()));
			bWarnedNoTarget = true;
		}
		return;
	}
	bWarnedNoTarget = false;
	if (!bParameterChecked)
	{
		CheckParameter();
	}
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (!Wind)
	{
		return;
	}

	const FVector Loc = TargetAudio->GetComponentLocation();
	float Exposure = 1.f;
	const FWindSample Sample = bCheckShelter
		? Wind->SampleWindWithShelter(Loc, Exposure, true, GetOwner())
		: Wind->SampleWind(Loc);
	CurrentExposure = Exposure;

	// SampleWindWithShelter already scales Intensity and FrontGust by Exposure; pass Exposure=1 to avoid double-scaling.
	const float TargetDrive = ComputeDrive(Sample.Intensity, Sample.FrontGust, GustBoost, 1.f) * Wind->GetMixAttenuation();
	if (SmoothTime_s <= KINDA_SMALL_NUMBER)
	{
		CurrentDrive = TargetDrive;
	}
	else
	{
		CurrentDrive = FMath::FInterpTo(CurrentDrive, TargetDrive, Step, 3.f / SmoothTime_s);
	}

	if (bDriveVolume)
	{
		TargetAudio->SetVolumeMultiplier(FMath::Lerp(MinVolume, MaxVolume, CurrentDrive));
	}
	if (!FloatParameterName.IsNone())
	{
		TargetAudio->SetFloatParameter(FloatParameterName, CurrentDrive);
	}
}

void UWindAudioDriverComponent::CheckParameter()
{
	bParameterChecked = true;
	if (FloatParameterName.IsNone())
	{
		return;
	}
	// Only a MetaSound tells its inputs; other sound types are not checked.
	const UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(TargetAudio ? TargetAudio->GetSound() : nullptr);
	if (MetaSound && !MetaSound->IsParameterValid(FAudioParameter(FloatParameterName, 0.f)))
	{
		UE_LOG(LogWindField, Warning, TEXT("WindAudioDriver on %s: MetaSound %s has no float input %s, the drive is not sent. Fix the name or clear the field."),
			*GetNameSafe(GetOwner()), *GetNameSafe(MetaSound), *FloatParameterName.ToString());
	}
}
