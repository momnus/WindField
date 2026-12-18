#include "WindShowcaseVehicle.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "WindListenerComponent.h"
#include "WindObstacleUserData.h"

AWindShowcaseVehicle::AWindShowcaseVehicle()
{
	PrimaryActorTick.bCanEverTick = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));

	auto MakeBox = [&](const TCHAR* Name, const FVector& Loc, const FVector& Scale, UMaterialInterface* Mat) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Comp = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Comp->SetupAttachment(Root);
		if (CubeMesh.Succeeded())
		{
			Comp->SetStaticMesh(CubeMesh.Object);
		}
		Comp->SetRelativeLocation(Loc);
		Comp->SetRelativeScale3D(Scale);
		if (Mat)
		{
			Comp->SetMaterial(0, Mat);
		}
		Comp->SetCollisionProfileName(TEXT("BlockAll"));
		return Comp;
	};

	UMaterialInterface* MatBody = nullptr;
	UMaterialInterface* MatRoof = nullptr;
	UMaterialInterface* MatGlass = nullptr;

	// Lower chassis (4.4m x 1.9m x 0.7m) — floor & hood/trunk base
	ChassisMesh = MakeBox(TEXT("Chassis"), FVector(0.f, 0.f, 55.f), FVector(4.4f, 1.9f, 0.7f), MatBody);

	// Rear cabin bulkhead behind driver (closes the back of the cabin)
	CabinBackMesh = MakeBox(TEXT("CabinBack"), FVector(-115.f, 0.f, 145.f), FVector(0.2f, 1.85f, 1.1f), MatBody);

	// Cabin roof (removable in convertible mode)
	RoofMesh = MakeBox(TEXT("Roof"), FVector(-15.f, 0.f, 200.f), FVector(2.2f, 1.85f, 0.12f), MatRoof);

	// Windshield (front glass closing the cabin at X=+90)
	WindshieldMesh = MakeBox(TEXT("Windshield"), FVector(90.f, 0.f, 145.f), FVector(0.08f, 1.80f, 1.05f), MatGlass);

	// Left & Right side windows (slide down when open)
	LeftWindowMesh = MakeBox(TEXT("LeftWindow"), FVector(-15.f, -90.f, 145.f), FVector(2.0f, 0.08f, 1.05f), MatGlass);
	RightWindowMesh = MakeBox(TEXT("RightWindow"), FVector(-15.f, 90.f, 145.f), FVector(2.0f, 0.08f, 1.05f), MatGlass);

	// Four visual wheels (no collision)
	const FVector WheelOffsets[4] = {
		FVector(140.f, -96.f, 35.f),
		FVector(140.f,  96.f, 35.f),
		FVector(-140.f, -96.f, 35.f),
		FVector(-140.f,  96.f, 35.f)
	};
	const TCHAR* WheelNames[4] = { TEXT("WheelFL"), TEXT("WheelFR"), TEXT("WheelRL"), TEXT("WheelRR") };
	for (int32 i = 0; i < 4; ++i)
	{
		UStaticMeshComponent* W = CreateDefaultSubobject<UStaticMeshComponent>(WheelNames[i]);
		W->SetupAttachment(Root);
		if (CylMesh.Succeeded())
		{
			W->SetStaticMesh(CylMesh.Object);
		}
		W->SetRelativeLocation(WheelOffsets[i]);
		W->SetRelativeRotation(FRotator(0.f, 0.f, 90.f));
		W->SetRelativeScale3D(FVector(0.70f, 0.70f, 0.25f));
		if (MatRoof)
		{
			W->SetMaterial(0, MatRoof);
		}
		W->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}

	SeatPoint = CreateDefaultSubobject<USceneComponent>(TEXT("SeatPoint"));
	SeatPoint->SetupAttachment(Root);
	SeatPoint->SetRelativeLocation(FVector(-10.f, 0.f, 132.f));

	ExitPoint = CreateDefaultSubobject<USceneComponent>(TEXT("ExitPoint"));
	ExitPoint->SetupAttachment(Root);
	ExitPoint->SetRelativeLocation(FVector(-10.f, -190.f, 100.f));
}

void AWindShowcaseVehicle::BeginPlay()
{
	Super::BeginPlay();

	SetupGlassUserData(WindshieldMesh);
	SetupGlassUserData(LeftWindowMesh);
	SetupGlassUserData(RightWindowMesh);

	WindowAnimAlpha = bWindowsOpen ? 1.0f : 0.0f;
	ApplyCabinGeometryState();
}

