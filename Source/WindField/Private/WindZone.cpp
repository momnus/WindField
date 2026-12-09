#include "WindZone.h"

#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/DataTable.h"
#include "WindFieldSettings.h"
#include "WindFieldSubsystem.h"

AWindZone::AWindZone()
{
	PrimaryActorTick.bCanEverTick = false;
	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	Box->SetBoxExtent(FVector(1000.f, 1000.f, 500.f));
	Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Box->ShapeColor = FColor(80, 230, 255);
	Box->SetLineThickness(4.f);
	RootComponent = Box;

#if WITH_EDITORONLY_DATA
	DirectionArrow = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("DirectionArrow"));
	if (DirectionArrow)
	{
		DirectionArrow->SetupAttachment(RootComponent);
		DirectionArrow->ArrowSize = 3.f;
		DirectionArrow->ArrowLength = 240.f;
		DirectionArrow->ArrowColor = FColor(80, 230, 255);
		DirectionArrow->bIsScreenSizeScaled = true;
	}
#endif
}

#if WITH_EDITOR
void AWindZone::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	// Color-code the zone box and align the editor arrow with the profile's BaseYaw_deg.
	const FString RowStr = ProfileRow.ToString();
	FColor ZoneColor(80, 230, 255); // Default: cyan
	if (RowStr.Contains(TEXT("Storm"), ESearchCase::IgnoreCase))
	{
		ZoneColor = FColor(255, 85, 45);
	}
	else if (RowStr.Contains(TEXT("City"), ESearchCase::IgnoreCase))
	{
		ZoneColor = FColor(255, 195, 50);
	}
	else if (RowStr.Contains(TEXT("Forest"), ESearchCase::IgnoreCase))
	{
		ZoneColor = FColor(70, 220, 110);
	}
	else if (bOverrideIntensity && Intensity < 0.35f)
	{
		ZoneColor = FColor(120, 175, 255);
	}

	if (Box)
	{
		Box->ShapeColor = ZoneColor;
	}
	if (DirectionArrow)
	{
		DirectionArrow->ArrowColor = ZoneColor;
		float BaseYaw = 0.f;
		if (const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>())
		{
			if (const UDataTable* Table = Settings->ProfileTable.LoadSynchronous())
			{
				const FName LookupRow = ProfileRow.IsNone() ? Settings->ProfileRow : ProfileRow;
				if (const FWindProfileRow* Row = Table->FindRow<FWindProfileRow>(LookupRow, TEXT("WindZoneVisual"), false))
				{
					BaseYaw = Row->Resolved().BaseYaw_deg;
				}
			}
		}
		DirectionArrow->SetWorldRotation(FRotator(0.f, BaseYaw, 0.f));
	}
}
#endif

bool AWindZone::ContainsPoint(const FVector& Point) const
{
	if (!Box)
	{
		return false;
	}
	const FVector Local = Box->GetComponentTransform().InverseTransformPosition(Point);
	const FVector Extent = Box->GetUnscaledBoxExtent();
	return FMath::Abs(Local.X) <= Extent.X && FMath::Abs(Local.Y) <= Extent.Y && FMath::Abs(Local.Z) <= Extent.Z;
}

void AWindZone::BeginPlay()
{
	Super::BeginPlay();
	if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
	{
		Wind->RegisterZone(this);
	}
}

void AWindZone::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
	{
		Wind->UnregisterZone(this);
	}
	Super::EndPlay(EndPlayReason);
}
