#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "WindAudioDriverComponent.generated.h"

class UAudioComponent;

/**
 * Lightweight bridge for secondary world audio (foliage rustle, flags, sand, creaking wood, Soundscape layers).
 * Attach to any actor with an AudioComponent: samples UWindFieldSubsystem (optionally with 2-ray local shelter)
 * and smoothly drives the AudioComponent's VolumeMultiplier and/or a MetaSound float parameter.
 */
UCLASS(ClassGroup = (Audio), meta = (BlueprintSpawnableComponent, DisplayName = "Wind Audio Driver"))
class WINDFIELD_API UWindAudioDriverComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UWindAudioDriverComponent();

	/** Target AudioComponent to drive. If null, automatically binds to the first AudioComponent on the owner. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	TObjectPtr<UAudioComponent> TargetAudio;

	/** Optional MetaSound / SoundCue float parameter name to receive the normalized 0..1 wind drive value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	FName FloatParameterName = NAME_None;

	/** When true, also scales TargetAudio->SetVolumeMultiplier between MinVolume and MaxVolume. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	bool bDriveVolume = true;

	/** Volume multiplier at calm / sheltered (drive = 0). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "2"))
	float MinVolume = 0.05f;

	/** Volume multiplier at full wind + gust (drive = 1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "2"))
	float MaxVolume = 1.f;

	/** How strongly a passing gust front boosts the drive value (0..1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "1"))
	float GustBoost = 0.45f;

	/** When true, runs SampleWindWithShelter (upwind wall + roof) so indoor foliage/props stay sheltered. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	bool bCheckShelter = true;

	/** Sample interval in seconds (default 0.1 s = 10 Hz). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0.02", ClampMax = "1.0"))
	float UpdateInterval_s = 0.1f;

	/** Smoothing time in seconds for the output drive value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "5"))
	float SmoothTime_s = 0.25f;

	/** Latest computed drive value (0..1). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float CurrentDrive = 0.f;

	/** Latest local exposure (0..1, 1 when bCheckShelter is false). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float CurrentExposure = 1.f;

	/** Pure helper: maps intensity, front gust, gust boost, and exposure to a 0..1 audio drive value. */
	static float ComputeDrive(float Intensity, float FrontGust, float InGustBoost, float Exposure);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void BeginPlay() override;

private:
	/** One-time check of the target's MetaSound: warns if FloatParameterName is not one of its inputs. */
	void CheckParameter();

	float Accumulator = 0.f;
	bool bWarnedNoTarget = false;
	bool bParameterChecked = false;
};