void AWindShowcaseVehicle::SetupGlassUserData(UStaticMeshComponent* Pane)
{
	if (!Pane)
	{
		return;
	}
	UWindObstacleUserData* UD = Pane->GetAssetUserData<UWindObstacleUserData>();
	if (!UD)
	{
		UD = NewObject<UWindObstacleUserData>(Pane);
		Pane->AddAssetUserData(UD);
	}
	UD->Porosity = 0.0f;
	UD->AcousticTransmission = GlassAcousticTransmission;
}

void AWindShowcaseVehicle::ApplyCabinGeometryState()
{
	if (RoofMesh)
	{
		RoofMesh->SetVisibility(!bRoofOpen);
		RoofMesh->SetCollisionEnabled(bRoofOpen ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryAndPhysics);
	}

	const ECollisionEnabled::Type WinCol = bWindowsOpen ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryAndPhysics;
	if (LeftWindowMesh)
	{
		LeftWindowMesh->SetCollisionEnabled(WinCol);
	}
	if (RightWindowMesh)
	{
		RightWindowMesh->SetCollisionEnabled(WinCol);
	}
}

void AWindShowcaseVehicle::ApplyListenerAirflowState()
{
	if (!bPlayerSeated)
	{
		return;
	}
	if (UWindListenerComponent* Listener = FindWindListener())
	{
		if (bRoofOpen)
		{
			Listener->MovementAirflowScale = ConvertibleAirflowScale;
		}
		else if (bWindowsOpen)
		{
			Listener->MovementAirflowScale = OpenWindowsAirflowScale;
		}
		else
		{
			Listener->MovementAirflowScale = SealedAirflowScale;
		}
	}
}

UWindListenerComponent* AWindShowcaseVehicle::FindWindListener() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (UWindListenerComponent* Comp = It->FindComponentByClass<UWindListenerComponent>())
		{
			return Comp;
		}
	}
	return nullptr;
}

APlayerController* AWindShowcaseVehicle::GetLocalPC() const
{
	return (GetWorld() && GEngine) ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr;
}

void AWindShowcaseVehicle::ToggleEnterExit()
{
	if (bPlayerSeated)
	{
		ExitVehicle();
		return;
	}

	APlayerController* PC = GetLocalPC();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return;
	}
	if (FVector::Dist(Pawn->GetActorLocation(), GetActorLocation()) <= 500.0f)
	{
		EnterVehicle(Pawn);
	}
}

void AWindShowcaseVehicle::EnterVehicle(APawn* Pawn)
{
	if (!Pawn || bPlayerSeated)
	{
		return;
	}

	if (UWindListenerComponent* Listener = FindWindListener())
	{
		SavedAirflowScale = Listener->MovementAirflowScale;
	}

	APlayerController* PawnPC = Cast<APlayerController>(Pawn->GetController());

	SeatedPawn = Pawn;
	bPlayerSeated = true;
	if (PendingInputRestorePawn.Get() == Pawn)
	{
		PendingInputRestorePawn.Reset();
	}

	// Suspend the pawn's own controls: the default camera pawn of an empty project
	// would otherwise keep flying on WASD while attached to the seat, and its E key
	// (bound to MoveUp) would lift it out of the car.
	if (PawnPC)
	{
		Pawn->DisableInput(PawnPC);
	}
	Pawn->SetActorEnableCollision(false);
	if (ACharacter* Char = Cast<ACharacter>(Pawn))
	{
		if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
		{
			Move->StopMovementImmediately();
			Move->DisableMovement();
		}
	}
	else if (UPawnMovementComponent* Move = Pawn->GetMovementComponent())
	{
		Move->StopMovementImmediately();
	}
	Pawn->ConsumeMovementInputVector();

	Pawn->AttachToComponent(SeatPoint, FAttachmentTransformRules::SnapToTargetNotIncludingScale);

	// Look straight ahead along the car so the view turns with the car, not with the old camera yaw.
	if (PawnPC)
	{
		FRotator View = PawnPC->GetControlRotation();
		View.Pitch = 0.f;
		View.Roll = 0.f;
		View.Yaw = GetActorRotation().Yaw;
		PawnPC->SetControlRotation(View);
	}
	ApplyListenerAirflowState();
}

void AWindShowcaseVehicle::ExitVehicle()
{
	if (!bPlayerSeated)
	{
		return;
	}
	ReleaseSeatedPawn(true);
}

