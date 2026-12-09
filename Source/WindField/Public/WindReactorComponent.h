#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "WindReactorComponent.generated.h"

class UPrimitiveComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FWindReactorUpdated, float, SingAmount, float, FrontGust);

/**
 * Makes an actor a singing reactor and tells Blueprint how it reacts (glow, VFX). Use it when an actor
 * needs a reaction or a per-instance override; plain meshes only need Wind Reactor User Data.
 */
UCLASS(ClassGroup = (Audio), meta = (BlueprintSpawnableComponent, DisplayName = "Wind Reactor"))
class WINDFIELD_API UWindReactorComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UWindReactorComponent();

	/** Acoustic diameter, mm. 0 = take it from the mesh's Wind Reactor User Data (or 3 mm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wind", meta = (ClampMin = "0", ClampMax = "100"))
	float Diameter_mm = 0.f;

	/** Audible radius, cm. 0 = take it from the mesh's Wind Reactor User Data (or 900 cm). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wind", meta = (ClampMin = "0"))
	float Radius_cm = 0.f;

	/** 0..1: how strongly the listener hears this reactor sing right now (only the nearest one sings). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float SingAmount = 0.f;

	/** 0..1: gust front strength at this reactor. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float FrontGust = 0.f;

	/** Fires when SingAmount or FrontGust changes. Drive glow or VFX from here. */
	UPROPERTY(BlueprintAssignable, Category = "Wind")
	FWindReactorUpdated OnWindReactorUpdated;

	/** Primitive used for distance and the hidden test: root primitive or the first Static Mesh component. */
	UFUNCTION(BlueprintPure, Category = "Wind")
	UPrimitiveComponent* GetReactorPrimitive() const { return Primitive.Get(); }

	/** Called by the wind field. */
	void ApplyWind(float InSing, float InFrontGust);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	TWeakObjectPtr<UPrimitiveComponent> Primitive;
};
