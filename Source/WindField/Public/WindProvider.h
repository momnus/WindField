#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "WindProvider.generated.h"

UINTERFACE(BlueprintType, Blueprintable, MinimalAPI)
class UWindProvider : public UInterface
{
	GENERATED_BODY()
};

/**
 * Implement on the game's weather (Blueprint or C++) and pass it to UWindFieldSubsystem::SetProvider.
 * The wind field then follows the game instead of inventing its own wind.
 */
class WINDFIELD_API IWindProvider
{
	GENERATED_BODY()

public:
	/**
	 * Return false to fall back to the next provider.
	 * @param OutDirection  where the wind blows to (only the horizontal part is used)
	 * @param OutSpeed_ms   mean speed in m/s; <= 0 means "derive from intensity and the profile"
	 * @param OutIntensity  0..1
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Wind Field")
	bool GetWind(FVector& OutDirection, float& OutSpeed_ms, float& OutIntensity);
	// GetWind_Implementation (default: return false) is declared and defined by UHT.
};