void AWindShowcaseVehicle::ReleaseSeatedPawn(bool bPlaceAtExit)
{
	bPlayerSeated = false;
	if (APawn* Pawn = SeatedPawn.Get())
	{
		Pawn->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
		if (bPlaceAtExit && ExitPoint)
		{
			Pawn->SetActorLocation(ExitPoint->GetComponentLocation(), false, nullptr, ETeleportType::TeleportPhysics);
		}
		Pawn->SetActorEnableCollision(true);
		if (ACharacter* Char = Cast<ACharacter>(Pawn))
		{
			if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
			{
				Move->SetMovementMode(MOVE_Walking);
			}
		}
		if (UPawnMovementComponent* Move = Pawn->GetMovementComponent())
		{
			Move->StopMovementImmediately();
		}
		RestorePawnInput(Pawn);
	}
	SeatedPawn.Reset();

	if (UWindListenerComponent* Listener = FindWindListener())
	{
		Listener->MovementAirflowScale = SavedAirflowScale;
	}
}

void AWindShowcaseVehicle::RestorePawnInput(APawn* Pawn)
{
	if (!Pawn)
	{
		return;
	}
	APlayerController* PC = Cast<APlayerController>(Pawn->GetController());
	if (!PC)
	{
		return;
	}
	// E is still held on the exit press, and the default camera pawn maps E to MoveUp:
	// wait for the key to go up so the player does not hop out of the car.
	if (PC->IsInputKeyDown(EKeys::E))
	{
		PendingInputRestorePawn = Pawn;
		return;
	}
	if (PendingInputRestorePawn.Get() == Pawn)
	{
		PendingInputRestorePawn.Reset();
	}
	Pawn->EnableInput(PC);
	Pawn->ConsumeMovementInputVector();
	if (UPawnMovementComponent* Move = Pawn->GetMovementComponent())
	{
		Move->StopMovementImmediately();
	}
}

void AWindShowcaseVehicle::ToggleWindows()
{
	bWindowsOpen = !bWindowsOpen;
	ApplyCabinGeometryState();
	ApplyListenerAirflowState();
}

void AWindShowcaseVehicle::ToggleRoof()
{
	bRoofOpen = !bRoofOpen;
	ApplyCabinGeometryState();
	ApplyListenerAirflowState();
}

