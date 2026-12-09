#include "WindReactorComponent.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "WindFieldLog.h"
#include "WindFieldSubsystem.h"
#include "WindReactorUserData.h"

UWindReactorComponent::UWindReactorComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UWindReactorComponent::BeginPlay()
{
	Super::BeginPlay();

	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Owner->GetRootComponent());
	if (!Prim)
	{
		Prim = Owner->FindComponentByClass<UStaticMeshComponent>();
	}
	if (!Prim)
	{
		UE_LOG(LogWindField, Warning, TEXT("WindReactor on %s: no primitive component, reactor ignored"), *Owner->GetName());
		return;
	}
	Primitive = Prim;

	float Diameter = Diameter_mm;
	float Radius = Radius_cm;
	const UWindReactorUserData* Data = nullptr;
	if (const UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(Prim))
	{
		if (UStaticMesh* Mesh = SMC->GetStaticMesh())
		{
			Data = Cast<UWindReactorUserData>(Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()));
			if (Data)
			{
				Diameter = Diameter > 0.f ? Diameter : Data->Diameter_mm;
				Radius = Radius > 0.f ? Radius : Data->Radius_cm;
			}
		}
	}
	Diameter = Diameter > 0.f ? Diameter : 3.f;
	Radius = Radius > 0.f ? Radius : 900.f;

	if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
	{
		Wind->RegisterReactor(Prim, Diameter, Radius, this, Data);
	}
}

void UWindReactorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
	{
		Wind->UnregisterReactor(Primitive.Get());
	}
	Super::EndPlay(EndPlayReason);
}

void UWindReactorComponent::ApplyWind(float InSing, float InFrontGust)
{
	if (FMath::IsNearlyEqual(InSing, SingAmount, 0.005f) && FMath::IsNearlyEqual(InFrontGust, FrontGust, 0.005f))
	{
		return;
	}
	SingAmount = InSing;
	FrontGust = InFrontGust;
	OnWindReactorUpdated.Broadcast(SingAmount, FrontGust);
}
