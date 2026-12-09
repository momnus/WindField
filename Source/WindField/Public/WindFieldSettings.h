#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "WindFieldTypes.h"
#include "WindFieldSettings.generated.h"

class UDataTable;
class USoundBase;
class USoundAttenuation;
class UMaterialParameterCollection;
class UNiagaraParameterCollection;

/** Project Settings -> Plugins -> Wind Field. Every field is optional: empty means "off", never a crash. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Wind Field"))
class WINDFIELD_API UWindFieldSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Data Table with rows of FWindProfileRow. Empty = built-in defaults. */
	UPROPERTY(Config, EditAnywhere, Category = "Profile", meta = (RequiredAssetDataTags = "RowStructure=/Script/WindField.WindProfileRow"))
	TSoftObjectPtr<UDataTable> ProfileTable;

	/** Row used at start. Switch at runtime with SetProfileRow or the console: wind.Profile <Row>. */
	UPROPERTY(Config, EditAnywhere, Category = "Profile")
	FName ProfileRow = TEXT("Default");

	/** Intensity before the game calls SetIntensity. */
	UPROPERTY(Config, EditAnywhere, Category = "Profile", meta = (ClampMin = "0", ClampMax = "1"))
	float DefaultIntensity = 0.6f;

	/** Crossfade time (s) for continuous wind parameters when entering or leaving a Wind Zone. 0 = instant. */
	UPROPERTY(Config, EditAnywhere, Category = "Profile", meta = (ClampMin = "0", ClampMax = "10"))
	float ZoneBlendTime_s = 1.5f;

	/** Sound of the moving gust layer. Should implement the Wind interface (uses Wind.FrontStrength). Empty = no 3D layer. */
	UPROPERTY(Config, EditAnywhere, Category = "Fronts")
	TSoftObjectPtr<USoundBase> FrontSound;

	/** Attenuation for the gust layer. Use a Non-Spatialized Radius so the front is not a point flying through the head. */
	UPROPERTY(Config, EditAnywhere, Category = "Fronts")
	TSoftObjectPtr<USoundAttenuation> FrontAttenuation;

	/** Optional MPC for materials/VFX: vectors WindDirSpeed, WindFront, WindFrontShape. Empty = not published. */
	UPROPERTY(Config, EditAnywhere, Category = "Visuals")
	TSoftObjectPtr<UMaterialParameterCollection> ParameterCollection;

	/** Optional Niagara Parameter Collection for VFX: Vector4 WindDirSpeed, WindFront, WindFrontShape (same layout). */
	UPROPERTY(Config, EditAnywhere, Category = "Visuals")
	TSoftObjectPtr<UNiagaraParameterCollection> NiagaraParameterCollection;

	/** Trace channel for the listener probe and the hidden-reactor test. */
	UPROPERTY(Config, EditAnywhere, Category = "Probe")
	TEnumAsByte<ECollisionChannel> ProbeTraceChannel = ECC_Visibility;

	/**
	 * Trace channel for the height above the terrain (the wind grows with height). Ground = a Landscape, or any actor or
	 * component tagged WindGround; roofs and floors in between are skipped (up to two). A custom channel that only the
	 * ground blocks needs one trace. No ground under the listener = height above the surface below, as before.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Probe")
	TEnumAsByte<ECollisionChannel> TerrainTraceChannel = ECC_Visibility;

	/** Reactors further than this from the listener are not updated (front, singing). */
	UPROPERTY(Config, EditAnywhere, Category = "Reactors", meta = (ClampMin = "100"))
	float ReactorCullDistance_cm = 6000.f;

	/** Register every Static Mesh component whose mesh carries Wind Reactor User Data, on BeginPlay and level streaming. */
	UPROPERTY(Config, EditAnywhere, Category = "Reactors")
	bool bAutoRegisterMeshReactors = true;

	/** What to take from an AWindDirectionalSource in the level (the actor that drives SpeedTree foliage). */
	UPROPERTY(Config, EditAnywhere, Category = "Providers")
	EWindSourceUsage WindSourceUsage = EWindSourceUsage::DirectionOnly;

	/** Component Strength x this = intensity (DirectionAndStrength only). */
	UPROPERTY(Config, EditAnywhere, Category = "Providers", meta = (ClampMin = "0"))
	float WindSourceStrengthScale = 1.f;
};
