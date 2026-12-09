#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WindZone.generated.h"

class UBoxComponent;
class UArrowComponent;

/**
 * An area with its own wind: a profile row (biome, weather preset) and/or a fixed intensity while the listener
 * is inside. The wind field picks the highest-priority zone containing the listener and smoothly crossfades
 * back to the base profile and the game's intensity on leaving.
 */
UCLASS(meta = (DisplayName = "Wind Zone"))
class WINDFIELD_API AWindZone : public AActor
{
	GENERATED_BODY()

public:
	AWindZone();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Wind Zone")
	TObjectPtr<UBoxComponent> Box;

#if WITH_EDITORONLY_DATA
	/** Editor-only arrow showing the zone's BaseYaw_deg wind direction in the viewport. */
	UPROPERTY(VisibleAnywhere, Category = "Wind Zone")
	TObjectPtr<UArrowComponent> DirectionArrow;
#endif

	/** Profile row used inside (DT of the Wind Field settings). None = keep the current profile. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind Zone")
	FName ProfileRow = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind Zone")
	bool bOverrideIntensity = false;

	/** Intensity inside, instead of what the game sets (a sheltered valley, a stormy ridge). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind Zone", meta = (EditCondition = "bOverrideIntensity", ClampMin = "0", ClampMax = "1"))
	float Intensity = 0.3f;

	/** Overlapping zones: the higher priority wins. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind Zone")
	int32 Priority = 0;

	bool ContainsPoint(const FVector& Point) const;

#if WITH_EDITOR
	virtual void OnConstruction(const FTransform& Transform) override;
#endif

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
