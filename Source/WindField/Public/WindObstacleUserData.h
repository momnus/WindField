#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "WindObstacleUserData.generated.h"

/**
 * Marks an obstacle that lets part of the wind through (a slatted fence, a hedge, a mesh screen). Added to the Static
 * Mesh asset (every instance) or to one component (Details -> Asset User Data). Without it an obstacle is solid.
 */
UCLASS(BlueprintType, EditInlineNew, meta = (DisplayName = "Wind Obstacle User Data"))
class WINDFIELD_API UWindObstacleUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	/**
	 * Share of the wind that passes through: 0 = solid wall, ~0.4 = slatted fence or hedge, 1 = no shelter at all.
	 * The shelter behind it is shorter by (1 - Porosity).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1"))
	float Porosity = 0.4f;

	/**
	 * Acoustic transmission through a solid barrier that blocks airflow (e.g., closed glass window = 0.35, thin door = 0.15).
	 * Indoors, lets muffled low-frequency wind and Window Panning bleed through without opening the room to airflow or slits.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1"))
	float AcousticTransmission = 0.f;
};