void AWindShowcaseVehicle::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// Smoothly animate side glass sliding into doors
	const float TargetAlpha = bWindowsOpen ? 1.0f : 0.0f;
	WindowAnimAlpha = FMath::FInterpTo(WindowAnimAlpha, TargetAlpha, DeltaSeconds, 8.0f);
	const float WinZ = FMath::Lerp(145.0f, 52.0f, WindowAnimAlpha);
	if (LeftWindowMesh)
	{
		LeftWindowMesh->SetRelativeLocation(FVector(-15.f, -90.f, WinZ));
		LeftWindowMesh->SetVisibility(WindowAnimAlpha < 0.96f);
	}
	if (RightWindowMesh)
	{
		RightWindowMesh->SetRelativeLocation(FVector(-15.f, 90.f, WinZ));
		RightWindowMesh->SetVisibility(WindowAnimAlpha < 0.96f);
	}

	// Restore the pawn's controls once the exit key is released (see RestorePawnInput)
	if (APawn* Pending = PendingInputRestorePawn.Get())
	{
		APlayerController* PendingPC = Cast<APlayerController>(Pending->GetController());
		if (!PendingPC || !PendingPC->IsInputKeyDown(EKeys::E))
		{
			PendingInputRestorePawn.Reset();
			if (PendingPC)
			{
				Pending->EnableInput(PendingPC);
				Pending->ConsumeMovementInputVector();
				if (UPawnMovementComponent* Move = Pending->GetMovementComponent())
				{
					Move->StopMovementImmediately();
				}
			}
		}
	}

	// If player teleported away (e.g., QA jump key 1-6), release seat cleanly without pulling them back
	if (bPlayerSeated)
	{
		APawn* P = SeatedPawn.Get();
		if (!P || FVector::Dist(P->GetActorLocation(), SeatPoint->GetComponentLocation()) > 300.0f)
		{
			ReleaseSeatedPawn(false);
		}
	}

	APlayerController* PC = GetLocalPC();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	const bool bNear = Pawn && FVector::Dist(Pawn->GetActorLocation(), GetActorLocation()) <= 500.0f;

	if (PC)
	{
		const bool bE = PC->IsInputKeyDown(EKeys::E);
		const bool bU = PC->IsInputKeyDown(EKeys::U);
		const bool bO = PC->IsInputKeyDown(EKeys::O);

		if (bE && !bPrevE && (bPlayerSeated || bNear))
		{
			ToggleEnterExit();
		}
		if (bU && !bPrevU && (bPlayerSeated || bNear))
		{
			ToggleWindows();
		}
		if (bO && !bPrevO && (bPlayerSeated || bNear))
		{
			ToggleRoof();
		}

		bPrevE = bE;
		bPrevU = bU;
		bPrevO = bO;

		if (bPlayerSeated)
		{
			const float Throttle = (PC->IsInputKeyDown(EKeys::W) ? 1.0f : 0.0f) - (PC->IsInputKeyDown(EKeys::S) ? 1.0f : 0.0f);
			const float Steer = (PC->IsInputKeyDown(EKeys::D) ? 1.0f : 0.0f) - (PC->IsInputKeyDown(EKeys::A) ? 1.0f : 0.0f);
			const bool bBrake = PC->IsInputKeyDown(EKeys::SpaceBar);

			if (bBrake)
			{
				CurrentSpeed_cms = FMath::FInterpConstantTo(CurrentSpeed_cms, 0.0f, DeltaSeconds, BrakeDecel_cms2);
			}
			else if (!FMath::IsNearlyZero(Throttle))
			{
				CurrentSpeed_cms = FMath::Clamp(CurrentSpeed_cms + Throttle * Acceleration_cms2 * DeltaSeconds,
					-MaxSpeed_cms * 0.35f, MaxSpeed_cms);
			}
			else
			{
				CurrentSpeed_cms = FMath::FInterpConstantTo(CurrentSpeed_cms, 0.0f, DeltaSeconds, DragDecel_cms2);
			}

			if (!FMath::IsNearlyZero(CurrentSpeed_cms, 10.0f) && !FMath::IsNearlyZero(Steer))
			{
				const float SpeedFactor = FMath::Clamp(FMath::Abs(CurrentSpeed_cms) / 600.0f, 0.25f, 1.0f);
				const float DirSign = (CurrentSpeed_cms >= 0.0f) ? 1.0f : -1.0f;
				AddActorWorldRotation(FRotator(0.0f, Steer * DirSign * TurnRate_degPerSec * SpeedFactor * DeltaSeconds, 0.0f));
			}
		}
		else
		{
			CurrentSpeed_cms = FMath::FInterpConstantTo(CurrentSpeed_cms, 0.0f, DeltaSeconds, BrakeDecel_cms2);
		}

		// Keep the view aligned with the car heading while driving (the pawn's own look input is off).
		if (bPlayerSeated)
		{
			const float CarYaw = GetActorRotation().Yaw;
			const FRotator View = PC->GetControlRotation();
			if (FMath::Abs(FMath::FindDeltaAngleDegrees(View.Yaw, CarYaw)) > 0.01f)
			{
				FRotator Aligned = View;
				Aligned.Yaw = CarYaw;
				PC->SetControlRotation(Aligned);
			}
		}
	}

	if (!FMath::IsNearlyZero(CurrentSpeed_cms, 1.0f))
	{
		FVector NewLoc = GetActorLocation() + GetActorForwardVector() * (CurrentSpeed_cms * DeltaSeconds);
		NewLoc.X = FMath::Clamp(NewLoc.X, -WorldClampXY.X, WorldClampXY.X);
		NewLoc.Y = FMath::Clamp(NewLoc.Y, -WorldClampXY.Y, WorldClampXY.Y);
		SetActorLocation(NewLoc, false, nullptr, ETeleportType::None);
	}

	if (GEngine && (bPlayerSeated || bNear))
	{
		const float Scale = bRoofOpen ? ConvertibleAirflowScale : (bWindowsOpen ? OpenWindowsAirflowScale : SealedAirflowScale);
		const FString Msg = bPlayerSeated
			? FString::Printf(TEXT("CAR: %.0f km/h | Roof: %s [O] | Windows: %s [U] | AirflowScale: %.2f | Drive [WASD] Brake [Space] Exit [E]"),
				GetSpeedKmh(), bRoofOpen ? TEXT("OPEN") : TEXT("CLOSED"), bWindowsOpen ? TEXT("OPEN") : TEXT("CLOSED"), Scale)
			: FString::Printf(TEXT("WIND SHOWCASE CAR: Press [E] to Enter | Roof: %s [O] | Windows: %s [U]"),
				bRoofOpen ? TEXT("OPEN") : TEXT("CLOSED"), bWindowsOpen ? TEXT("OPEN") : TEXT("CLOSED"));
		GEngine->AddOnScreenDebugMessage(9001, 0.15f, bPlayerSeated ? FColor::Cyan : FColor::Yellow, Msg);
	}
}
