#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "WindReactorUserData.h"
#include "WindFieldEditorLibrary.generated.h"

class UStaticMesh;
class UDataTable;
class UPrimitiveComponent;
struct FWindProfileRow;

/** A static mesh that looks like a thin element (cable, rod, bar), measured from its simple collision. */
USTRUCT(BlueprintType)
struct FWindReactorCandidate
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Wind Field|Editor")
	TObjectPtr<UStaticMesh> Mesh;

	/** Thickness of the thinnest elongated collision element, mm: the suggested Diameter_mm. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field|Editor")
	float Diameter_mm = 0.f;

	/** Length of that element, cm. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field|Editor")
	float Length_cm = 0.f;

	/** Measured from simple collision (true) or from the bounds (no simple collision: less reliable). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field|Editor")
	bool bFromCollision = false;

	UPROPERTY(BlueprintReadOnly, Category = "Wind Field|Editor")
	bool bAlreadyMarked = false;

	/** Total placed instances/components of this mesh in the active editor level (0 for project-only scans). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field|Editor")
	int32 SceneInstanceCount = 0;
};

/** Editor helpers for Python and Editor Utility Widgets. */
UCLASS()
class WINDFIELDEDITOR_API UWindFieldEditorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Marks a Static Mesh as a singing reactor (adds or updates Wind Reactor User Data). Returns false for a null mesh.
	 * GlowParameter: material scalar the wind field drives on every instance (e.g. "Glow"), None = no visual reaction.
	 * NaturalFrequency_Hz: 0 = no resonance; > 0 enables vortex lock-in on harmonics 1..Harmonics within +-LockInWidth.
	 * DiameterJitter: deterministic per-instance thickness spread (0..0.3) so instanced fields sing as a chord.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static bool SetMeshReactorData(UStaticMesh* Mesh, float Diameter_mm = 3.f, float Radius_cm = 900.f, FName GlowParameter = NAME_None,
		int32 GlowMaterialSlot = 0, int32 GlowCustomDataIndex = -1, EWindReactorAxis Axis = EWindReactorAxis::Auto,
		float NaturalFrequency_Hz = 0.f, float LockInWidth = 0.15f, int32 Harmonics = 4, float DiameterJitter = 0.f);

	/**
	 * Measures a mesh: the thinnest elongated simple-collision element (capsule, box, convex), or the bounds.
	 * Diameter_mm = its thickness, Length_cm = its length.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static FWindReactorCandidate MeasureMesh(UStaticMesh* Mesh);

	/**
	 * Finds static meshes under Path that look like singing elements: thinner than MaxDiameter_mm and at least
	 * MinAspect times longer than thick. Review the list, then mark with SetMeshReactorData. Loads the meshes.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static TArray<FWindReactorCandidate> FindReactorCandidates(const FString& Path = TEXT("/Game"), float MaxDiameter_mm = 40.f,
		float MinAspect = 10.f, bool bIncludeMarked = false);

	/**
	 * Scans the currently open editor level for unique Static Meshes (including ISM / HISM / Foliage / PCG)
	 * that look like singing elements or are already marked. Counts placed instances in SceneInstanceCount.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static TArray<FWindReactorCandidate> FindSceneReactorCandidates(float MaxDiameter_mm = 40.f,
		float MinAspect = 10.f, bool bIncludeMarked = true);

	/** What a wind profile sounds like, in plain words (the "What you will hear" text of the Wind Designer). */
	static FString DescribeProfile(const FWindProfileRow& Row);

	/** DescribeProfile for a row of a profile table (for Python and Editor Utility Widgets). */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static FString DescribeProfileRow(UDataTable* Table, FName Row);

	/** Opens the Wind Designer tab (Tools -> Wind Designer). */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static void OpenWindDesigner();

	/** Opens the Wind Reactor Setup tab (Tools -> Wind Reactor Setup). */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static void OpenWindReactorSetup();

	/**
	 * One-click level setup: ensures a WindDirectionalSource and an AmbientSound carrying WindListenerComponent
	 * (using the portable /WindField/MetaSounds/MS_WindBed_Sample by default) exist in the active editor level.
	 * Returns a human-readable summary of what was created or already present.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static FString SetupWindInCurrentLevel(bool bUseSampleBed = true);

	/** Removes Wind Reactor User Data from a Static Mesh. Returns true if there was any. */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static bool ClearMeshReactorData(UStaticMesh* Mesh);

	/**
	 * Marks every instance of a Static Mesh as an obstacle that lets wind through (adds or updates Wind Obstacle User
	 * Data). Porosity 0 = solid wall, ~0.4 = slatted fence or hedge. Returns false for a null mesh.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static bool SetMeshObstacleData(UStaticMesh* Mesh, float Porosity = 0.4f);

	/** The same for one placed component only (the mesh asset and its other instances stay solid). */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static bool SetComponentObstacleData(UPrimitiveComponent* Component, float Porosity = 0.4f);

	/** Removes Wind Obstacle User Data from a Static Mesh. Returns true if there was any. */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Editor")
	static bool ClearMeshObstacleData(UStaticMesh* Mesh);
};
