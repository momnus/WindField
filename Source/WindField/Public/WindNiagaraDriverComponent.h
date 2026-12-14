#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "WindFieldTypes.h"
#include "WindNiagaraDriverComponent.generated.h"

class UNiagaraComponent;

/** What UWindNiagaraDriverComponent hands to the Niagara system on each update. */
USTRUCT(BlueprintType)
struct WINDFIELD_API FWindNiagaraDrive
{
	GENERATED_BODY()

	/** Wind velocity at the emitter, cm/s (world space). Zero when fully sheltered. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector Velocity = FVector::ZeroVector;

	/** Overall wind drive 0..1 (same scale as UWindAudioDriverComponent::CurrentDrive). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Drive = 0.f;

	/** Gust front strength at the emitter 0..1, already scaled by exposure. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Gust = 0.f;

	/** How open the emitter is to the wind 0..1 (1 when shelter is not checked). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Exposure = 1.f;

	/** Curl-noise strength for tumbling particles. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Turbulence = 0.f;

	/** Particles per second. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float SpawnRate = 0.f;
};

/**
 * Feeds the wind at its owner's position into a Niagara system as User parameters, so particles react to the same
 * wind as audio and materials, including shelter behind walls. The Niagara counterpart of UWindAudioDriverComponent.
 *
 * Attach to an actor with a NiagaraComponent. The system reads any of these User parameters (names are editable):
 *   WindVelocity (Vector, cm/s), WindDrive, WindGust, WindExposure, WindTurbulence, WindSpawnRate (Float).
 * NS_WindLeaves in the demo content reads all of them.
 */
UCLASS(ClassGroup = (Rendering), meta = (BlueprintSpawnableComponent, DisplayName = "Wind Niagara Driver"))
class WINDFIELD_API UWindNiagaraDriverComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UWindNiagaraDriverComponent();

	/** Niagara component to drive. If null, binds to the first NiagaraComponent on the owner. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	TObjectPtr<UNiagaraComponent> TargetNiagara;

	/** When true, runs SampleWindWithShelter (upwind wall + roof): particles behind a wall barely move. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	bool bCheckShelter = true;

	/** Scales the physical wind speed before it reaches the particles (1 = real speed in cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "5"))
	float VelocityScale = 1.f;

	/** How strongly a passing gust front boosts drive and velocity (0..1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "1"))
	float GustBoost = 0.6f;

	/** Spawn rate at calm or full shelter (drive = 0), particles per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0"))
	float MinSpawnRate = 0.5f;

	/** Spawn rate at full wind + gust (drive = 1), particles per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0"))
	float MaxSpawnRate = 40.f;

	/** Turbulence at drive = 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0"))
	float TurbulenceMin = 20.f;

	/** Turbulence at drive = 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0"))
	float TurbulenceMax = 260.f;

	/** Sample interval in seconds (default 0.05 s = 20 Hz). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0.02", ClampMax = "1.0"))
	float UpdateInterval_s = 0.05f;

	/** Smoothing time in seconds for every output value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "5"))
	float SmoothTime_s = 0.3f;

	/** User parameter names. Clear one to stop sending it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Parameters")
	FName VelocityParameter = TEXT("WindVelocity");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Parameters")
	FName DriveParameter = TEXT("WindDrive");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Parameters")
	FName GustParameter = TEXT("WindGust");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Parameters")
	FName ExposureParameter = TEXT("WindExposure");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Parameters")
	FName TurbulenceParameter = TEXT("WindTurbulence");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Parameters")
	FName SpawnRateParameter = TEXT("WindSpawnRate");

	/** Latest values sent to the system. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FWindNiagaraDrive Current;

	/**
	 * Pure mapping from a wind sample to the values sent to Niagara (no smoothing, no world access).
	 * Sample is expected already scaled by Exposure (as SampleWindWithShelter returns it); Exposure also scales velocity.
	 */
	UFUNCTION(BlueprintPure, Category = "Wind")
	FWindNiagaraDrive Evaluate(const FWindSample& Sample, float Exposure) const;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void BeginPlay() override;

private:
	void Push() const;
	/** One-time check of the target's Niagara System: warns about parameter names it does not expose as User parameters. */
	void CheckParameters();

	float Accumulator = 0.f;
	bool bWarnedNoTarget = false;
	bool bParametersChecked = false;
};
