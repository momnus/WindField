#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "WindReactorUserData.generated.h"

/** Long axis of a singing element in mesh space. Only the airflow across it makes it sing. */
UENUM(BlueprintType)
enum class EWindReactorAxis : uint8
{
	/** The longest side of the mesh bounds (a near-cube counts as Omni). */
	Auto,
	X,
	Y,
	Z,
	/** Elements in many directions (a mast with guy wires): sings in any wind. */
	Omni
};

/**
 * Marks a Static Mesh as a singing wind reactor (cable, guy wire, antenna rod). Added once to the
 * mesh asset (Static Mesh editor -> Asset User Data), every instance in every level sings.
 */
UCLASS(BlueprintType, EditInlineNew, meta = (DisplayName = "Wind Reactor User Data"))
class WINDFIELD_API UWindReactorUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	/** Acoustic diameter of the thin element in mm. Pitch: f = 0.2 x U / d. Visual meshes can be thicker. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0.5", ClampMax = "100"))
	float Diameter_mm = 3.f;

	/** Long axis of the element: a cable along the wind is silent, across it sings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	EWindReactorAxis Axis = EWindReactorAxis::Auto;

	/** How far from the mesh collision the element is heard. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "50"))
	float Radius_cm = 900.f;

	/**
	 * The element's own musical note in Hz (0 = no resonance: sings steadily at any wind speed, as before).
	 * When the wind's pitch passes near this note or its harmonics, the element swells loudly and holds that note (lock-in).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Resonance", meta = (ClampMin = "0", ClampMax = "4000"))
	float NaturalFrequency_Hz = 0.f;

	/**
	 * How wide the capture band is around each harmonic (0.15 = +-15% in frequency).
	 * Wider = the element catches and holds its note over a wider range of wind speeds.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Resonance", meta = (ClampMin = "0.02", ClampMax = "0.5"))
	float LockInWidth = 0.15f;

	/** How many harmonics (1x, 2x, 3x... the element's own note) can catch the wind and ring out (1-8). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Resonance", meta = (ClampMin = "1", ClampMax = "8"))
	int32 Harmonics = 4;

	/**
	 * Spread in acoustic thickness across instances of the same mesh (0 = all identical, 0.15 = +-15%).
	 * Deterministic per instance index so a field of identical rods sings as a chord instead of unison.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind|Resonance", meta = (ClampMin = "0", ClampMax = "0.3"))
	float DiameterJitter = 0.f;

	/**
	 * Material scalar parameter the wind field drives on every instance, e.g. "Glow":
	 * GlowBase + GlowScale x max(singing, FrontGlowWeight x front). None = no visual reaction
	 * (react in Blueprint through a Wind Reactor component instead).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual")
	FName GlowParameter = NAME_None;

	/**
	 * Instanced meshes (ISM / HISM: foliage, PCG): one MID would light every instance, so the glow goes to this
	 * per-instance custom data slot instead; the material reads it with PerInstanceCustomData. -1 = instances don't glow.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual", meta = (ClampMin = "-1", ClampMax = "15"))
	int32 GlowCustomDataIndex = -1;

	/** Material slot that carries GlowParameter. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual", meta = (ClampMin = "0"))
	int32 GlowMaterialSlot = 0;

	/** Parameter value at rest. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual")
	float GlowBase = 1.f;

	/** Added at full strength. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual")
	float GlowScale = 10.f;

	/** A passing front glows weaker than the element you actually hear. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Visual", meta = (ClampMin = "0", ClampMax = "1"))
	float FrontGlowWeight = 0.6f;
};
