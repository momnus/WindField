#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "WindFieldQAControls.generated.h"

class APlayerController;
class UCanvas;
class UWindFieldSubsystem;
class UWindListenerComponent;

/** A place to jump to with a number key, with a line about what to listen for there. */
USTRUCT(BlueprintType)
struct WINDFIELD_API FWindQAStop
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA")
	FString Name;

	/** Shown in the panel while this is the nearest stop. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA")
	FString Hint;

	/** World location of the pawn after the jump. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA")
	float Yaw = 0.f;
};

/**
 * Drop-in QA controls for the wind: A/B keys, gust on demand, seed and profile switching, debug draw,
 * stat toggle, jump points, and an on-screen panel with the live state. Everything goes through the
 * public UWindFieldSubsystem API and the wind.* console variables, so a project can do the same from its
 * own director. Development builds only in spirit: nothing here is needed for the wind to work.
 */
UCLASS(meta = (DisplayName = "Wind Field QA Controls"))
class WINDFIELD_API AWindFieldQAControls : public AActor
{
	GENERATED_BODY()

public:
	AWindFieldQAControls();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA|Panel")
	bool bShowPanel = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA|Panel")
	FString Title = TEXT("WIND FIELD  QA");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA|Panel", meta = (ClampMin = "0.5", ClampMax = "3"))
	float PanelScale = 1.f;

	/** Profile row the profile key switches to and back from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA")
	FName AlternateProfileRow = TEXT("Capture");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA", meta = (ClampMin = "0.01", ClampMax = "0.5"))
	float IntensityStep = 0.1f;

	/** Jump points on keys 1–9, in order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind QA")
	TArray<FWindQAStop> Stops;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey GeometryKey = EKeys::G;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey FrontsKey = EKeys::F;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey GustKey = EKeys::T;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey ReplayKey = EKeys::R;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey NextSeedKey = EKeys::N;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey ProfileKey = EKeys::P;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey DebugKey = EKeys::V;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey StatKey = EKeys::K;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey IntensityDownKey = EKeys::Z;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey IntensityUpKey = EKeys::X;

	UPROPERTY(EditAnywhere, Category = "Wind QA|Keys")
	FKey PanelKey = EKeys::I;

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	bool TryBindInput();
	UWindFieldSubsystem* GetWind() const;
	UWindListenerComponent* FindListener();
	int32 NearestStop() const;
	void Notify(const FString& Message) const;

	void ToggleGeometry();
	void ToggleFronts();
	void TriggerGust();
	void ReplaySeed();
	void NextSeed();
	void ToggleProfile();
	void CycleDebug();
	void ToggleStat();
	void IntensityDown();
	void IntensityUp();
	void TogglePanel();
	void JumpToStop(FKey Key);

	void DrawPanel(UCanvas* Canvas, APlayerController* PC);

	FDelegateHandle DrawHandle;
	TWeakObjectPtr<UWindListenerComponent> Listener;
	FName StartProfileRow;
	float Intensity = -1.f;
	bool bInputBound = false;
	bool bStatShown = false;
};
