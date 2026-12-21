#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WindShowcaseVehicle.generated.h"

class APlayerController;
class APawn;
class UStaticMeshComponent;
class UWindListenerComponent;

/**
 * Lightweight interactive showcase car demonstrating WindField v2.2 vehicle acoustics:
 *  - Sealed glass cabin (WindObstacleUserData AcousticTransmission=0.35, MovementAirflowScale=0.0;
 *    car speed stays out of airflow, while the glass admits soft muffled cabin wind from any heading)
 *  - Open side windows (MovementAirflowScale=0.55, side glass collision disabled)
 *  - Open roof / convertible (MovementAirflowScale=1.0, roof removed)
 *
 * Controls in PIE:
 *  - E: Enter / Exit vehicle (within 4.5 m)
 *  - W / S / A / D + Space: Drive / Steer / Brake (up to 120 km/h)
 *  - U: Toggle side windows (Closed / Open)
 *  - O: Toggle roof / convertible (Closed / Open)
 *
 * Works with any pawn, including the default flying camera pawn of an empty project:
 * while seated the pawn's own input and movement are suspended, so WASD drives the car
 * and the view follows the car heading; on exit the pawn's input is restored.
 */
UCLASS(Blueprintable, meta = (DisplayName = "Wind Showcase Vehicle"))
class WINDFIELD_API AWindShowcaseVehicle : public AActor
{
	GENERATED_BODY()

public:
	AWindShowcaseVehicle();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> ChassisMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> CabinBackMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> RoofMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> WindshieldMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> LeftWindowMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<UStaticMeshComponent> RightWindowMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<USceneComponent> SeatPoint;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle|Components")
	TObjectPtr<USceneComponent> ExitPoint;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Wind")
	bool bWindowsOpen = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Wind")
	bool bRoofOpen = false;

	/** Acoustic transmission assigned to glass panes (windshield + side windows). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Wind", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float GlassAcousticTransmission = 0.35f;

	/** Airflow scale while seated in a fully sealed cabin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Wind", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float SealedAirflowScale = 0.0f;

	/** Airflow scale while seated with side windows rolled down. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Wind", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float OpenWindowsAirflowScale = 0.55f;

	/** Airflow scale while seated with roof open (convertible). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Wind", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float ConvertibleAirflowScale = 1.0f;

	/** Maximum forward speed in cm/s (3333 cm/s = 120 km/h). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Drive", meta = (ClampMin = "500.0", ClampMax = "6000.0"))
	float MaxSpeed_cms = 3333.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Drive")
	float Acceleration_cms2 = 1400.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Drive")
	float BrakeDecel_cms2 = 2600.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Drive")
	float DragDecel_cms2 = 380.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Drive")
	float TurnRate_degPerSec = 65.0f;

	/** Soft world XY clamp so the car stays on the showcase ground slab. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vehicle|Drive")
	FVector2D WorldClampXY = FVector2D(8200.0f, 5200.0f);

	UFUNCTION(BlueprintCallable, Category = "Vehicle|Wind")
	void ToggleEnterExit();

	UFUNCTION(BlueprintCallable, Category = "Vehicle|Wind")
	void ToggleWindows();

	UFUNCTION(BlueprintCallable, Category = "Vehicle|Wind")
	void ToggleRoof();

	UFUNCTION(BlueprintPure, Category = "Vehicle|Drive")
	float GetSpeedKmh() const { return FMath::Abs(CurrentSpeed_cms) * 0.036f; }

	UFUNCTION(BlueprintPure, Category = "Vehicle|Drive")
	bool IsPlayerSeated() const { return bPlayerSeated; }

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void BeginPlay() override;

private:
	void SetupGlassUserData(UStaticMeshComponent* Pane);
	void ApplyCabinGeometryState();
	void ApplyListenerAirflowState();
	UWindListenerComponent* FindWindListener() const;
	APlayerController* GetLocalPC() const;
	void EnterVehicle(APawn* Pawn);
	void ExitVehicle();
	void ReleaseSeatedPawn(bool bPlaceAtExit);
	void RestorePawnInput(APawn* Pawn);

	bool bPlayerSeated = false;
	TWeakObjectPtr<APawn> SeatedPawn;
	TWeakObjectPtr<APawn> PendingInputRestorePawn;
	float SavedAirflowScale = 1.0f;
	float CurrentSpeed_cms = 0.0f;
	float WindowAnimAlpha = 0.0f; // 0 = closed, 1 = open

	bool bPrevE = false;
	bool bPrevU = false;
	bool bPrevO = false;
};
