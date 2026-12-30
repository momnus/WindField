#include "WindListenerComponent.h"

#include "Components/AudioComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PhysicsVolume.h"
#include "GameFramework/WorldSettings.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Sound/SoundBase.h"
#include "UObject/UObjectIterator.h"
#include "WindFieldConsole.h"
#include "WindFieldInterface.h"
#include "WindFieldLog.h"
#include "WindFieldSettings.h"
#include "WindFieldSubsystem.h"
#include "WindObstacleUserData.h"

DECLARE_CYCLE_STAT(TEXT("Listener Tick"), STAT_WindField_Listener, STATGROUP_WindField);

namespace WindListenerPrivate
{
	int32 HeightAwareLee = 1;
	static FAutoConsoleVariableRef CVarHeightAwareLee(TEXT("wind.Lee.Height"), HeightAwareLee,
		TEXT("1 = the lee follows obstacle height and porosity, low fences are seen, the wind profile is measured from the terrain ")
		TEXT("with the displacement height (default). 0 = the lee by distance only, height above the surface below (the model before, for A/B)."));

	int32 TerrainRelief = 1;
	static FAutoConsoleVariableRef CVarTerrainRelief(TEXT("wind.Terrain"), TerrainRelief,
		TEXT("1 = 8-point terrain relief ring at 1 Hz (crest speed-up, hollow and lee-slope shelter, default). 0 = off (A/B)."));

	int32 RoomsEnabled = 1;
	static FAutoConsoleVariableRef CVarRoomsEnabled(TEXT("wind.Rooms"), RoomsEnabled,
		TEXT("1 = room detection, directional openings, slit whistles and Helmholtz resonance (default). 0 = off (A/B)."));

	/** Rays toward the wind that get the obstacle-height treatment (a trace down onto each obstacle). */
	constexpr int32 MaxLeeRays = 3;
	/** The tallest obstacle the trace down can measure, cm. */
	constexpr float MaxObstacleHeight_cm = 3000.f;
	/** Upwind rays reach this far: the lee of an 8 m wall is ~65 m long. Shorter RayLength_cm still bounds the other rays. */
	constexpr float UpwindReach_cm = 6000.f;
	/** Height of the low rays above the floor: fences below the ears. */
	constexpr float LowRayHeight_cm = 50.f;
	/** How deep the terrain is searched below the listener, cm. */
	constexpr float MaxTerrainDepth_cm = 30000.f;
	/** How far up terrain is searched when none is below (basement, subway, cave), cm. */
	constexpr float MaxSubterraneanDepth_cm = 6000.f;
	/** Reach of the 1-bounce coupled-room rays cast from just past an interior doorway, cm. */
	constexpr float CoupledRoomReach_cm = 1500.f;
	/** Reach and pitch of the 4 high-window rays (transoms, clerestory, basement hoppers above the fan), cm / deg. */
	constexpr float HighWindowReach_cm = 1200.f;
	constexpr float HighWindowPitch_deg = 25.f;
	/** Admission of a high window relative to a door-height opening. */
	constexpr float HighWindowScale = 0.6f;
	/** Wind.Opening contribution of a fully transmitting closed pane (AcousticTransmission = 1). */
	constexpr float GlassOpeningWeight = 0.30f;
	/** A longer step in one frame is a teleport, unless it continues the previous frame's motion. */
	constexpr float TeleportStep_cm = 500.f;
	/** A step this fast is always a teleport (120 m/s). */
	constexpr float TeleportSpeed_cms = 12000.f;
	/** Closed glass airflow gain: AcousticTransmission 0.35 facing upwind gives 0.525 (below an open window's 0.6). */
	constexpr float GlassAirflowGain = 1.5f;
	/** Soft airflow share kept through leeward/crosswind glass: 0.35 panes give 0.357 at zero WindWeight, 0.525 upwind. */
	constexpr float GlassLeewardAirflowWeight = 0.6f;
	const FName GroundTag(TEXT("WindGround"));

	/** Landscape collision, or an actor or component tagged WindGround. */
	bool IsGround(const FHitResult& Hit)
	{
		const UPrimitiveComponent* Component = Hit.GetComponent();
		if (!Component)
		{
			return false;
		}
		if (Component->IsA<ULandscapeHeightfieldCollisionComponent>() || Component->ComponentHasTag(GroundTag))
		{
			return true;
		}
		const AActor* Actor = Hit.GetActor();
		return Actor && Actor->ActorHasTag(GroundTag);
	}

	/**
	 * Traces along [Start, End] skipping up to MaxPasses non-ground surfaces (roofs, floors, canopies) using IsGround.
	 * Returns true and writes OutGroundZ when a valid ground hit is found.
	 */
	bool TraceTerrainZ(const UWorld* World, const FVector& Start, const FVector& End, ECollisionChannel Channel,
		const FCollisionQueryParams& BaseParams, int32 MaxPasses, double& OutGroundZ, int32& InOutTraceCount, FHitResult* OutHit = nullptr)
	{
		if (!World)
		{
			return false;
		}
		FCollisionQueryParams TerrainParams = BaseParams;
		for (int32 Pass = 0; Pass < MaxPasses; ++Pass)
		{
			FHitResult Hit;
			++InOutTraceCount;
			if (!World->LineTraceSingleByChannel(Hit, Start, End, Channel, TerrainParams))
			{
				break;
			}
			if (Hit.bStartPenetrating)
			{
				if (!IsGround(Hit) && Hit.GetComponent())
				{
					TerrainParams.AddIgnoredComponent(Hit.GetComponent());
					continue;
				}
				return false;
			}
			if (IsGround(Hit))
			{
				OutGroundZ = Hit.ImpactPoint.Z;
				if (OutHit)
				{
					*OutHit = Hit;
				}
				return true;
			}
			if (Hit.GetComponent())
			{
				TerrainParams.AddIgnoredComponent(Hit.GetComponent());
			}
			else
			{
				break;
			}
		}
		return false;
	}

	/** Porosity from Wind Obstacle User Data on the component, then on its static mesh. No data = solid (0). */
	float ObstaclePorosity(const UPrimitiveComponent* Component)
	{
		if (!Component)
		{
			return 0.f;
		}
		UPrimitiveComponent* Mutable = const_cast<UPrimitiveComponent*>(Component);   // the user data getters are not const
		const UWindObstacleUserData* Data = Cast<UWindObstacleUserData>(Mutable->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
		if (!Data)
		{
			if (const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Component))
			{
				if (UStaticMesh* Mesh = MeshComponent->GetStaticMesh())
				{
					Data = Cast<UWindObstacleUserData>(Mesh->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
				}
			}
		}
		return Data ? FMath::Clamp(Data->Porosity, 0.f, 1.f) : 0.f;
	}

	/** Acoustic transmission (e.g. closed glass = 0.35) from Wind Obstacle User Data on component or static mesh. */
	float ObstacleAcousticTransmission(const UPrimitiveComponent* Component)
	{
		if (!Component)
		{
			return 0.f;
		}
		UPrimitiveComponent* Mutable = const_cast<UPrimitiveComponent*>(Component);
		const UWindObstacleUserData* Data = Cast<UWindObstacleUserData>(Mutable->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
		if (!Data)
		{
			if (const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Component))
			{
				if (UStaticMesh* Mesh = MeshComponent->GetStaticMesh())
				{
					Data = Cast<UWindObstacleUserData>(Mesh->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
				}
			}
		}
		return Data ? FMath::Clamp(Data->AcousticTransmission, 0.f, 1.f) : 0.f;
	}
}

UWindListenerComponent::UWindListenerComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	SingingVoices.SetNum(MaxSingingVoices);
}

void UWindListenerComponent::BeginPlay()
{
	Super::BeginPlay();

	if (bSendToOwnerAudioComponents && GetOwner())
	{
		TInlineComponentArray<UAudioComponent*> OwnerAudio(GetOwner());
		for (UAudioComponent* AC : OwnerAudio)
		{
			AddTarget(AC);
		}
	}
	if (Targets.IsEmpty())
	{
		UE_LOG(LogWindField, Warning, TEXT("WindListener on %s: no Audio Component to send Wind.* to"), *GetNameSafe(GetOwner()));
	}
	UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (!Wind)
	{
		UE_LOG(LogWindField, Warning, TEXT("WindListener on %s: no Wind Field in this world, listener idle"), *GetNameSafe(GetOwner()));
		SetComponentTickEnabled(false);
		return;
	}
	bPrimaryListener = Wind->ClaimPrimaryListener(this);
	if (!bPrimaryListener)
	{
		UE_LOG(LogWindField, Warning,
			TEXT("WindListener on %s: another Wind Listener already drives the wind state in this world. This one only sends Wind.* to its own audio; it takes over when the first one is removed."),
			*GetNameSafe(GetOwner()));
	}
}

void UWindListenerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (Wind && Wind->IsPrimaryListener(this))
	{
		// Only the primary listener owns the shared state: a second listener leaving must not reset it for the first.
		Wind->SetSingingReactors({});
		Wind->SetListenerExposure(1.f);
		Wind->ReleasePrimaryListener(this);
	}
	bPrimaryListener = false;
	Super::EndPlay(EndPlayReason);
}

void UWindListenerComponent::AddTarget(UAudioComponent* Target)
{
	if (Target)
	{
		Targets.AddUnique(Target);
		bTargetsChecked = false;
	}
}

void UWindListenerComponent::CheckTargets()
{
	// Defensive and loud once: a sound without the interface silently ignores every Wind.* parameter.
	bTargetsChecked = true;
	for (const UAudioComponent* AC : Targets)
	{
		if (!AC || !AC->Sound)
		{
			continue;
		}
		const int32 Minor = WindFieldInterface::GetImplementedMinorVersion(AC->Sound);
		if (Minor == INDEX_NONE)
		{
			UE_LOG(LogWindField, Warning, TEXT("WindListener: %s on %s does not implement the Wind interface (MetaSound -> Interfaces -> Wind)"),
				*AC->Sound->GetName(), *GetNameSafe(AC->GetOwner()));
		}
		else
		{
			UE_LOG(LogWindField, Log, TEXT("WindListener: %s on %s implements Wind %d.%d"),
				*AC->Sound->GetName(), *GetNameSafe(AC->GetOwner()), WindFieldInterface::MajorVersion, Minor);
		}
	}
}

bool UWindListenerComponent::GetProbeView(const UWindFieldSubsystem& Wind, FVector& OutLocation, FRotator& OutRotation) const
{
	switch (ProbeOrigin)
	{
	case EWindProbeOrigin::Owner:
		if (const AActor* OwnerActor = GetOwner())
		{
			OutLocation = OwnerActor->GetActorLocation();
			OutRotation = OwnerActor->GetActorRotation();
			return true;
		}
		return false;

	case EWindProbeOrigin::PlayerCamera:
	{
		const APlayerController* PC = GEngine ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr;
		if (PC && PC->PlayerCameraManager)
		{
			OutLocation = PC->PlayerCameraManager->GetCameraLocation();
			OutRotation = PC->PlayerCameraManager->GetCameraRotation();
			return true;
		}
		return false;
	}

	case EWindProbeOrigin::CharacterPositionCameraRotation:
	{
		const APlayerController* PC = GEngine ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr;
		if (PC && PC->GetPawn())
		{
			OutLocation = PC->GetPawn()->GetPawnViewLocation();
			if (PC->PlayerCameraManager)
			{
				OutRotation = PC->PlayerCameraManager->GetCameraRotation();
			}
			else
			{
				FVector DummyLoc;
				if (!Wind.GetLocalAudioListenerView(DummyLoc, OutRotation))
				{
					OutRotation = PC->GetControlRotation();
				}
			}
			return true;
		}
		return Wind.GetLocalAudioListenerView(OutLocation, OutRotation);
	}

	default:
		return Wind.GetLocalAudioListenerView(OutLocation, OutRotation);
	}
}

float UWindListenerComponent::HeightSpeedFactor(float Height_m, float Roughness_m, float ReferenceHeight_m, float Displacement_m)
{
	if (Roughness_m <= 0.f)
	{
		return 1.f;
	}
	// Log wind profile over a displaced zero plane: U(z) ~ ln((z - d) / z0), relative to the reference height.
	// The law holds only well above the plane: below max(0.5 m, 2 z0) above it, and inside the trees or the street canyons
	// (z < d), the height is floored. The floor is a smooth max over a blend width d (the roughness sublayer), so the
	// curve rises steadily from the ground through the tops without a kink; d = 0 is the plain max, the profile without
	// displacement exactly.
	const float D = FMath::Max(Displacement_m, 0.f);
	const float Floor = FMath::Max(0.5f, Roughness_m * 2.f);
	auto Effective = [D, Floor](float Z)
	{
		const float A = Z - D;
		return 0.5f * (A + Floor + FMath::Sqrt(FMath::Square(A - Floor) + D * D));
	};
	return FMath::Clamp(FMath::Loge(Effective(Height_m) / Roughness_m) / FMath::Loge(Effective(ReferenceHeight_m) / Roughness_m), 0.f, 3.f);
}

float UWindListenerComponent::LeeOpenness(float Distance_m, float ObstacleHeight_m, float Porosity, float LeeLengthFactor)
{
	// The shelter behind an obstacle fades out over LeeLengthFactor heights; air passing through shortens it.
	const float Lee_m = FMath::Max(LeeLengthFactor, 0.f) * FMath::Max(ObstacleHeight_m, 0.f) * (1.f - FMath::Clamp(Porosity, 0.f, 1.f));
	return Lee_m > KINDA_SMALL_NUMBER ? FMath::Clamp(Distance_m / Lee_m, 0.f, 1.f) : 1.f;
}

float UWindListenerComponent::HeadIntensity(float Airflow_ms, const FWindProfileRow& Profile, float GameIntensity)
{
	if (Profile.LoudnessExponent <= 0.f)
	{
		return GameIntensity;
	}
	// At intensity 0.6 the profile speed is URef: standing still in that wind sends 0.6, like before.
	const float URef = FMath::Max(FMath::Lerp(Profile.WindMin_ms, Profile.WindMax_ms, 0.6f), 0.1f);
	return FMath::Clamp(0.6f * FMath::Pow(FMath::Max(Airflow_ms, 0.f) / URef, Profile.LoudnessExponent), 0.f, 2.f);
}

float UWindListenerComponent::TerrainReliefSpeedFactor(float DeltaH_m, float UpwindSlope, float Radius_m, float TerrainSpeedUp)
{
	if (Radius_m <= KINDA_SMALL_NUMBER || TerrainSpeedUp <= 0.f)
	{
		return 1.f;
	}
	// Jackson-Hunt hilltop speed-up: ~ 1 + 1.6 * H / L. Crest (+DeltaH) speeds up, hollow (-DeltaH) slows down.
	const float Base = 1.f + TerrainSpeedUp * (DeltaH_m / Radius_m);

	// Lee slope behind a ridge (upwind terrain higher than the listener -> UpwindSlope > 0): smooth shelter without steps.
	const float LeeT = FMath::SmoothStep(0.f, 0.4f, UpwindSlope);
	const float LeeStrength = FMath::Clamp(TerrainSpeedUp / 1.6f, 0.f, 1.f);
	const float LeeFactor = FMath::Lerp(1.f, 0.55f, LeeT * LeeStrength);

	return FMath::Clamp(Base * LeeFactor, TerrainSpeedMin, TerrainSpeedMax);
}

FWindTerrainResult UWindListenerComponent::EvaluateTerrainRing(float ListenerGroundZ_m, TArrayView<const FWindTerrainRingSample> Samples,
	const FVector2D& WindDirection, float Radius_m, float TerrainSpeedUp)
{
	FWindTerrainResult Result;
	if (Radius_m <= KINDA_SMALL_NUMBER || TerrainSpeedUp <= 0.f)
	{
		return Result;
	}

	const FVector2D Wind2D = WindDirection.GetSafeNormal();
	const FVector2D Upwind = Wind2D.IsNearlyZero() ? FVector2D(-1.f, 0.f) : -Wind2D;

	float SumZ = 0.f;
	float UpwindSumZ = 0.f;
	float UpwindWeightSum = 0.f;
	int32 ValidCount = 0;

	for (const FWindTerrainRingSample& S : Samples)
	{
		if (!S.bValid)
		{
			continue;
		}
		++ValidCount;
		SumZ += S.GroundZ_m;

		const FVector2D Dir = S.Direction.GetSafeNormal();
		if (!Dir.IsNearlyZero())
		{
			const float Align = FMath::Max(0.f, static_cast<float>(FVector2D::DotProduct(Dir, Upwind)));
			const float Weight = Align * Align;
			if (Weight > 0.f)
			{
				UpwindSumZ += S.GroundZ_m * Weight;
				UpwindWeightSum += Weight;
			}
		}
	}

	if (ValidCount == 0)
	{
		return Result;
	}

	const float MeanZ = SumZ / static_cast<float>(ValidCount);
	const float DeltaH_m = ListenerGroundZ_m - MeanZ;
	const float UpwindMeanZ = UpwindWeightSum > KINDA_SMALL_NUMBER ? (UpwindSumZ / UpwindWeightSum) : MeanZ;
	const float UpwindSlope = (UpwindMeanZ - ListenerGroundZ_m) / Radius_m;
	const float RawFactor = TerrainReliefSpeedFactor(DeltaH_m, UpwindSlope, Radius_m, TerrainSpeedUp);

	// Blend smoothly toward 1 when fewer than half of the 8 samples hit ground (e.g. near a finite WindGround edge).
	const float Coverage = FMath::Clamp(static_cast<float>(ValidCount) / 4.f, 0.f, 1.f);
	Result.DeltaH_m = DeltaH_m;
	Result.UpwindSlope = UpwindSlope;
	Result.SpeedFactor = FMath::Lerp(1.f, RawFactor, Coverage);
	Result.ValidCount = ValidCount;
	Result.bValid = true;
	return Result;
}

bool UWindListenerComponent::IsInRoom(float SkyOpenness, float OmniOpenness, float SkyThreshold, float OpenThreshold)
{
	return SkyOpenness < SkyThreshold && OmniOpenness < OpenThreshold;
}

bool UWindListenerComponent::IsInRoomWithHysteresis(bool bWasInRoom, float SkyOpenness, float OmniOpenness,
	float SkyThreshold, float OpenThreshold, float Margin)
{
	const float M = FMath::Max(Margin, 0.f);
	if (bWasInRoom)
	{
		return SkyOpenness < FMath::Min(SkyThreshold + M, 1.f) && OmniOpenness < FMath::Min(OpenThreshold + M, 1.f);
	}
	return IsInRoom(SkyOpenness, OmniOpenness, SkyThreshold, OpenThreshold);
}

float UWindListenerComponent::ComputeOpeningPan(TArrayView<const FWindRoomOpening> Openings, const FVector2D& ListenerRight)
{
	if (Openings.IsEmpty() || ListenerRight.IsNearlyZero())
	{
		return 0.f;
	}
	const FVector2D Right = ListenerRight.GetSafeNormal();
	FVector2D DirSum = FVector2D::ZeroVector;
	for (const FWindRoomOpening& Op : Openings)
	{
		const float W = FMath::Max(Op.WindWeight, 0.1f) * FMath::Clamp(Op.Openness, 0.f, 1.f) * FMath::Clamp(Op.TransmissionScale, 0.f, 1.f);
		DirSum += Op.Direction.GetSafeNormal() * W;
	}
	if (DirSum.IsNearlyZero())
	{
		return 0.f;
	}
	return FMath::Clamp(static_cast<float>(FVector2D::DotProduct(DirSum.GetSafeNormal(), Right)), -1.f, 1.f);
}

float UWindListenerComponent::GetSuggestedReverbSend() const
{
	if (!bInRoom || bUnderwater)
	{
		return 0.f;
	}
	// Map RoomVolume_m3 (30..2000 m^3) smoothly to 0.25..1.0 send level (small room = subtle, large hall = rich).
	const float LogNorm = FMath::Clamp((FMath::Loge(FMath::Max(RoomVolume_m3, 10.f)) - FMath::Loge(30.f)) / (FMath::Loge(2000.f) - FMath::Loge(30.f)), 0.f, 1.f);
	return FMath::Lerp(0.25f, 1.f, LogNorm);
}

float UWindListenerComponent::OpeningWindWeight(const FVector2D& OpeningDir, const FVector2D& WindDirection, float DownwindShare)
{
	const float Share = FMath::Clamp(DownwindShare, 0.f, 1.f);
	const FVector2D Wind2D = WindDirection.GetSafeNormal();
	const FVector2D Upwind = Wind2D.IsNearlyZero() ? FVector2D(-1.f, 0.f) : -Wind2D;
	const FVector2D Open2D = OpeningDir.GetSafeNormal();
	if (Open2D.IsNearlyZero())
	{
		return Share;
	}
	// cos^2 alignment toward where the wind comes from (same directional law as UpwindOpen);
	// leeward/crosswind openings retain a small suction share (~0.2).
	const float Align = FMath::Max(0.f, static_cast<float>(FVector2D::DotProduct(Open2D, Upwind)));
	return FMath::Lerp(Share, 1.f, Align * Align);
}

float UWindListenerComponent::ComputeSkyCone(float CenterSky, const float PeripheralSky[4])
{
	// Center 0.40 + upwind 0.30 + left / downwind / right 0.10 each: a canopy open toward the wind (balcony, porch)
	// is open where it matters for the flow; a skylight or a roof edge on the lee side counts less.
	static constexpr float PeripheralWeights[4] = { 0.30f, 0.10f, 0.10f, 0.10f };
	float Sum = 0.40f * FMath::Clamp(CenterSky, 0.f, 1.f);
	for (int32 i = 0; i < 4; ++i)
	{
		Sum += PeripheralWeights[i] * FMath::Clamp(PeripheralSky[i], 0.f, 1.f);
	}
	return FMath::Clamp(Sum, 0.f, 1.f);
}

float UWindListenerComponent::ComputeChannelVenturiFactor(float InChannel, const FVector2D& PassageAxis, const FVector2D& WindDir, float MaxVenturi)
{
	const float MaxFactor = FMath::Clamp(MaxVenturi, 1.f, 1.6f);
	if (InChannel <= KINDA_SMALL_NUMBER || MaxFactor <= 1.f)
	{
		return 1.f;
	}
	const FVector2D AxisN = PassageAxis.GetSafeNormal();
	const FVector2D WindN = WindDir.GetSafeNormal();
	if (AxisN.IsNearlyZero() || WindN.IsNearlyZero())
	{
		return 1.f;
	}
	// Longitudinal alignment (cos^2): canyon along wind speeds up (Venturi), canyon across wind does not.
	const float CosA = FMath::Abs(static_cast<float>(FVector2D::DotProduct(AxisN, WindN)));
	const float Align = CosA * CosA;
	return FMath::Lerp(1.f, MaxFactor, FMath::Clamp(InChannel, 0.f, 1.f) * Align);
}

bool UWindListenerComponent::UpdateListenerVelocity(FVector& InOutVelocity, FVector& InOutLastRawVelocity, const FVector& Step_cm, float DeltaTime)
{
	const FVector Raw = Step_cm / DeltaTime;
	// Fast travel covers a long step in a slow frame (120 km/h: 5 m in 150 ms), so a long step alone is not a teleport.
	const bool bLongStep = Step_cm.SizeSquared() > FMath::Square(WindListenerPrivate::TeleportStep_cm);
	const bool bContinuesMotion = FVector::DistSquared(Step_cm, InOutLastRawVelocity * DeltaTime) <= FMath::Square(WindListenerPrivate::TeleportStep_cm);
	const bool bTeleport = Raw.SizeSquared() >= FMath::Square(WindListenerPrivate::TeleportSpeed_cms) || (bLongStep && !bContinuesMotion);
	InOutLastRawVelocity = Raw;
	InOutVelocity = bTeleport ? FVector::ZeroVector : FMath::Lerp(InOutVelocity, Raw, 1.f - FMath::Exp(-DeltaTime / 0.25f));
	return bTeleport;
}

float UWindListenerComponent::ComputeGlassOpeningContribution(float AcousticTransmission, float WindWeight)
{
	return FMath::Clamp(AcousticTransmission, 0.f, 1.f) * WindListenerPrivate::GlassOpeningWeight * FMath::Clamp(WindWeight, 0.f, 1.f);
}

float UWindListenerComponent::ComputeGlassAirflowShare(TArrayView<const FWindRoomOpening> Openings)
{
	float Best = 0.f;
	for (const FWindRoomOpening& Op : Openings)
	{
		if (!Op.bIsGlass)
		{
			continue;
		}
		// TransmissionScale holds the 0.30-weighted Wind.Opening contribution; recover the raw pane transmission.
		const float RawTransmission = FMath::Clamp(Op.TransmissionScale / WindListenerPrivate::GlassOpeningWeight, 0.f, 1.f);
		const float DirectionalWeight = FMath::Lerp(WindListenerPrivate::GlassLeewardAirflowWeight, 1.f, FMath::Clamp(Op.WindWeight, 0.f, 1.f));
		const float Share = RawTransmission * DirectionalWeight * WindListenerPrivate::GlassAirflowGain;
		Best = FMath::Max(Best, Share);
	}
	return FMath::Clamp(Best, 0.f, 1.f);
}

float UWindListenerComponent::ComputeRoomOpening(bool bIndoors, TArrayView<const FWindRoomOpening> Openings,
	const FVector2D& WindDirection, float DownwindShare, float OpeningGain)
{
	if (!bIndoors || Openings.IsEmpty() || OpeningGain <= 0.f)
	{
		return 0.f;
	}
	float Sum = 0.f;
	for (const FWindRoomOpening& Op : Openings)
	{
		const float Weight = OpeningWindWeight(Op.Direction, WindDirection, DownwindShare);
		const float WidthFactor = FMath::Clamp(Op.Width_m / 1.5f, 0.08f, 1.f);
		const float Trans = FMath::Clamp(Op.TransmissionScale, 0.f, 1.f);
		Sum += FMath::Clamp(Op.Openness, 0.f, 1.f) * Weight * WidthFactor * Trans;
	}
	return FMath::Clamp(Sum * OpeningGain, 0.f, 1.f);
}

float UWindListenerComponent::EstimateRoomVolume_m3(TArrayView<const float> RayDistances_m, float RoomHeight_m)
{
	const int32 N = RayDistances_m.Num();
	if (N < 4 || RoomHeight_m <= KINDA_SMALL_NUMBER)
	{
		return 0.f;
	}
	const float SinStep = FMath::Sin(2.f * PI / static_cast<float>(N));
	float AreaSum = 0.f;
	for (int32 i = 0; i < N; ++i)
	{
		const float R0 = FMath::Max(RayDistances_m[i], 0.2f);
		const float R1 = FMath::Max(RayDistances_m[(i + 1) % N], 0.2f);
		AreaSum += R0 * R1;
	}
	const float FloorArea_m2 = 0.5f * SinStep * AreaSum;
	const float Height_m = FMath::Clamp(RoomHeight_m, 1.5f, 15.f);
	return FMath::Clamp(FloorArea_m2 * Height_m, 1.f, 5000.f);
}

float UWindListenerComponent::HelmholtzFrequency_Hz(float OpeningArea_m2, float RoomVolume_m3, float WallThickness_m)
{
	if (OpeningArea_m2 <= KINDA_SMALL_NUMBER || RoomVolume_m3 <= KINDA_SMALL_NUMBER)
	{
		return 0.f;
	}
	const float L_eff = FMath::Max(WallThickness_m, 0.f) + 1.7f * FMath::Sqrt(OpeningArea_m2 / PI);
	if (L_eff <= KINDA_SMALL_NUMBER)
	{
		return 0.f;
	}
	return (SpeedOfSound_ms / (2.f * PI)) * FMath::Sqrt(OpeningArea_m2 / (RoomVolume_m3 * L_eff));
}

float UWindListenerComponent::ComputeRoomResonance_Hz(bool bIndoors, TArrayView<const FWindRoomOpening> Openings, float RoomVolume_m3)
{
	if (!bIndoors || Openings.IsEmpty() || RoomVolume_m3 <= KINDA_SMALL_NUMBER)
	{
		return 0.f;
	}
	float Conductivity = 0.f;
	for (const FWindRoomOpening& Op : Openings)
	{
		if (Op.bIsGlass || Op.Width_m <= KINDA_SMALL_NUMBER || Op.Height_m <= KINDA_SMALL_NUMBER)
		{
			continue;
		}
		const float Area_m2 = Op.Width_m * Op.Height_m;
		const float L_eff = FMath::Max(Op.WallThickness_m, 0.f) + 1.7f * FMath::Sqrt(Area_m2 / PI);
		if (L_eff > KINDA_SMALL_NUMBER)
		{
			Conductivity += Area_m2 / L_eff;
		}
	}
	if (Conductivity <= KINDA_SMALL_NUMBER)
	{
		return 0.f;
	}
	return (SpeedOfSound_ms / (2.f * PI)) * FMath::Sqrt(Conductivity / RoomVolume_m3);
}

float UWindListenerComponent::SlitWhistleFrequency_Hz(float FlowSpeed_ms, float SlitWidth_m)
{
	if (FlowSpeed_ms <= KINDA_SMALL_NUMBER || SlitWidth_m <= KINDA_SMALL_NUMBER)
	{
		return 0.f;
	}
	return 0.2f * FlowSpeed_ms / SlitWidth_m;
}

float UWindListenerComponent::EvaluateSlitScore(const FWindRoomOpening& Slit, float SlitMaxWidth_m, float WindWeight)
{
	if (!Slit.bIsSlit || Slit.Width_m <= 0.0005f || SlitMaxWidth_m <= 0.f || Slit.Width_m >= SlitMaxWidth_m)
	{
		return 0.f;
	}
	const float Proximity = FMath::Clamp(1.f - Slit.Distance_m / 12.f, 0.1f, 1.f);
	const float Narrowness = FMath::Clamp(1.f - 0.5f * (Slit.Width_m / SlitMaxWidth_m), 0.35f, 1.f);
	return FMath::Clamp(Proximity * FMath::Clamp(WindWeight, 0.f, 1.f) * Narrowness, 0.f, 1.f);
}

void UWindListenerComponent::FLinearSmoother::Reset(float InitialValue)
{
	Value = InitialValue;
	StartValue = InitialValue;
	TargetValue = InitialValue;
	Elapsed_s = 0.f;
	Duration_s = 0.f;
	bInitialized = false;
}

float UWindListenerComponent::FLinearSmoother::Update(float Target, float DeltaTime, float InterpTime_s)
{
	if (!bInitialized)
	{
		Value = StartValue = TargetValue = Target;
		Elapsed_s = 0.f;
		Duration_s = 0.f;
		bInitialized = true;
		return Value;
	}
	if (!FMath::IsNearlyEqual(Target, TargetValue, 1e-4f))
	{
		StartValue = Value;
		TargetValue = Target;
		Elapsed_s = 0.f;
		Duration_s = FMath::Max(InterpTime_s, 0.f);
	}
	if (Duration_s <= KINDA_SMALL_NUMBER)
	{
		Value = TargetValue;
		return Value;
	}
	Elapsed_s += FMath::Max(DeltaTime, 0.f);
	if (Elapsed_s >= Duration_s)
	{
		Value = TargetValue;
		Duration_s = 0.f;
	}
	else
	{
		Value = FMath::Lerp(StartValue, TargetValue, Elapsed_s / Duration_s);
	}
	return Value;
}

float UWindListenerComponent::CompensatedDiameter(float TargetFreq_Hz, float GraphSpeed_ms)
{
	if (TargetFreq_Hz <= KINDA_SMALL_NUMBER)
	{
		return WindFieldInterface::Defaults::EdgeDiameter_mm;
	}
	// MetaSound Strouhal: f = 200 * U / d  =>  d_eff = 200 * U / f.
	return FMath::Clamp(200.f * FMath::Max(GraphSpeed_ms, 0.f) / TargetFreq_Hz, 0.5f, 100.f);
}

FWindResonanceResult UWindListenerComponent::EvaluateResonance(float LocalSpeed_ms, float Diameter_mm, float NaturalFrequency_Hz,
	float LockInWidth, int32 Harmonics)
{
	FWindResonanceResult Result;
	const float D = FMath::Clamp(Diameter_mm, 0.5f, 100.f);
	const float U = FMath::Max(LocalSpeed_ms, 0.f);
	Result.VortexFreq_Hz = U > KINDA_SMALL_NUMBER ? (200.f * U / D) : 0.f;
	Result.OutputFreq_Hz = Result.VortexFreq_Hz;
	Result.EffectiveDiameter_mm = D;
	Result.Gain = 1.f;

	if (NaturalFrequency_Hz <= 0.f || Result.VortexFreq_Hz <= KINDA_SMALL_NUMBER)
	{
		return Result;
	}

	const int32 MaxH = FMath::Clamp(Harmonics, 1, 8);
	const float Width = FMath::Clamp(LockInWidth, 0.02f, 0.5f);
	// Log-frequency half-width matching +-LockInWidth around each harmonic.
	const float Sigma = FMath::Loge(1.f + Width);

	int32 BestHarmonic = 1;
	float BestHarmonicFreq = NaturalFrequency_Hz;
	float BestLogDist = TNumericLimits<float>::Max();
	for (int32 n = 1; n <= MaxH; ++n)
	{
		const float Freq = n * NaturalFrequency_Hz;
		const float Dist = FMath::Abs(FMath::Loge(Result.VortexFreq_Hz / Freq));
		if (Dist < BestLogDist)
		{
			BestLogDist = Dist;
			BestHarmonic = n;
			BestHarmonicFreq = Freq;
		}
	}

	// Gaussian in log-frequency: 1 on the harmonic peak, 1/e at +-LockInWidth, fading to ResonanceFloor off-band.
	const float Ratio = BestLogDist / Sigma;
	const float Response = FMath::Exp(-Ratio * Ratio);
	Result.Gain = FMath::Lerp(ResonanceFloor, 1.f, Response);

	if (BestLogDist <= Sigma)
	{
		// Strictly inside the lock-in band: pitch sticks to the harmonic n * f1.
		Result.bLocked = true;
		Result.bPullingPitch = true;
		Result.LockedHarmonic = BestHarmonic;
		Result.OutputFreq_Hz = BestHarmonicFreq;
		Result.EffectiveDiameter_mm = CompensatedDiameter(BestHarmonicFreq, U);
	}
	else if (BestLogDist < 1.5f * Sigma)
	{
		// Narrow smooth release skirt right outside the band so unlocking glides back to pure Strouhal without a snap.
		const float T = FMath::SmoothStep(Sigma, 1.5f * Sigma, BestLogDist);
		Result.bPullingPitch = true;
		Result.OutputFreq_Hz = FMath::Exp(FMath::Lerp(FMath::Loge(BestHarmonicFreq), FMath::Loge(Result.VortexFreq_Hz), T));
		Result.EffectiveDiameter_mm = CompensatedDiameter(Result.OutputFreq_Hz, U);
	}
	return Result;
}

void UWindListenerComponent::SelectChorusVoices(TArray<FWindChorusSlot>& Slots, TArrayView<const FWindChorusCandidate> Candidates,
	float DeltaTime, float HoldDuration_s, float ReplaceRatio)
{
	Slots.SetNum(MaxSingingVoices);
	constexpr float MinActiveScore = 0.005f;
	const float Dt = FMath::Max(DeltaTime, 0.f);
	const float Hold = FMath::Max(HoldDuration_s, 0.f);
	const float Margin = FMath::Max(ReplaceRatio, 1.f);

	// 1. Refresh currently held slots; vacate any reactor that went silent or left range.
	for (FWindChorusSlot& Slot : Slots)
	{
		Slot.HoldRemaining_s = FMath::Max(0.f, Slot.HoldRemaining_s - Dt);
		if (Slot.ReactorId == 0)
		{
			Slot.Score = 0.f;
			continue;
		}
		const FWindChorusCandidate* Found = Candidates.FindByPredicate([Id = Slot.ReactorId](const FWindChorusCandidate& C)
		{
			return C.ReactorId == Id;
		});
		if (!Found || Found->Score < MinActiveScore)
		{
			Slot.ReactorId = 0;
			Slot.Score = 0.f;
			Slot.HoldRemaining_s = 0.f;
		}
		else
		{
			Slot.Score = Found->Score;
		}
	}

	// 2. Collect unassigned active candidates, loudest first (deterministic tie-break by Id).
	TArray<FWindChorusCandidate, TInlineAllocator<16>> Unassigned;
	for (const FWindChorusCandidate& Cand : Candidates)
	{
		if (Cand.ReactorId == 0 || Cand.Score < MinActiveScore)
		{
			continue;
		}
		const bool bAlreadyHeld = Slots.ContainsByPredicate([Id = Cand.ReactorId](const FWindChorusSlot& S) { return S.ReactorId == Id; });
		if (!bAlreadyHeld)
		{
			Unassigned.Add(Cand);
		}
	}
	Unassigned.Sort([](const FWindChorusCandidate& A, const FWindChorusCandidate& B)
	{
		return !FMath::IsNearlyEqual(A.Score, B.Score, 1e-5f) ? (A.Score > B.Score) : (A.ReactorId < B.ReactorId);
	});

	// 3. Fill empty slots first, then consider replacing expired occupied slots only if noticeably louder.
	for (const FWindChorusCandidate& Cand : Unassigned)
	{
		int32 EmptyIndex = INDEX_NONE;
		for (int32 s = 0; s < Slots.Num(); ++s)
		{
			if (Slots[s].ReactorId == 0)
			{
				EmptyIndex = s;
				break;
			}
		}
		if (EmptyIndex != INDEX_NONE)
		{
			Slots[EmptyIndex].ReactorId = Cand.ReactorId;
			Slots[EmptyIndex].Score = Cand.Score;
			Slots[EmptyIndex].HoldRemaining_s = Hold;
			continue;
		}

		int32 WeakestExpired = INDEX_NONE;
		for (int32 s = 0; s < Slots.Num(); ++s)
		{
			if (Slots[s].HoldRemaining_s <= 0.f
				&& (WeakestExpired == INDEX_NONE || Slots[s].Score < Slots[WeakestExpired].Score))
			{
				WeakestExpired = s;
			}
		}
		if (WeakestExpired != INDEX_NONE && Cand.Score > Slots[WeakestExpired].Score * Margin)
		{
			Slots[WeakestExpired].ReactorId = Cand.ReactorId;
			Slots[WeakestExpired].Score = Cand.Score;
			Slots[WeakestExpired].HoldRemaining_s = Hold;
		}
		else
		{
			break;
		}
	}

	// 4. Keep slot 0 (primary voice for Wind 1.0 and EdgeFront) occupied if any voice sings, and promote a clearly
	//    louder chorus voice into slot 0 once slot 0's hold expires.
	if (Slots[0].ReactorId == 0)
	{
		int32 BestOther = INDEX_NONE;
		for (int32 s = 1; s < Slots.Num(); ++s)
		{
			if (Slots[s].ReactorId != 0 && (BestOther == INDEX_NONE || Slots[s].Score > Slots[BestOther].Score))
			{
				BestOther = s;
			}
		}
		if (BestOther != INDEX_NONE)
		{
			Swap(Slots[0], Slots[BestOther]);
		}
	}
	else if (Slots[0].HoldRemaining_s <= 0.f)
	{
		int32 BestOther = INDEX_NONE;
		for (int32 s = 1; s < Slots.Num(); ++s)
		{
			if (Slots[s].ReactorId != 0 && Slots[s].Score > Slots[0].Score * Margin
				&& (BestOther == INDEX_NONE || Slots[s].Score > Slots[BestOther].Score))
			{
				BestOther = s;
			}
		}
		if (BestOther != INDEX_NONE)
		{
			Swap(Slots[0], Slots[BestOther]);
			Slots[0].HoldRemaining_s = Hold;
		}
	}
}

void UWindListenerComponent::AddIgnoredActors(FCollisionQueryParams& Params) const
{
	// The rays must not hit whoever carries the listener: the local pawn, or the owner (a camera rig, a pawn).
	Params.AddIgnoredActor(GetOwner());
	if (const APlayerController* PC = GEngine ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr)
	{
		Params.AddIgnoredActor(PC->GetPawn());
	}
}

void UWindListenerComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	SCOPE_CYCLE_COUNTER(STAT_WindField_Listener);
	const uint64 FrameStart = FPlatformTime::Cycles64();
	uint64 DebugTextCycles = 0;

	UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (!Wind)
	{
		return;
	}
	if (!bTargetsChecked)
	{
		CheckTargets();
	}
	bPrimaryListener = Wind->ClaimPrimaryListener(this);

	const FWindProfileRow Profile = Wind->GetProfile();
	FVector Cam;
	FRotator Rot;
	if (!GetProbeView(*Wind, Cam, Rot))
	{
		return;
	}
	if (bPrimaryListener)
	{
		Wind->SetListenerView(Cam, Rot);
	}
	ListenerLocation = Cam;
	bHasMeasured = true;

	// Velocity of the listener point from its motion (works for any probe origin: pawn, camera, vehicle, cinematic).
	if (bHasPrevView && DeltaTime > KINDA_SMALL_NUMBER)
	{
		if (UpdateListenerVelocity(ListenerVelocity, LastRawVelocity, Cam - PrevViewLocation, DeltaTime))
		{
			// Teleport / QA jump: the stale velocity is zeroed; refresh geometry, terrain, and room immediately.
			ProbeAccumulator = Profile.ProbeInterval_s;
			TerrainAccumulator = TerrainProbeInterval_s;
			RoomRefineAccumulator = RoomRefineInterval_s;
		}
	}
	PrevViewLocation = Cam;
	LastViewRotation = Rot;
	bHasPrevView = true;

	TerrainAccumulator += DeltaTime;
	RoomRefineAccumulator += DeltaTime;
	ProbeAccumulator += DeltaTime;
	if (ProbeAccumulator >= Profile.ProbeInterval_s)
	{
		const float ProbeStep = ProbeAccumulator;
		const float DebugDuration = ProbeAccumulator + 0.02f;
		ProbeAccumulator = 0.f;
		if (Wind->IsGeometryBypassed())
		{
			ResetGeometry();
		}
		else
		{
			const uint64 Start = FPlatformTime::Cycles64();
			Probe(Cam, Rot, DebugDuration);
			if (bUnderwater)
			{
				EdgeAmount = 0.f;
				Edge2Amount = 0.f;
				Edge3Amount = 0.f;
				if (bPrimaryListener)
				{
					Wind->SetSingingReactors({});
				}
			}
			else
			{
				FindEdge(Cam, ProbeStep, DebugDuration);
			}
			ProbeTime_ms = static_cast<float>(FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - Start));
		}
		if (bPrimaryListener)
		{
			Wind->SetListenerExposure(Exposure, bInRoom);
		}
	}

	SendAccumulator += DeltaTime;
	if (SendAccumulator >= Profile.FrontInterval_s)
	{
		const float SendStep = SendAccumulator;
		const float Duration = SendAccumulator + 0.05f;
		SendAccumulator = 0.f;

		FrontGust = bUnderwater ? 0.f : Wind->FrontGustAt(Cam);
		EdgeFront = 0.f;
		if (SingingVoices.Num() > 0 && SingingVoices[0].ReactorId != 0)
		{
			if (SingingVoices[0].ReactorId < 0)
			{
				// Virtual slit whistle voice sits on the room's exterior opening: gusts reach it directly.
				EdgeFront = FrontGust;
			}
			else if (const FWindReactorEntry* Entry = Wind->FindReactor(SingingVoices[0].ReactorId))
			{
				EdgeFront = Entry->FrontGust;
			}
		}
		SendParameters(SendStep);

#if !UE_BUILD_SHIPPING
		if (WindFieldCVars::Debug > 0 && GEngine)
		{
			const uint64 DebugStart = FPlatformTime::Cycles64();
			int32 ActiveVoices = 0;
			for (const FWindSingingVoice& V : SingingVoices)
			{
				ActiveVoices += (V.ReactorId != 0 && V.Amount > 0.f) ? 1 : 0;
			}
			const FString RoomStr = bInRoom
				? FString::Printf(TEXT("  room YES open %.2f res %.1f Hz"), Opening, RoomResonance_Hz)
				: FString();
			GEngine->AddOnScreenDebugMessage(static_cast<uint64>(0x57494E4C), Duration, FColor(120, 255, 140),
				FString::Printf(TEXT("WIND exp %.2f  chan %.2f  bal %.2f  edge %.1f mm x %.2f (%d voices)  front %.2f  edge-front %.2f%s%s"),
					Exposure, Channel, Balance, EdgeDiameter_mm, EdgeAmount, ActiveVoices, FrontGust, EdgeFront,
					*RoomStr, Wind->IsGeometryBypassed() ? TEXT("  [GEOMETRY BYPASS]") : TEXT("")));
			DebugTextCycles = FPlatformTime::Cycles64() - DebugStart;
		}
#endif
	}
	CostMeter.AddFrame(FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - FrameStart - DebugTextCycles), DeltaTime);
}

void UWindListenerComponent::RunProbeBench(const TArray<FString>& Args, UWorld* World)
{
	const int32 Runs = Args.Num() > 0 ? FMath::Clamp(FCString::Atoi(*Args[0]), 1, 10000) : 200;
	for (TObjectIterator<UWindListenerComponent> It; It; ++It)
	{
		UWindListenerComponent* L = *It;
		if (!L || L->GetWorld() != World || !L->bHasMeasured || !UWindFieldSubsystem::Get(L))
		{
			continue;
		}
		// The rays (shelter, height) and the singing-element search separately: their sum is one probe.
		const uint64 Start = FPlatformTime::Cycles64();
		for (int32 i = 0; i < Runs; ++i)
		{
			L->Probe(L->ListenerLocation, L->LastViewRotation, 0.f);
		}
		const uint64 Mid = FPlatformTime::Cycles64();
		for (int32 i = 0; i < Runs; ++i)
		{
			L->FindEdge(L->ListenerLocation, 0.f, 0.f);
		}
		const uint64 EdgeEnd = FPlatformTime::Cycles64();
		FCollisionQueryParams BenchParams(SCENE_QUERY_STAT(WindTerrainBench), false);
		L->AddIgnoredActors(BenchParams);
		double BenchFloorZ = 0.0, BenchTerrainZ = 0.0;
		const FWindProfileRow BenchProfile = UWindFieldSubsystem::Get(L)->GetProfile();
		L->MeasureHeight(L->ListenerLocation, BenchParams, BenchProfile.ReferenceHeight_m, BenchFloorZ, BenchTerrainZ, 0.f);
		const FVector BenchWindDir = UWindFieldSubsystem::Get(L)->GetDirection();
		const uint64 TerrainStart = FPlatformTime::Cycles64();
		for (int32 i = 0; i < Runs; ++i)
		{
			L->SampleTerrainRing(L->ListenerLocation, BenchTerrainZ, BenchParams, BenchWindDir, BenchProfile);
		}
		const double RaysMs = FPlatformTime::ToMilliseconds64(Mid - Start) / Runs;
		const double EdgeMs = FPlatformTime::ToMilliseconds64(EdgeEnd - Mid) / Runs;
		const double TerrainMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - TerrainStart) / Runs;
		const double TerrainPerProbeMs = TerrainMs * (BenchProfile.ProbeInterval_s / TerrainProbeInterval_s);
		UE_LOG(LogWindField, Display,
			TEXT("Probe bench on %s: %d runs, %.4f ms per probe (rays+room %.4f ms, %d+%d traces; singing search %.4f ms; terrain ring %.4f ms, %d traces @ 1 Hz -> %.4f ms/probe)"),
			*GetNameSafe(L->GetOwner()), Runs, RaysMs + EdgeMs + TerrainPerProbeMs, RaysMs, L->ProbeTraceCount, L->RoomTraceCount, EdgeMs,
			TerrainMs, L->TerrainTraceCount, TerrainPerProbeMs);
		return;
	}
	UE_LOG(LogWindField, Warning, TEXT("wind.Probe.Bench: no measuring Wind Listener in this world"));
}

namespace WindListenerPrivate
{
	static FAutoConsoleCommandWithWorldAndArgs CmdProbeBench(TEXT("wind.Probe.Bench"),
		TEXT("wind.Probe.Bench [N=200]: run the listener's geometry probe N times where it stands and log the mean cost per probe (ms) and its rays."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&UWindListenerComponent::RunProbeBench));
}

bool UWindListenerComponent::MeasureHeight(const FVector& Cam, const FCollisionQueryParams& Params, float ReferenceHeight_m, double& OutFloorZ, double& OutTerrainZ,
	float DebugDuration)
{
	using namespace WindListenerPrivate;
	const UWorld* World = GetWorld();
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	const bool bUseTerrain = HeightAwareLee != 0;

	// The floor: the nearest surface below (a roof counts). Over open void (no floor hit), fall back to ReferenceHeight_m
	// so HeightSpeedFactor stays 1.0 instead of spiking to a 100 m tower.
	GroundHeight_m = FMath::Max(ReferenceHeight_m, 0.5f);
	bHeightFromTerrain = false;
	OutFloorZ = Cam.Z - 170.0;
	OutTerrainZ = OutFloorZ;
	if (!World)
	{
		return false;
	}
	FHitResult FloorHit;
	++ProbeTraceCount;
	const bool bFloor = World->LineTraceSingleByChannel(FloorHit, Cam, Cam - FVector(0.f, 0.f, 10000.f), Settings->ProbeTraceChannel, Params);
	if (bFloor)
	{
		OutFloorZ = FloorHit.ImpactPoint.Z;
		OutTerrainZ = OutFloorZ;
		GroundHeight_m = FloorHit.Distance / 100.f;
	}
	if (!bUseTerrain)
	{
		bSubterranean = false;
		return bFloor;
	}
	if (bFloor && IsGround(FloorHit))
	{
		bHeightFromTerrain = true;
		bSubterranean = false;
		OutTerrainZ = FloorHit.ImpactPoint.Z;
		return true;
	}

	// On a roof or an upper floor: the wind profile counts from the terrain further down. Skip up to 8 non-ground surfaces
	// (multi-storey floor slabs, canopies); no terrain under the listener keeps the height above the floor (or ReferenceHeight_m).
	FCollisionQueryParams TerrainParams = Params;
	if (bFloor)
	{
		TerrainParams.AddIgnoredComponent(FloorHit.GetComponent());
	}
	FHitResult TerrainHit;
	if (TraceTerrainZ(World, Cam, Cam - FVector(0.f, 0.f, MaxTerrainDepth_cm), Settings->TerrainTraceChannel, TerrainParams, 8,
		OutTerrainZ, ProbeTraceCount, &TerrainHit))
	{
		GroundHeight_m = TerrainHit.Distance / 100.f;
		bHeightFromTerrain = true;
		bSubterranean = false;
		if (WindFieldCVars::Debug >= 2)
		{
			DrawDebugLine(GetWorld(), Cam, TerrainHit.ImpactPoint, FColor(180, 140, 60), false, DebugDuration, 0, 2.f);
		}
	}
	else if (!bTerrainMeasuredOnce || TerrainAccumulator >= TerrainProbeInterval_s)
	{
		// v2.1 subterranean: no terrain below, but Landscape / WindGround overhead = basement, subway, cave (1 Hz).
		double AboveZ = 0.0;
		FHitResult AboveHit;
		bSubterranean = TraceTerrainZ(World, Cam, Cam + FVector(0.f, 0.f, MaxSubterraneanDepth_cm), Settings->TerrainTraceChannel,
			Params, 8, AboveZ, ProbeTraceCount, &AboveHit);
		if (bSubterranean && WindFieldCVars::Debug >= 2)
		{
			DrawDebugLine(GetWorld(), Cam, AboveHit.ImpactPoint, FColor(150, 90, 40), false, DebugDuration, 0, 3.f);
		}
	}
	if (bSubterranean)
	{
		GroundHeight_m = FMath::Max(ReferenceHeight_m, 0.5f);
	}
	return bFloor;
}

void UWindListenerComponent::SampleTerrainRing(const FVector& Cam, double ListenerTerrainZ, const FCollisionQueryParams& Params,
	const FVector& WindDir, const FWindProfileRow& Profile)
{
	using namespace WindListenerPrivate;
	TerrainTraceCount = 0;
	for (int32 i = 0; i < TerrainRingCount; ++i)
	{
		TerrainRingHits[i] = false;
	}

	if (TerrainRelief == 0 || !bHeightFromTerrain || Profile.TerrainSampleRadius_m <= 0.f || Profile.TerrainSpeedUp <= 0.f)
	{
		bTerrainRingValid = false;
		TerrainSampleCount = 0;
		TerrainDeltaH_m = 0.f;
		TerrainUpwindSlope = 0.f;
		TerrainSpeedFactor = 1.f;
		return;
	}

	const UWorld* World = GetWorld();
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	const double Radius_cm = static_cast<double>(Profile.TerrainSampleRadius_m) * 100.0;
	const double StartZ = ListenerTerrainZ + MaxTerrainDepth_cm;
	const double EndZ = ListenerTerrainZ - MaxTerrainDepth_cm;

	FWindTerrainRingSample Samples[TerrainRingCount];
	for (int32 i = 0; i < TerrainRingCount; ++i)
	{
		const float AngleRad = FMath::DegreesToRadians(i * (360.f / TerrainRingCount));
		const float CosA = FMath::Cos(AngleRad);
		const float SinA = FMath::Sin(AngleRad);
		const double X = Cam.X + static_cast<double>(CosA) * Radius_cm;
		const double Y = Cam.Y + static_cast<double>(SinA) * Radius_cm;

		double HitZ = 0.0;
		const bool bHit = TraceTerrainZ(World, FVector(X, Y, StartZ), FVector(X, Y, EndZ),
			Settings->TerrainTraceChannel, Params, 8, HitZ, TerrainTraceCount);

		Samples[i].Direction = FVector2D(CosA, SinA);
		Samples[i].GroundZ_m = static_cast<float>(HitZ / 100.0);
		Samples[i].bValid = bHit;

		TerrainRingHits[i] = bHit;
		TerrainRingPoints[i] = FVector(X, Y, bHit ? HitZ : ListenerTerrainZ);
	}

	TerrainCenterPoint = FVector(Cam.X, Cam.Y, ListenerTerrainZ);
	const FWindTerrainResult Result = EvaluateTerrainRing(static_cast<float>(ListenerTerrainZ / 100.0),
		Samples, FVector2D(WindDir.X, WindDir.Y), Profile.TerrainSampleRadius_m, Profile.TerrainSpeedUp);

	TerrainDeltaH_m = Result.DeltaH_m;
	TerrainUpwindSlope = Result.UpwindSlope;
	TerrainSpeedFactor = Result.SpeedFactor;
	TerrainSampleCount = Result.ValidCount;
	bTerrainRingValid = Result.bValid;
}

void UWindListenerComponent::DrawTerrainRingDebug(float DebugDuration) const
{
	const UWorld* World = GetWorld();
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (!World || !Wind || !bTerrainRingValid)
	{
		return;
	}
	const FVector2D Wind2D(Wind->GetDirection().X, Wind->GetDirection().Y);
	const FVector2D Upwind = Wind2D.GetSafeNormal().IsNearlyZero() ? FVector2D(-1.f, 0.f) : -Wind2D.GetSafeNormal();
	const FVector CenterDraw = TerrainCenterPoint + FVector(0.0, 0.0, 50.0);

	for (int32 i = 0; i < TerrainRingCount; ++i)
	{
		const FVector P = TerrainRingPoints[i] + FVector(0.0, 0.0, 50.0);
		if (TerrainRingHits[i])
		{
			const float Dz_m = static_cast<float>((TerrainRingPoints[i].Z - TerrainCenterPoint.Z) / 100.0);
			// Green/cyan when ring point is below listener (crest), orange/red when above (hollow / lee ridge).
			const FColor Color = Dz_m > 1.f ? FColor(255, 130, 50)
				: (Dz_m < -1.f ? FColor(60, 230, 190) : FColor(160, 200, 160));
			const FVector2D Dir = FVector2D(TerrainRingPoints[i].X - TerrainCenterPoint.X,
				TerrainRingPoints[i].Y - TerrainCenterPoint.Y).GetSafeNormal();
			const float Align = FMath::Max(0.f, static_cast<float>(FVector2D::DotProduct(Dir, Upwind)));
			const float Thickness = 1.5f + 2.5f * Align * Align;
			DrawDebugLine(World, CenterDraw, P, Color, false, DebugDuration, 0, Thickness);
			DrawDebugSphere(World, P, 80.f, 6, Color, false, DebugDuration, 0, 2.f);
		}
		const int32 Next = (i + 1) % TerrainRingCount;
		if (TerrainRingHits[i] && TerrainRingHits[Next])
		{
			DrawDebugLine(World, P, TerrainRingPoints[Next] + FVector(0.0, 0.0, 50.0), FColor(120, 180, 220), false, DebugDuration, 0, 1.5f);
		}
	}
}

float UWindListenerComponent::FindObstacleHeight(const FVector& HitPoint, const FVector& Dir, double FloorZ, const FCollisionQueryParams& Params,
	float DebugDuration)
{
	using namespace WindListenerPrivate;
	// Straight down onto the obstacle, 1 cm past its face: the first surface from above is its top.
	const FVector Column = HitPoint + Dir * 1.f;
	const double StartZ = FMath::Max(FloorZ + MaxObstacleHeight_cm, HitPoint.Z + 10.0);
	const FVector Start(Column.X, Column.Y, StartZ);
	const FVector End(Column.X, Column.Y, FloorZ - 50.0);
	const float HitHeight_cm = static_cast<float>(HitPoint.Z - FloorZ);

	FHitResult Top;
	++ProbeTraceCount;
	float Height_cm = static_cast<float>(StartZ - FloorZ);
	if (GetWorld()->LineTraceSingleByChannel(Top, Start, End, GetDefault<UWindFieldSettings>()->ProbeTraceChannel, Params) && !Top.bStartPenetrating)
	{
		Height_cm = static_cast<float>(Top.ImpactPoint.Z - FloorZ);
	}
	// A top below the point the ray hit is not this obstacle's top: the trace started inside something taller than
	// it can measure. Count it as the tallest.
	if (Height_cm < HitHeight_cm - 5.f)
	{
		Height_cm = static_cast<float>(StartZ - FloorZ);
	}
	if (WindFieldCVars::Debug >= 2)
	{
		DrawDebugLine(GetWorld(), FVector(Column.X, Column.Y, FloorZ + Height_cm), FVector(Column.X, Column.Y, HitPoint.Z),
			FColor(255, 220, 60), false, DebugDuration, 0, 3.f);
	}
	return FMath::Max(Height_cm, 0.f) / 100.f;
}

void UWindListenerComponent::Probe(const FVector& Cam, const FRotator& Rot, float DebugDuration)
{
	using namespace WindListenerPrivate;
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (!Wind)
	{
		return;
	}
	const FWindProfileRow Profile = Wind->GetProfile();
	const int32 N = Profile.RayCount;
	if (N < 4 || N % 4 != 0)
	{
		static bool bWarned = false;
		if (!bWarned)
		{
			bWarned = true;
			UE_LOG(LogWindField, Warning, TEXT("WindListener: RayCount %d must be a multiple of 4 (>= 4): geometry probe off"), N);
		}
		Open.Reset();
		Exposure = 1.f;
		Balance = 0.f;
		return;
	}
	const ECollisionChannel TraceChannel = GetDefault<UWindFieldSettings>()->ProbeTraceChannel;
	const bool bHeightLee = HeightAwareLee != 0;

	// Underwater check: inside a water PhysicsVolume, silence wind exposure, openings and 3D gust layer.
	bUnderwater = false;
	if (UWorld* World = GetWorld())
	{
		for (auto VolIt = World->GetNonDefaultPhysicsVolumeIterator(); VolIt; ++VolIt)
		{
			const APhysicsVolume* Vol = VolIt->Get();
			if (Vol && Vol->bWaterVolume && Vol->EncompassesPoint(Cam))
			{
				bUnderwater = true;
				break;
			}
		}
	}
	if (bUnderwater)
	{
		Exposure = 0.f;
		OmniOpen = 0.f;
		UpwindOpen = 0.f;
		Sky = 0.f;
		Channel = 0.f;
		ChannelSpeedFactor = 1.f;
		Balance = 0.f;
		LocalSpeedFactor = Profile.LeeSpeedFactor * Profile.LeeSpeedFactor;
		ResetRoomState();
		PrevOpen.Reset();
		return;
	}

	FCollisionQueryParams Params(SCENE_QUERY_STAT(WindProbe), false);
	AddIgnoredActors(Params);
	ProbeTraceCount = 0;

	// Height above the ground first: the low rays and the obstacle heights count from the floor.
	double FloorZ = 0.0;
	double TerrainZ = 0.0;
	const bool bHasFloor = MeasureHeight(Cam, Params, Profile.ReferenceHeight_m, FloorZ, TerrainZ, DebugDuration);
	// Underground (terrain overhead): no boundary-layer speed-up from the depth below some far surface.
	HeightFactor = bSubterranean ? 1.f : HeightSpeedFactor(GroundHeight_m, Profile.RoughnessLength_m, Profile.ReferenceHeight_m,
		bHeightLee ? Profile.DisplacementHeight_m : 0.f);

	// 1 Hz terrain relief ring around the listener (crest speed-up, hollow / lee-slope shelter).
	if (!bTerrainMeasuredOnce || TerrainAccumulator >= TerrainProbeInterval_s)
	{
		SampleTerrainRing(Cam, TerrainZ, Params, Wind->GetDirection(), Profile);
		TerrainAccumulator = 0.f;
		bTerrainMeasuredOnce = true;
	}
	if (WindFieldCVars::Debug >= 2 && bTerrainRingValid)
	{
		DrawTerrainRingDebug(DebugDuration);
	}

	// Fixed world-space horizontal fan so turning the camera in place never jitters Exposure, Channel or RoomVolume.
	// Only Balance projects each world ray onto the camera's right vector.
	const FVector Upwind = -Wind->GetDirection();
	const float UpwindYaw = FMath::RadiansToDegrees(FMath::Atan2(Upwind.Y, Upwind.X));
	const float Span = FMath::Max(1.f, Profile.RayLength_cm - Profile.NearDist_cm);
	TArray<float, TInlineAllocator<32>> Weights;
	Weights.SetNumUninitialized(N);
	for (int32 i = 0; i < N; ++i)
	{
		const float WorldYaw = i * 360.f / N;
		const float Align = FMath::Max(0.f, FMath::Cos(FMath::DegreesToRadians(WorldYaw - UpwindYaw)));
		Weights[i] = Align * Align;
	}
	// The heaviest upwind rays (up to 3) measure the obstacle they meet: its height, distance and porosity.
	int32 LeeRays[MaxLeeRays] = { INDEX_NONE, INDEX_NONE, INDEX_NONE };
	if (bHeightLee)
	{
		for (int32 i = 0; i < N; ++i)
		{
			for (int32 k = 0; k < MaxLeeRays; ++k)
			{
				if (Weights[i] > 0.f && (LeeRays[k] == INDEX_NONE || Weights[i] > Weights[LeeRays[k]]))
				{
					for (int32 m = MaxLeeRays - 1; m > k; --m)
					{
						LeeRays[m] = LeeRays[m - 1];
					}
					LeeRays[k] = i;
					break;
				}
			}
		}
	}
	const float LeeReach_cm = FMath::Max(Profile.RayLength_cm, UpwindReach_cm);
	// Low rays see fences below the ears; only when standing on a floor (not flying high above it).
	const double CamAboveFloor = Cam.Z - FloorZ;
	const bool bLowRays = bHeightLee && bHasFloor && CamAboveFloor > 80.0 && CamAboveFloor < 400.0;
	UpwindObstacleHeight_m = 0.f;
	UpwindObstacleDistance_m = 0.f;
	UpwindObstaclePorosity = 0.f;
	float BestShelter = 0.f;

	Open.Reset(N);
	TArray<float, TInlineAllocator<32>> RayDist_m;
	RayDist_m.SetNumUninitialized(N);
	// Closed glass / thin doors: per-ray acoustic transmission and hit point (rooms turn them into muffled glass openings).
	TArray<float, TInlineAllocator<32>> RayGlass;
	RayGlass.SetNumZeroed(N);
	TArray<FVector, TInlineAllocator<32>> RayHitPoint;
	RayHitPoint.SetNumUninitialized(N);
	const FVector CamRight = FRotator(0.f, Rot.Yaw, 0.f).RotateVector(FVector::RightVector);
	float SumOpen = 0.f, SumSide = 0.f, SumAbsSin = 0.f, SumUp = 0.f, SumUpW = 0.f;
	for (int32 i = 0; i < N; ++i)
	{
		const float WorldYaw = i * 360.f / N;
		const FVector Dir = FRotator(0.f, WorldYaw, 0.f).Vector();
		const bool bLeeRay = LeeRays[0] == i || LeeRays[1] == i || LeeRays[2] == i;
		const FVector End = Cam + Dir * (bLeeRay ? LeeReach_cm : Profile.RayLength_cm);

		FHitResult Hit;
		++ProbeTraceCount;
		const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Cam, End, TraceChannel, Params);
		// Openness all around: by distance, blended open by obstacle porosity (chain-link / slatted fences let air through).
		const float HitPorosity = bHit ? ObstaclePorosity(Hit.GetComponent()) : 0.f;
		const float RawO = bHit ? FMath::Clamp((Hit.Distance - Profile.NearDist_cm) / Span, 0.f, 1.f) : 1.f;
		const float O = FMath::Lerp(RawO, 1.f, HitPorosity);
		const float RawDist_cm = bHit ? FMath::Min(Hit.Distance, Profile.RayLength_cm) : Profile.RayLength_cm;
		RayDist_m[i] = FMath::Lerp(RawDist_cm, Profile.RayLength_cm, HitPorosity) / 100.f;
		RayGlass[i] = (bHit && HitPorosity < 0.5f) ? ObstacleAcousticTransmission(Hit.GetComponent()) : 0.f;
		RayHitPoint[i] = bHit ? FVector(Hit.ImpactPoint) : End;
		// Openness toward the wind: by the lee of the obstacle on the upwind rays, by distance+porosity on the rest.
		float OUp = O;

		if (bLeeRay)
		{
			OUp = 1.f;
			FHitResult Obstacle = Hit;
			bool bObstacle = bHit;
			if (!bHit && bLowRays)
			{
				const FVector LowStart(Cam.X, Cam.Y, FloorZ + LowRayHeight_cm);
				FHitResult LowHit;
				++ProbeTraceCount;
				// A steep face is a fence; a surface facing up is the ground rising (a slope), not an obstacle.
				if (GetWorld()->LineTraceSingleByChannel(LowHit, LowStart, LowStart + Dir * Profile.RayLength_cm, TraceChannel, Params)
					&& LowHit.ImpactNormal.Z < 0.7f)
				{
					Obstacle = LowHit;
					bObstacle = true;
				}
				if (WindFieldCVars::Debug >= 2)
				{
					DrawDebugLine(GetWorld(), LowStart, bObstacle ? Obstacle.ImpactPoint : LowStart + Dir * Profile.RayLength_cm,
						FColor(255, 160, 40), false, DebugDuration, 0, 1.5f);
				}
			}
			if (bObstacle)
			{
				const float H = FindObstacleHeight(Obstacle.ImpactPoint, Dir, FloorZ, Params, DebugDuration);
				const float P = ObstaclePorosity(Obstacle.GetComponent());
				const float X = Obstacle.Distance / 100.f;
				// Toward the end of the long upwind ray the lee fades out, so walking away never jumps to open.
				const float Fade = FMath::Clamp((Obstacle.Distance - 0.8f * LeeReach_cm) / (0.2f * LeeReach_cm), 0.f, 1.f);
				// Only a face across the wind casts its lee toward the listener (its normal points downwind, at us).
				// A wall along the wind (a canyon side) shelters by enclosure only: there the openness stays by distance.
				const FVector2D Normal = FVector2D(Obstacle.ImpactNormal.X, Obstacle.ImpactNormal.Y).GetSafeNormal();
				const float Facing = FMath::Clamp(static_cast<float>(FVector2D::DotProduct(Normal, FVector2D(-Upwind.X, -Upwind.Y).GetSafeNormal())), 0.f, 1.f);
				OUp = FMath::Lerp(bHit ? O : 1.f, FMath::Max(LeeOpenness(X, H, P, Profile.LeeLengthFactor), Fade), Facing);
				const float Shelter = Weights[i] * (1.f - OUp);
				if (Shelter > BestShelter)
				{
					BestShelter = Shelter;
					UpwindObstacleHeight_m = H;
					UpwindObstacleDistance_m = X;
					UpwindObstaclePorosity = P;
				}
			}
		}

		Open.Add(O);
		const float S = static_cast<float>(FVector::DotProduct(Dir, CamRight));
		SumOpen += O;
		SumSide += O * S;
		SumAbsSin += FMath::Abs(S);
		SumUp += OUp * Weights[i];
		SumUpW += Weights[i];

		if (WindFieldCVars::Debug >= 2)
		{
			const float Shown = bLeeRay ? OUp : O;
			const FColor Color = FMath::Lerp(FLinearColor(1.f, 0.2f, 0.2f), FLinearColor(0.2f, 1.f, 0.2f), Shown).ToFColor(true);
			DrawDebugLine(GetWorld(), Cam - FVector(0.f, 0.f, 40.f), bHit ? Hit.ImpactPoint : End, Color, false, DebugDuration, 0, bLeeRay ? 3.f : 2.f);
		}
	}

	Balance = SumAbsSin > KINDA_SMALL_NUMBER ? FMath::Clamp(SumSide / (SumAbsSin * 0.5f), -1.f, 1.f) : 0.f;
	OmniOpen = SumOpen / N;
	UpwindOpen = SumUpW > KINDA_SMALL_NUMBER ? SumUp / SumUpW : OmniOpen;

	// Roof: a solid ceiling close overhead makes it a room; porous roofs (pergolas, mesh cages) let air through.
	// v2.1 sky cone: when the vertical ray is covered, 4 tilted rays (upwind, left, downwind, right) look past the edge
	// of a balcony canopy, porch roof or skylight, so a covered-but-open space no longer reads as a sealed room.
	Sky = 1.f;
	bool bHasCeiling = false;
	double CeilingZ = Cam.Z + 300.0;
	if (Profile.RoofHeight_cm > 0.f)
	{
		const float RoofSpan_cm = FMath::Max(Profile.RoofHeight_cm - 300.f, 1.f);
		FHitResult RoofHit;
		++ProbeTraceCount;
		const bool bRoofHit = GetWorld()->LineTraceSingleByChannel(RoofHit, Cam, Cam + FVector(0.f, 0.f, Profile.RoofHeight_cm), TraceChannel, Params);
		float CenterSky = 1.f;
		if (bRoofHit)
		{
			const float RoofPorosity = ObstaclePorosity(RoofHit.GetComponent());
			bHasCeiling = RoofPorosity < 0.7f;
			CeilingZ = RoofHit.ImpactPoint.Z;
			const float RawSky = FMath::Clamp((RoofHit.Distance - 300.f) / RoofSpan_cm, 0.f, 1.f);
			CenterSky = FMath::Lerp(RawSky, 1.f, RoofPorosity);
		}
		Sky = CenterSky;

		const float ConeDeg = FMath::Clamp(Profile.SkyConeAngle_deg, 0.f, 75.f);
		if (bRoofHit && CenterSky < 1.f && ConeDeg > 0.5f)
		{
			const float CosC = FMath::Cos(FMath::DegreesToRadians(ConeDeg));
			const float SinC = FMath::Sin(FMath::DegreesToRadians(ConeDeg));
			const float ConeLen_cm = Profile.RoofHeight_cm / FMath::Max(CosC, 0.25f);
			float Peripheral[4];
			for (int32 k = 0; k < 4; ++k)
			{
				// k = 0 upwind, 1 left, 2 downwind, 3 right (relative to the wind, so turning the camera never moves Sky).
				const FVector Horizontal = FRotator(0.f, UpwindYaw + k * 90.f, 0.f).Vector();
				const FVector ConeDir = Horizontal * SinC + FVector::UpVector * CosC;
				FHitResult ConeHit;
				++ProbeTraceCount;
				Peripheral[k] = 1.f;
				if (GetWorld()->LineTraceSingleByChannel(ConeHit, Cam, Cam + ConeDir * ConeLen_cm, TraceChannel, Params))
				{
					const float Rise_cm = ConeHit.Distance * CosC;
					Peripheral[k] = FMath::Lerp(FMath::Clamp((Rise_cm - 300.f) / RoofSpan_cm, 0.f, 1.f), 1.f,
						ObstaclePorosity(ConeHit.GetComponent()));
				}
				if (WindFieldCVars::Debug >= 2)
				{
					DrawDebugLine(GetWorld(), Cam, Cam + ConeDir * (ConeLen_cm * 0.25f),
						Peripheral[k] < 0.5f ? FColor(255, 110, 110) : FColor(110, 255, 160), false, DebugDuration, 0, 1.5f);
				}
			}
			Sky = ComputeSkyCone(CenterSky, Peripheral);
		}
		if (WindFieldCVars::Debug >= 2)
		{
			DrawDebugLine(GetWorld(), Cam, Cam + FVector(0.f, 0.f, Profile.RoofHeight_cm * 0.3f),
				Sky < 0.5f ? FColor(255, 80, 80) : FColor(80, 255, 80), false, DebugDuration, 0, 3.f);
		}
	}

	// Shelter: the side the wind comes from matters most; under a roof, what openness is left counts less.
	const float Ground = 0.4f * OmniOpen + 0.6f * UpwindOpen;
	Exposure = Ground * FMath::Lerp(FMath::Lerp(0.35f, 1.f, Ground), 1.f, Sky);
	// The flow itself: slower in the lee and indoors, scaled by height above terrain and terrain relief (Strouhal tones drop/rise with it).
	LocalSpeedFactor = FMath::Lerp(Profile.LeeSpeedFactor, 1.f, UpwindOpen) * FMath::Lerp(Profile.LeeSpeedFactor, 1.f, FMath::Max(Sky, Ground))
		* HeightFactor * TerrainSpeedFactor;

	// v2.1 directional Venturi: a narrow open-air passage aligned with the wind speeds the flow up; across the wind it does not.
	ComputeChannel();
	const FVector WindDirection = Wind->GetDirection();
	ChannelSpeedFactor = FMath::Lerp(1.f,
		ComputeChannelVenturiFactor(Channel, ChannelAxis2D, FVector2D(WindDirection.X, WindDirection.Y), Profile.ChannelVenturiMax),
		FMath::Clamp(Sky, 0.f, 1.f));
	LocalSpeedFactor *= ChannelSpeedFactor;

	ProbeRoom(Cam, Rot, FloorZ, bHasCeiling, CeilingZ, RayDist_m, RayGlass, RayHitPoint, Params, WindDirection, Profile, DebugDuration);
}

void UWindListenerComponent::ResetRoomState()
{
	bInRoom = false;
	Opening = 0.f;
	RoomResonance_Hz = 0.f;
	RoomVolume_m3 = 0.f;
	RoomHeight_m = 0.f;
	RoomTraceCount = 0;
	RoomOpenings.Reset();
	CachedRoomOpenings.Reset();
	bRoomRefinedOnce = false;
}

void UWindListenerComponent::RefineOpening(FWindRoomOpening& InOutOpening, const FVector& Cam, double FloorZ, double CeilingZ,
	float InRoomHeight_m, const FCollisionQueryParams& Params, const FWindProfileRow& Profile, float OpenDistThreshold_cm)
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const ECollisionChannel TraceChannel = GetDefault<UWindFieldSettings>()->ProbeTraceChannel;
	const float RayLen_cm = Profile.RayLength_cm;

	// Verify the seed direction itself is open so a central pillar/mullion between two open rays cannot create a phantom slit.
	auto IsDirectionOpen = [&](const FVector2D& Dir2D) -> bool
	{
		FHitResult CenterHit;
		++RoomTraceCount;
		const bool bHit = World->LineTraceSingleByChannel(CenterHit, Cam, Cam + FVector(Dir2D.X, Dir2D.Y, 0.f) * RayLen_cm, TraceChannel, Params);
		return !bHit || CenterHit.Distance > OpenDistThreshold_cm;
	};
	if (!IsDirectionOpen(InOutOpening.Direction))
	{
		bool bRecovered = false;
		if (InOutOpening.SeedRayIndex != INDEX_NONE && Open.Num() > 0)
		{
			const float SeedYaw = InOutOpening.SeedRayIndex * 360.f / Open.Num();
			const FVector SeedVec = FRotator(0.f, SeedYaw, 0.f).Vector();
			const FVector2D SeedDir(SeedVec.X, SeedVec.Y);
			if (IsDirectionOpen(SeedDir))
			{
				InOutOpening.Direction = SeedDir.GetSafeNormal();
				bRecovered = true;
			}
		}
		if (!bRecovered)
		{
			InOutOpening.bRefined = false;
			return;
		}
	}

	const float CenterYaw = FMath::RadiansToDegrees(FMath::Atan2(InOutOpening.Direction.Y, InOutOpening.Direction.X));

	struct FEdgeBracket
	{
		bool bFound = false;
		float AngleDeg = 0.f;
		FHitResult Hit;
	};

	auto FindEdgeBracket = [&](float Sign) -> FEdgeBracket
	{
		FEdgeBracket Edge;
		static const float BracketAngles[] = { 2.f, 8.f, 25.f, 45.f };
		float OpenAngle = 0.f;
		float ClosedAngle = 0.f;
		FHitResult ClosedHit;
		bool bBracketed = false;

		for (const float OffsetDeg : BracketAngles)
		{
			const FVector TestDir = FRotator(0.f, CenterYaw + Sign * OffsetDeg, 0.f).Vector();
			FHitResult Hit;
			++RoomTraceCount;
			const bool bHit = World->LineTraceSingleByChannel(Hit, Cam, Cam + TestDir * RayLen_cm, TraceChannel, Params);
			if (bHit && Hit.Distance <= OpenDistThreshold_cm)
			{
				ClosedAngle = OffsetDeg;
				ClosedHit = Hit;
				bBracketed = true;
				break;
			}
			OpenAngle = OffsetDeg;
		}
		if (!bBracketed)
		{
			return Edge;
		}

		// Narrow slits (edge within 3 deg) get 8 steps: 2 deg / 256 ~ 0.008 deg (~0.7 mm at 5 m) at 1 Hz.
		const int32 Steps = (ClosedAngle <= 3.f) ? 8 : 5;
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			const float Mid = 0.5f * (OpenAngle + ClosedAngle);
			const FVector TestDir = FRotator(0.f, CenterYaw + Sign * Mid, 0.f).Vector();
			FHitResult Hit;
			++RoomTraceCount;
			const bool bHit = World->LineTraceSingleByChannel(Hit, Cam, Cam + TestDir * RayLen_cm, TraceChannel, Params);
			if (bHit && Hit.Distance <= OpenDistThreshold_cm)
			{
				ClosedAngle = Mid;
				ClosedHit = Hit;
			}
			else
			{
				OpenAngle = Mid;
			}
		}

		Edge.bFound = true;
		Edge.AngleDeg = ClosedAngle;
		Edge.Hit = ClosedHit;
		return Edge;
	};

	const FEdgeBracket LeftEdge = FindEdgeBracket(-1.f);
	const FEdgeBracket RightEdge = FindEdgeBracket(1.f);

	FVector MidPoint = Cam + FVector(InOutOpening.Direction.X, InOutOpening.Direction.Y, 0.f) * (0.5f * RayLen_cm);
	float Width_cm = 120.f;
	float Distance_cm = 250.f;

	if (LeftEdge.bFound && RightEdge.bFound)
	{
		const FVector LPt = LeftEdge.Hit.ImpactPoint;
		const FVector RPt = RightEdge.Hit.ImpactPoint;
		if (FMath::Abs(LeftEdge.Hit.Distance - RightEdge.Hit.Distance) < 150.f)
		{
			MidPoint = 0.5 * (LPt + RPt);
			const FVector2D MidDir2D = FVector2D(MidPoint.X - Cam.X, MidPoint.Y - Cam.Y).GetSafeNormal();
			// Measure width strictly perpendicular to the view ray so recessed door leaves or jamb depth do not inflate slit width.
			const FVector2D Perp2D = MidDir2D.IsNearlyZero() ? FVector2D::UnitY() : FVector2D(-MidDir2D.Y, MidDir2D.X);
			Width_cm = FMath::Abs(static_cast<float>(FVector2D::DotProduct(FVector2D(RPt.X - LPt.X, RPt.Y - LPt.Y), Perp2D)));
			Distance_cm = static_cast<float>(FVector::Dist2D(Cam, MidPoint));
		}
		else
		{
			Distance_cm = FMath::Min(LeftEdge.Hit.Distance, RightEdge.Hit.Distance);
			const float HalfSumRad = FMath::DegreesToRadians(0.5f * (LeftEdge.AngleDeg + RightEdge.AngleDeg));
			const float MidYaw = CenterYaw + 0.5f * (RightEdge.AngleDeg - LeftEdge.AngleDeg);
			const FVector MidDir = FRotator(0.f, MidYaw, 0.f).Vector();
			MidPoint = Cam + MidDir * Distance_cm;
			Width_cm = 2.f * Distance_cm * FMath::Sin(FMath::Clamp(HalfSumRad, 0.001f, PI * 0.45f));
		}
	}
	else if (LeftEdge.bFound || RightEdge.bFound)
	{
		const FEdgeBracket& Found = LeftEdge.bFound ? LeftEdge : RightEdge;
		Distance_cm = Found.Hit.Distance;
		Width_cm = 2.f * Distance_cm * FMath::Sin(FMath::DegreesToRadians(FMath::Clamp(Found.AngleDeg, 1.f, 45.f)));
		MidPoint = Cam + FVector(InOutOpening.Direction.X, InOutOpening.Direction.Y, 0.f) * Distance_cm;
	}

	const FVector2D UpdatedDir = FVector2D(MidPoint.X - Cam.X, MidPoint.Y - Cam.Y).GetSafeNormal();
	if (!UpdatedDir.IsNearlyZero())
	{
		InOutOpening.Direction = UpdatedDir;
	}
	InOutOpening.Distance_m = FMath::Max(Distance_cm / 100.f, 0.2f);
	InOutOpening.Width_m = FMath::Clamp(Width_cm / 100.f, 0.005f, 12.f);

	// Opening height: vertical traces up and down just inside the opening plane.
	const FVector Dir3D(InOutOpening.Direction.X, InOutOpening.Direction.Y, 0.f);
	const FVector HeightProbe(MidPoint.X + Dir3D.X * 5.f, MidPoint.Y + Dir3D.Y * 5.f, Cam.Z);
	double TopZ = CeilingZ;
	double BottomZ = FloorZ;
	{
		FHitResult TopHit;
		++RoomTraceCount;
		if (World->LineTraceSingleByChannel(TopHit, HeightProbe, HeightProbe + FVector(0.f, 0.f, 500.f), TraceChannel, Params)
			&& !TopHit.bStartPenetrating)
		{
			TopZ = FMath::Min(static_cast<double>(TopHit.ImpactPoint.Z), CeilingZ);
		}
		FHitResult BotHit;
		++RoomTraceCount;
		if (World->LineTraceSingleByChannel(BotHit, HeightProbe, HeightProbe - FVector(0.f, 0.f, 500.f), TraceChannel, Params)
			&& !BotHit.bStartPenetrating)
		{
			BottomZ = FMath::Max(static_cast<double>(BotHit.ImpactPoint.Z), FloorZ);
		}
	}
	const float MeasuredHeight_m = static_cast<float>(FMath::Max(TopZ - BottomZ, 20.0) / 100.0);
	InOutOpening.Height_m = FMath::Clamp(MeasuredHeight_m, 0.2f, FMath::Max(InRoomHeight_m, 3.f));
	InOutOpening.WorldCenter = FVector(MidPoint.X, MidPoint.Y, 0.5 * (TopZ + BottomZ));

	// Wall thickness: trace both the interior wall face from Cam and the exterior face from outside just past the edge.
	float MeasuredThickness_m = 0.3f;
	auto TryThicknessAtEdge = [&](const FEdgeBracket& Edge, float Sign) -> bool
	{
		if (!Edge.bFound)
		{
			return false;
		}
		const FVector Perp(-Dir3D.Y * Sign, Dir3D.X * Sign, 0.f);
		const FVector EdgePos(Edge.Hit.ImpactPoint.X, Edge.Hit.ImpactPoint.Y, Cam.Z);
		const FVector WallSample = EdgePos + Perp * 12.f;

		FVector InnerFace = EdgePos;
		FHitResult InnerHit;
		++RoomTraceCount;
		const FVector InnerDir = (WallSample - FVector(Cam.X, Cam.Y, Cam.Z)).GetSafeNormal();
		if (!InnerDir.IsNearlyZero()
			&& World->LineTraceSingleByChannel(InnerHit, Cam, WallSample + InnerDir * 60.f, TraceChannel, Params)
			&& !InnerHit.bStartPenetrating)
		{
			InnerFace = InnerHit.ImpactPoint;
		}

		const FVector OutsideStart = WallSample + Dir3D * 250.f;
		const FVector InsideEnd = WallSample - Dir3D * 5.f;
		FHitResult OuterHit;
		++RoomTraceCount;
		if (World->LineTraceSingleByChannel(OuterHit, OutsideStart, InsideEnd, TraceChannel, Params) && !OuterHit.bStartPenetrating)
		{
			const float Thick_cm = static_cast<float>(FVector::DotProduct(OuterHit.ImpactPoint - InnerFace, Dir3D));
			if (Thick_cm > 2.f && Thick_cm < 200.f)
			{
				MeasuredThickness_m = Thick_cm / 100.f;
				return true;
			}
		}
		return false;
	};
	if (!TryThicknessAtEdge(LeftEdge, -1.f))
	{
		TryThicknessAtEdge(RightEdge, 1.f);
	}
	InOutOpening.WallThickness_m = FMath::Clamp(MeasuredThickness_m, 0.04f, 2.f);

	// Exterior verification: 2 m past the outer face of the opening, trace straight up.
	// If a solid ceiling (< 4 m overhead) sits at 2 m, distinguish a porch/overhang from an interior hallway by checking
	// 6 m further out: if the path forward is clear and open to the sky at 6 m, it is an exterior overhang, not a hallway.
	const FVector ExteriorProbe = InOutOpening.WorldCenter + Dir3D * (InOutOpening.WallThickness_m * 100.f + 200.f);
	FHitResult ExteriorSkyHit;
	++RoomTraceCount;
	const bool bExteriorHit = World->LineTraceSingleByChannel(ExteriorSkyHit, ExteriorProbe, ExteriorProbe + FVector(0.f, 0.f, 400.f), TraceChannel, Params);
	if (bExteriorHit && (ExteriorSkyHit.bStartPenetrating || WindListenerPrivate::ObstaclePorosity(ExteriorSkyHit.GetComponent()) < 0.7f))
	{
		const FVector FarProbe = ExteriorProbe + Dir3D * 600.f;
		FHitResult ForwardHit;
		++RoomTraceCount;
		const bool bBlockedAhead = World->LineTraceSingleByChannel(ForwardHit, ExteriorProbe, FarProbe, TraceChannel, Params)
			&& (ForwardHit.bStartPenetrating || WindListenerPrivate::ObstaclePorosity(ForwardHit.GetComponent()) < 0.7f);
		bool bStillRoofed = true;
		if (!bBlockedAhead)
		{
			FHitResult FarSkyHit;
			++RoomTraceCount;
			bStillRoofed = World->LineTraceSingleByChannel(FarSkyHit, FarProbe, FarProbe + FVector(0.f, 0.f, 400.f), TraceChannel, Params)
				&& (FarSkyHit.bStartPenetrating || WindListenerPrivate::ObstaclePorosity(FarSkyHit.GetComponent()) < 0.7f);
		}
		if (bStillRoofed)
		{
			// v2.1 1-bounce coupled room: the doorway leads into another room, not outside. From 2 m past it, look ahead and
			// to both sides (15 m); if any ray leaves through a window (its end is open to the sky), this doorway carries that
			// room's wind into ours at SecondaryOpeningScale, panned at the door. Truly blind hallways stay closed.
			const float SecondaryScale = FMath::Clamp(Profile.SecondaryOpeningScale, 0.f, 1.f);
			if (SecondaryScale > 0.f)
			{
				const FVector Side(-Dir3D.Y, Dir3D.X, 0.f);
				const FVector CoupledDirs[3] = { Dir3D, Side, -Side };
				for (const FVector& CoupledDir : CoupledDirs)
				{
					FHitResult CoupledHit;
					++RoomTraceCount;
					const bool bCoupledHit = World->LineTraceSingleByChannel(CoupledHit, ExteriorProbe,
						ExteriorProbe + CoupledDir * WindListenerPrivate::CoupledRoomReach_cm, TraceChannel, Params);
					if (bCoupledHit && CoupledHit.bStartPenetrating)
					{
						continue;
					}
					const float Reach_cm = bCoupledHit ? CoupledHit.Distance : WindListenerPrivate::CoupledRoomReach_cm;
					if (Reach_cm < 150.f)
					{
						continue;
					}
					const FVector EndPoint = ExteriorProbe + CoupledDir * (Reach_cm - 60.f);
					FHitResult EndSkyHit;
					++RoomTraceCount;
					const bool bEndRoofed = World->LineTraceSingleByChannel(EndSkyHit, EndPoint, EndPoint + FVector(0.f, 0.f, 400.f), TraceChannel, Params)
						&& (EndSkyHit.bStartPenetrating || WindListenerPrivate::ObstaclePorosity(EndSkyHit.GetComponent()) < 0.7f);
					if (!bEndRoofed)
					{
						InOutOpening.bIsSecondary = true;
						InOutOpening.TransmissionScale = SecondaryScale;
						InOutOpening.bRefined = true;
						return;
					}
				}
			}
			InOutOpening.bRefined = false;
			return;
		}
	}

	InOutOpening.bIsSecondary = false;
	InOutOpening.TransmissionScale = 1.f;
	InOutOpening.bRefined = true;
}

void UWindListenerComponent::ProbeRoom(const FVector& Cam, const FRotator& Rot, double FloorZ, bool bHasCeiling, double CeilingZ,
	TArrayView<const float> RayDistances_m, TArrayView<const float> RayGlassTrans, TArrayView<const FVector> RayHitPoints,
	const FCollisionQueryParams& Params, const FVector& WindDir,
	const FWindProfileRow& Profile, float DebugDuration)
{
	using namespace WindListenerPrivate;
	RoomTraceCount = 0;
	if (RoomsEnabled == 0 || !IsInRoomWithHysteresis(bInRoom, Sky, OmniOpen, Profile.RoomSkyThreshold, Profile.RoomOpenThreshold))
	{
		ResetRoomState();
		return;
	}

	const UWorld* World = GetWorld();
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	const int32 N = Open.Num();
	if (!World || !Wind || N < 4 || RayDistances_m.Num() != N)
	{
		ResetRoomState();
		return;
	}

	bInRoom = true;
	RoomHeight_m = bHasCeiling ? FMath::Clamp(static_cast<float>((CeilingZ - FloorZ) / 100.0), 1.8f, 15.f) : 3.f;
	const double EffectiveCeilingZ = bHasCeiling ? CeilingZ : (FloorZ + static_cast<double>(RoomHeight_m) * 100.0);
	const float Span = FMath::Max(1.f, Profile.RayLength_cm - Profile.NearDist_cm);
	const float OpenDistThreshold_cm = Profile.NearDist_cm + Profile.OpeningRayThreshold * Span;
	const ECollisionChannel TraceChannel = GetDefault<UWindFieldSettings>()->ProbeTraceChannel;

	auto RayDir2D = [&](int32 Idx) -> FVector2D
	{
		const FVector V = FRotator(0.f, Idx * 360.f / N, 0.f).Vector();
		return FVector2D(V.X, V.Y).GetSafeNormal();
	};

	// 1. Group contiguous open horizontal rays (O > OpeningRayThreshold) into opening candidates, handling wrap-around.
	TArray<FWindRoomOpening, TInlineAllocator<MaxRoomOpenings>> Detected;
	int32 FirstClosed = INDEX_NONE;
	for (int32 i = 0; i < N; ++i)
	{
		if (Open[i] <= Profile.OpeningRayThreshold)
		{
			FirstClosed = i;
			break;
		}
	}
	if (FirstClosed != INDEX_NONE)
	{
		int32 Step = 0;
		while (Step < N && Detected.Num() < MaxRoomOpenings)
		{
			const int32 Idx = (FirstClosed + Step) % N;
			if (Open[Idx] <= Profile.OpeningRayThreshold)
			{
				++Step;
				continue;
			}
			FVector2D DirSum = FVector2D::ZeroVector;
			float MaxOpen = 0.f;
			int32 BestRay = Idx;
			while (Step < N)
			{
				const int32 Cur = (FirstClosed + Step) % N;
				if (Open[Cur] <= Profile.OpeningRayThreshold)
				{
					break;
				}
				DirSum += RayDir2D(Cur) * Open[Cur];
				if (Open[Cur] > MaxOpen)
				{
					MaxOpen = Open[Cur];
					BestRay = Cur;
				}
				++Step;
			}
			FWindRoomOpening Op;
			Op.Direction = DirSum.IsNearlyZero() ? RayDir2D(BestRay) : DirSum.GetSafeNormal();
			Op.Openness = MaxOpen;
			Op.SeedRayIndex = BestRay;
			Detected.Add(Op);
		}
	}

	// 2. Keep tracking previously refined openings (e.g. a narrow slit or high window) when walking indoors.
	const float CoverCos = FMath::Cos(FMath::DegreesToRadians(25.f));
	for (const FWindRoomOpening& Cached : CachedRoomOpenings)
	{
		if (!Cached.bRefined || Cached.bIsGlass)
		{
			continue; // rejected interior hallway cached only to preserve the 1 Hz refinement budget; glass is probed every tick for free
		}
		if (Detected.Num() >= MaxRoomOpenings)
		{
			break;
		}
		const FVector2D ToCached = FVector2D(Cached.WorldCenter.X - Cam.X, Cached.WorldCenter.Y - Cam.Y).GetSafeNormal();
		const FVector2D CheckDir = ToCached.IsNearlyZero() ? Cached.Direction : ToCached;
		const bool bAlreadyCovered = Detected.ContainsByPredicate([&](const FWindRoomOpening& D)
		{
			return FVector2D::DotProduct(D.Direction, CheckDir) > CoverCos;
		});
		if (bAlreadyCovered)
		{
			continue;
		}
		const bool bHighWindow = (Cached.WorldCenter.Z > Cam.Z + 80.0);
		FHitResult VerifyHit;
		++RoomTraceCount;
		if (bHighWindow)
		{
			const FVector Dir3D = (Cached.WorldCenter - Cam).GetSafeNormal();
			if (!Dir3D.IsNearlyZero())
			{
				const bool bHit = World->LineTraceSingleByChannel(VerifyHit, Cam, Cam + Dir3D * HighWindowReach_cm, TraceChannel, Params);
				const float Reach_cm = bHit ? VerifyHit.Distance : HighWindowReach_cm;
				if (Reach_cm > OpenDistThreshold_cm)
				{
					FWindRoomOpening Op = Cached;
					Op.Direction = CheckDir;
					Op.Distance_m = static_cast<float>(FVector2D::Distance(FVector2D(Cam.X, Cam.Y), FVector2D(Cached.WorldCenter.X, Cached.WorldCenter.Y)) / 100.0);
					Detected.Add(Op);
				}
			}
			continue;
		}
		const FVector End = Cam + FVector(CheckDir.X, CheckDir.Y, 0.f) * Profile.RayLength_cm;
		const bool bHit = World->LineTraceSingleByChannel(VerifyHit, Cam, End, TraceChannel, Params);
		const float O = bHit ? FMath::Clamp((VerifyHit.Distance - Profile.NearDist_cm) / Span, 0.f, 1.f) : 1.f;
		if (O > Profile.OpeningRayThreshold)
		{
			FWindRoomOpening Op;
			Op.Direction = CheckDir;
			Op.Openness = O;
			Detected.Add(Op);
		}
	}

	const bool bRefineDue = !bRoomRefinedOnce
		|| RoomRefineAccumulator >= RoomRefineInterval_s
		|| FVector::DistSquared(Cam, LastRoomRefineLocation) > FMath::Square(500.f);

	// 3. If no openings were seen by the rotated 8-ray fan, check world-cardinal directions at 1 Hz so axis-aligned slits still register.
	if (Detected.IsEmpty() && bRefineDue)
	{
		static const FVector2D Cardinals[4] = { { 1.f, 0.f }, { -1.f, 0.f }, { 0.f, 1.f }, { 0.f, -1.f } };
		const float SkipCos = FMath::Cos(FMath::DegreesToRadians(5.f));
		for (const FVector2D& Card : Cardinals)
		{
			if (Detected.Num() >= MaxRoomOpenings)
			{
				break;
			}
			bool bNearProbeRay = false;
			for (int32 i = 0; i < N; ++i)
			{
				if (FVector2D::DotProduct(RayDir2D(i), Card) > SkipCos)
				{
					bNearProbeRay = true;
					break;
				}
			}
			if (bNearProbeRay)
			{
				continue;
			}
			FHitResult CardHit;
			++RoomTraceCount;
			const bool bHit = World->LineTraceSingleByChannel(CardHit, Cam, Cam + FVector(Card.X, Card.Y, 0.f) * Profile.RayLength_cm, TraceChannel, Params);
			const float O = bHit ? FMath::Clamp((CardHit.Distance - Profile.NearDist_cm) / Span, 0.f, 1.f) : 1.f;
			if (O > Profile.OpeningRayThreshold)
			{
				FWindRoomOpening Op;
				Op.Direction = Card;
				Op.Openness = O;
				Detected.Add(Op);
			}
		}
	}

	// Detect dynamic doors / destructible walls: a sudden > 0.35 jump on any ray forces immediate room refinement.
	bool bDynamicOpeningChange = false;
	if (PrevOpen.Num() == N)
	{
		for (int32 i = 0; i < N; ++i)
		{
			if (FMath::Abs(Open[i] - PrevOpen[i]) > 0.35f)
			{
				bDynamicOpeningChange = true;
				break;
			}
		}
	}
	PrevOpen.Reset(N);
	for (int32 i = 0; i < N; ++i)
	{
		PrevOpen.Add(Open[i]);
	}

	// 4. Refine opening dimensions (width via bracket+bisect, height, wall thickness) only at 1 Hz or when openings change.
	// Use 30 deg tolerance (exceeding the 22.5 deg half-step of an 8-ray fan) against reprojected WorldCenter so walking
	// or standing off-axis indoors does not bypass the 1 Hz refinement budget.
	bool bNeedRefine = bRefineDue || bDynamicOpeningChange || (Detected.Num() != CachedRoomOpenings.Num());
	if (!bNeedRefine && Detected.Num() > 0)
	{
		const float MatchCos = FMath::Cos(FMath::DegreesToRadians(30.f));
		for (const FWindRoomOpening& Op : Detected)
		{
			const bool bMatched = CachedRoomOpenings.ContainsByPredicate([&](const FWindRoomOpening& C)
			{
				const FVector2D Reproj = FVector2D(C.WorldCenter.X - Cam.X, C.WorldCenter.Y - Cam.Y).GetSafeNormal();
				const FVector2D RefDir = (C.bRefined && !Reproj.IsNearlyZero()) ? Reproj : C.Direction;
				return FVector2D::DotProduct(RefDir, Op.Direction) >= MatchCos;
			});
			if (!bMatched)
			{
				bNeedRefine = true;
				break;
			}
		}
	}

	if (bNeedRefine)
	{
		for (FWindRoomOpening& Op : Detected)
		{
			if (!Op.bRefined)
			{
				RefineOpening(Op, Cam, FloorZ, EffectiveCeilingZ, RoomHeight_m, Params, Profile, OpenDistThreshold_cm);
			}
		}
		// Cache BEFORE stripping rejected candidates (e.g. interior hallways) so the 1 Hz refinement budget is honoured.
		CachedRoomOpenings = Detected;
		Detected.RemoveAll([](const FWindRoomOpening& Op) { return !Op.bRefined; });

		// 4b. v2.1 high windows (clerestory / transom / basement hoppers above horizontal fan): 1 Hz only when no horizontal openings found.
		if (Detected.IsEmpty())
		{
			const float PitchRad = FMath::DegreesToRadians(HighWindowPitch_deg);
			const float CosP = FMath::Cos(PitchRad);
			const float SinP = FMath::Sin(PitchRad);
			static const FVector2D HighDirs[4] = { { 1.f, 0.f }, { -1.f, 0.f }, { 0.f, 1.f }, { 0.f, -1.f } };
			for (const FVector2D& HDir : HighDirs)
			{
				if (Detected.Num() >= MaxRoomOpenings)
				{
					break;
				}
				const FVector Dir3D(HDir.X * CosP, HDir.Y * CosP, SinP);
				FHitResult HighHit;
				++RoomTraceCount;
				const bool bHit = World->LineTraceSingleByChannel(HighHit, Cam, Cam + Dir3D * HighWindowReach_cm, TraceChannel, Params);
				if (bHit && HighHit.bStartPenetrating)
				{
					continue;
				}
				const float Reach_cm = bHit ? HighHit.Distance : HighWindowReach_cm;
				if (Reach_cm <= OpenDistThreshold_cm)
				{
					continue;
				}
				const FVector EndPt = Cam + Dir3D * (Reach_cm - 60.f);
				FHitResult HighSkyHit;
				++RoomTraceCount;
				const bool bHighRoofed = World->LineTraceSingleByChannel(HighSkyHit, EndPt, EndPt + FVector(0.f, 0.f, 400.f), TraceChannel, Params)
					&& (HighSkyHit.bStartPenetrating || ObstaclePorosity(HighSkyHit.GetComponent()) < 0.7f);
				if (!bHighRoofed)
				{
					FWindRoomOpening HighOp;
					HighOp.Direction = HDir;
					HighOp.Openness = FMath::Clamp((Reach_cm - Profile.NearDist_cm) / Span, 0.5f, 1.f);
					HighOp.Width_m = 1.2f;
					HighOp.Height_m = 0.8f;
					HighOp.WallThickness_m = 0.3f;
					HighOp.Distance_m = FMath::Clamp((Reach_cm * 0.5f) / 100.f, 1.f, 6.f);
					HighOp.WorldCenter = Cam + Dir3D * (HighOp.Distance_m * 100.f);
					HighOp.TransmissionScale = HighWindowScale;
					HighOp.bRefined = true;
					Detected.Add(HighOp);
					CachedRoomOpenings.Add(HighOp);
				}
			}
		}

		bRoomRefinedOnce = true;
		RoomRefineAccumulator = 0.f;
		LastRoomRefineLocation = Cam;
	}
	else
	{
		for (FWindRoomOpening& Op : Detected)
		{
			const FWindRoomOpening* BestCache = nullptr;
			float BestDot = -2.f;
			for (const FWindRoomOpening& C : CachedRoomOpenings)
			{
				const FVector2D Reproj = FVector2D(C.WorldCenter.X - Cam.X, C.WorldCenter.Y - Cam.Y).GetSafeNormal();
				const FVector2D RefDir = (C.bRefined && !Reproj.IsNearlyZero()) ? Reproj : C.Direction;
				const float Dot = static_cast<float>(FVector2D::DotProduct(RefDir, Op.Direction));
				if (Dot > BestDot)
				{
					BestDot = Dot;
					BestCache = &C;
				}
			}
			if (BestCache && BestCache->bRefined)
			{
				const FVector2D ReprojDir = FVector2D(BestCache->WorldCenter.X - Cam.X, BestCache->WorldCenter.Y - Cam.Y).GetSafeNormal();
				Op.Direction = !ReprojDir.IsNearlyZero() ? ReprojDir : BestCache->Direction;
				Op.WorldCenter = BestCache->WorldCenter;
				Op.Width_m = BestCache->Width_m;
				Op.Height_m = BestCache->Height_m;
				Op.WallThickness_m = BestCache->WallThickness_m;
				Op.Distance_m = static_cast<float>(FVector2D::Distance(FVector2D(Cam.X, Cam.Y), FVector2D(BestCache->WorldCenter.X, BestCache->WorldCenter.Y)) / 100.0);
				Op.bIsSecondary = BestCache->bIsSecondary;
				Op.bIsGlass = BestCache->bIsGlass;
				Op.TransmissionScale = BestCache->TransmissionScale;
				Op.bRefined = true;
			}
		}
		Detected.RemoveAll([](const FWindRoomOpening& Op) { return !Op.bRefined; });
	}

	// 4c. v2.1 closed glass / thin doors (AcousticTransmission > 0 on closed horizontal hits, 0 extra traces).
	if (RayGlassTrans.Num() == N && RayHitPoints.Num() == N && Detected.Num() < MaxRoomOpenings)
	{
		int32 FirstNonGlass = INDEX_NONE;
		for (int32 i = 0; i < N; ++i)
		{
			if (RayGlassTrans[i] <= KINDA_SMALL_NUMBER || Open[i] > Profile.OpeningRayThreshold)
			{
				FirstNonGlass = i;
				break;
			}
		}
		const int32 StartIdx = (FirstNonGlass != INDEX_NONE) ? FirstNonGlass : 0;
		int32 Step = 0;
		while (Step < N && Detected.Num() < MaxRoomOpenings)
		{
			const int32 Idx = (StartIdx + Step) % N;
			if (RayGlassTrans[Idx] <= KINDA_SMALL_NUMBER || Open[Idx] > Profile.OpeningRayThreshold)
			{
				++Step;
				continue;
			}
			FVector2D DirSum = FVector2D::ZeroVector;
			float MaxTrans = 0.f;
			int32 BestRay = Idx;
			while (Step < N)
			{
				const int32 Cur = (StartIdx + Step) % N;
				if (RayGlassTrans[Cur] <= KINDA_SMALL_NUMBER || Open[Cur] > Profile.OpeningRayThreshold)
				{
					break;
				}
				DirSum += RayDir2D(Cur) * RayGlassTrans[Cur];
				if (RayGlassTrans[Cur] > MaxTrans)
				{
					MaxTrans = RayGlassTrans[Cur];
					BestRay = Cur;
				}
				++Step;
			}
			FWindRoomOpening GlassOp;
			GlassOp.Direction = DirSum.IsNearlyZero() ? RayDir2D(BestRay) : DirSum.GetSafeNormal();
			GlassOp.Openness = 1.f;
			GlassOp.Width_m = 1.5f;
			GlassOp.Height_m = 1.5f;
			GlassOp.WallThickness_m = 0.05f;
			GlassOp.WorldCenter = RayHitPoints[BestRay];
			GlassOp.Distance_m = FMath::Max(RayDistances_m[BestRay], 0.2f);
			GlassOp.bIsGlass = true;
			GlassOp.bIsSecondary = false;
			GlassOp.TransmissionScale = ComputeGlassOpeningContribution(MaxTrans, 1.f);
			GlassOp.bRefined = true;
			Detected.Add(GlassOp);
		}
	}

	// 5. Estimate enclosed room volume: replace open-ray escape distances with the opening wall plane distance.
	TArray<float, TInlineAllocator<32>> ClosedRayDist_m;
	ClosedRayDist_m.SetNumUninitialized(N);
	float ClosedSum_m = 0.f;
	int32 ClosedCount = 0;
	for (int32 i = 0; i < N; ++i)
	{
		if (Open[i] <= Profile.OpeningRayThreshold)
		{
			ClosedSum_m += RayDistances_m[i];
			++ClosedCount;
		}
	}
	const float FallbackWallDist_m = ClosedCount > 0 ? (ClosedSum_m / ClosedCount) : 2.5f;
	const float OpenMatchCos = FMath::Cos(FMath::DegreesToRadians(35.f));
	for (int32 i = 0; i < N; ++i)
	{
		if (Open[i] <= Profile.OpeningRayThreshold)
		{
			ClosedRayDist_m[i] = RayDistances_m[i];
			continue;
		}
		float PlaneDist_m = FallbackWallDist_m;
		const FVector2D RDir = RayDir2D(i);
		float BestDot = OpenMatchCos;
		for (const FWindRoomOpening& Op : Detected)
		{
			const float Dot = static_cast<float>(FVector2D::DotProduct(RDir, Op.Direction));
			if (Dot > BestDot && Op.Distance_m > 0.2f)
			{
				BestDot = Dot;
				PlaneDist_m = Op.Distance_m;
			}
		}
		ClosedRayDist_m[i] = PlaneDist_m;
	}
	RoomVolume_m3 = EstimateRoomVolume_m3(ClosedRayDist_m, RoomHeight_m);

	// 6. Compute wind weights, slit whistle frequencies, Wind.Opening, and Helmholtz resonance.
	const FVector2D WindDir2D(WindDir.X, WindDir.Y);
	const float OutsideSpeed_ms = Wind->GetSpeed() * HeightFactor * TerrainSpeedFactor;
	for (FWindRoomOpening& Op : Detected)
	{
		Op.WindWeight = OpeningWindWeight(Op.Direction, WindDir2D, Profile.DownwindOpeningShare);
		Op.bIsSlit = Op.bRefined && !Op.bIsGlass && !Op.bIsSecondary && Op.Width_m > 0.002f && Op.Width_m < Profile.SlitMaxWidth_m;
		Op.SlitFreq_Hz = Op.bIsSlit
			? SlitWhistleFrequency_Hz(OutsideSpeed_ms * FMath::Sqrt(FMath::Max(Op.WindWeight, 0.05f)), Op.Width_m)
			: 0.f;
	}

	RoomOpenings = MoveTemp(Detected);
	Opening = ComputeRoomOpening(bInRoom, RoomOpenings, WindDir2D, Profile.DownwindOpeningShare, Profile.RoomOpeningGain);
	RoomResonance_Hz = ComputeRoomResonance_Hz(bInRoom, RoomOpenings, RoomVolume_m3);

	if (WindFieldCVars::Debug >= 2)
	{
		DrawRoomDebug(Cam, DebugDuration);
	}
}

void UWindListenerComponent::DrawRoomDebug(const FVector& Cam, float DebugDuration) const
{
	const UWorld* World = GetWorld();
	if (!World || !bInRoom)
	{
		return;
	}
	for (const FWindRoomOpening& Op : RoomOpenings)
	{
		const FColor Color = Op.bIsGlass
			? FColor(140, 220, 255)
			: (Op.bIsSecondary
				? FColor(200, 130, 255)
				: (Op.bIsSlit
					? FColor(255, 220, 60)
					: (Op.WindWeight > 0.6f ? FColor(80, 230, 255) : FColor(255, 160, 60))));
		const FVector Dir3D(Op.Direction.X, Op.Direction.Y, 0.f);
		const FVector Right(-Dir3D.Y, Dir3D.X, 0.f);
		const float HalfW = FMath::Max(Op.Width_m * 50.f, 2.5f);
		const float HalfH = FMath::Max(Op.Height_m * 50.f, 15.f);
		const FVector C = Op.WorldCenter;

		const FVector TL = C - Right * HalfW + FVector(0.f, 0.f, HalfH);
		const FVector TR = C + Right * HalfW + FVector(0.f, 0.f, HalfH);
		const FVector BL = C - Right * HalfW - FVector(0.f, 0.f, HalfH);
		const FVector BR = C + Right * HalfW - FVector(0.f, 0.f, HalfH);

		DrawDebugLine(World, Cam - FVector(0.f, 0.f, 25.f), C, Color, false, DebugDuration, 0, 2.f);
		DrawDebugLine(World, TL, TR, Color, false, DebugDuration, 0, 3.f);
		DrawDebugLine(World, TR, BR, Color, false, DebugDuration, 0, 3.f);
		DrawDebugLine(World, BR, BL, Color, false, DebugDuration, 0, 3.f);
		DrawDebugLine(World, BL, TL, Color, false, DebugDuration, 0, 3.f);
		// Wall thickness tick pointing outward through the opening.
		DrawDebugLine(World, C, C + Dir3D * (Op.WallThickness_m * 100.f), FColor(200, 200, 255), false, DebugDuration, 0, 2.f);
	}
}

void UWindListenerComponent::ComputeChannel()
{
	const int32 N = Open.Num();
	if (N < 4 || N % 4 != 0)
	{
		Channel = 0.f;
		return;
	}
	const int32 Half = N / 2, Quarter = N / 4;
	float Best = 0.f;
	int32 BestK = 0;
	for (int32 k = 0; k < Half; ++k)
	{
		const float Closed = 1.f - FMath::Max(Open[k], Open[k + Half]);                      // walls on two opposite sides
		const float Free = FMath::Min(Open[(k + Quarter) % N], Open[(k + Quarter + Half) % N]); // free across
		const float Score = Closed * Free;
		if (Score > Best)
		{
			Best = Score;
			BestK = k;
		}
	}
	Channel = Best;
	// The passage runs along the free pair of rays (perpendicular to the walls): its axis drives the directional Venturi.
	const FVector Axis = FRotator(0.f, ((BestK + Quarter) % N) * 360.f / N, 0.f).Vector();
	ChannelAxis2D = FVector2D(Axis.X, Axis.Y);
}

void UWindListenerComponent::FindEdge(const FVector& Cam, float DeltaTime, float DebugDuration)
{
	UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (!Wind)
	{
		return;
	}
	const FWindProfileRow Profile = Wind->GetProfile();
	const FVector WindDir = Wind->GetDirection();
	const float LocalSpeed = Wind->GetSpeed() * LocalSpeedFactor;

	SingingVoices.SetNum(MaxSingingVoices);

	struct FCandidateInfo
	{
		int32 ReactorId = 0;
		const FWindReactorEntry* Entry = nullptr;
		FVector Point = FVector::ZeroVector;
		FWindResonanceResult Res;
		float Score = 0.f;
	};

	// Evaluate every reactor in range (spatial grid), keeping raw score = proximity x cross-flow x resonance.
	const TArray<FWindReactorEntry>& All = Wind->GetReactors();
	TArray<FCandidateInfo, TInlineAllocator<32>> Scored;
	for (const int32 Index : Wind->GetReactorsInRange())
	{
		if (!All.IsValidIndex(Index))
		{
			continue;
		}
		const FWindReactorEntry& Entry = All[Index];
		// Cheap sphere cull before per-body Chaos distance queries: skips ~90% of distant rods in dense ISM fields.
		if (Entry.BoundRadius_cm > 0.f
			&& FVector::DistSquared(Entry.Location, Cam) > FMath::Square(Entry.Radius_cm + Entry.BoundRadius_cm))
		{
			continue;
		}
		FVector Point;
		const float Dist = Wind->GetReactorClosestPoint(Entry, Cam, Point);
		if (Dist < 0.f)
		{
			continue;
		}
		const float Proximity = FMath::Clamp(1.f - Dist / Entry.Radius_cm, 0.f, 1.f);
		if (Proximity <= 0.f)
		{
			continue;
		}
		// Only the flow across the element makes it sing: a cable along the wind is silent.
		const float Cross = UWindFieldSubsystem::CrossFlowFactor(Entry.Axis, WindDir);
		if (Cross <= KINDA_SMALL_NUMBER)
		{
			continue;
		}
		// Include the gust front boost at the reactor so a passing front can push a cable into or across resonance.
		const float ReactorSpeed = LocalSpeed * (1.f + 0.5f * Entry.FrontGust);
		const FWindResonanceResult Res = EvaluateResonance(ReactorSpeed, Entry.Diameter_mm, Entry.NaturalFrequency_Hz,
			Entry.LockInWidth, Entry.Harmonics);
		const float Amount = Proximity * Cross * Res.Gain;
		if (Amount <= 0.f)
		{
			continue;
		}

		FCandidateInfo Info;
		Info.ReactorId = Entry.Id;
		Info.Entry = &Entry;
		Info.Point = Point;
		Info.Res = Res;
		Info.Score = Amount;
		Scored.Add(Info);
	}

	Scored.Sort([](const FCandidateInfo& A, const FCandidateInfo& B)
	{
		return !FMath::IsNearlyEqual(A.Score, B.Score, 1e-5f) ? (A.Score > B.Score) : (A.ReactorId < B.ReactorId);
	});

	// Hidden line traces only on the top shortlist (+ any currently held voices) so a dense reed field stays under budget.
	constexpr int32 MaxHiddenTraces = 6;
	TArray<FCandidateInfo*, TInlineAllocator<12>> Shortlist;
	for (int32 i = 0; i < Scored.Num(); ++i)
	{
		const bool bHeld = SingingVoices.ContainsByPredicate([Id = Scored[i].ReactorId](const FWindSingingVoice& V)
		{
			return V.ReactorId == Id;
		});
		if (i < MaxHiddenTraces || bHeld)
		{
			Shortlist.Add(&Scored[i]);
		}
	}

	const ECollisionChannel TraceChannel = GetDefault<UWindFieldSettings>()->ProbeTraceChannel;
	TArray<FWindChorusCandidate, TInlineAllocator<12>> ChorusCandidates;
	for (FCandidateInfo* Info : Shortlist)
	{
		if (const UPrimitiveComponent* Prim = Info->Entry->Primitive.Get())
		{
			FCollisionQueryParams Params(SCENE_QUERY_STAT(WindEdgeHidden), false);
			Params.AddIgnoredComponent(Prim);
			AddIgnoredActors(Params);
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, Cam, Info->Point, TraceChannel, Params))
			{
				const float BlockPorosity = WindListenerPrivate::ObstaclePorosity(Hit.GetComponent());
				Info->Score *= FMath::Lerp(Profile.HiddenEdgeGain, 1.f, BlockPorosity); // behind a wall (or porous fence)
			}
		}
		ChorusCandidates.Add({ Info->ReactorId, Info->Score });
	}

	// Inject whistling room slits (< SlitMaxWidth_m) as virtual chorus candidates (negative IDs, no visual glow).
	struct FSlitCandidateInfo
	{
		int32 Id = 0;
		FWindRoomOpening Opening;
		float Score = 0.f;
	};
	TArray<FSlitCandidateInfo, TInlineAllocator<MaxRoomOpenings>> SlitCandidates;
	if (bInRoom)
	{
		for (const FWindRoomOpening& Op : RoomOpenings)
		{
			if (!Op.bIsSlit || Op.SlitFreq_Hz <= KINDA_SMALL_NUMBER)
			{
				continue;
			}
			const float SlitScore = EvaluateSlitScore(Op, Profile.SlitMaxWidth_m, Op.WindWeight);
			if (SlitScore <= 0.f)
			{
				continue;
			}
			const int32 Qx = FMath::RoundToInt(Op.WorldCenter.X / 50.f);
			const int32 Qy = FMath::RoundToInt(Op.WorldCenter.Y / 50.f);
			const int32 Qz = FMath::RoundToInt(Op.WorldCenter.Z / 100.f);
			const uint32 Hash = HashCombine(HashCombine(GetTypeHash(Qx), GetTypeHash(Qy)), GetTypeHash(Qz));
			const int32 SlitId = -static_cast<int32>((Hash & 0x00FFFFFFu) + 100u);
			SlitCandidates.Add({ SlitId, Op, SlitScore });
			ChorusCandidates.Add({ SlitId, SlitScore });
		}
	}

	// Select up to 3 voices with 1 s hold hysteresis so dense fields don't chatter between slots.
	ChorusSlotsBuffer.SetNum(MaxSingingVoices);
	for (int32 s = 0; s < MaxSingingVoices; ++s)
	{
		ChorusSlotsBuffer[s].ReactorId = SingingVoices[s].ReactorId;
		ChorusSlotsBuffer[s].Score = SingingVoices[s].Amount;
		ChorusSlotsBuffer[s].HoldRemaining_s = SingingVoices[s].HoldRemaining_s;
	}
	SelectChorusVoices(ChorusSlotsBuffer, ChorusCandidates, DeltaTime);

	TArray<UWindFieldSubsystem::FWindSingingState, TInlineAllocator<MaxSingingVoices>> Singers;
	static const FColor DebugColors[MaxSingingVoices] = { FColor(80, 230, 255), FColor(120, 255, 180), FColor(255, 220, 100) };

	for (int32 s = 0; s < MaxSingingVoices; ++s)
	{
		FWindSingingVoice& Voice = SingingVoices[s];
		Voice.HoldRemaining_s = ChorusSlotsBuffer[s].HoldRemaining_s;

		const int32 ChosenId = ChorusSlotsBuffer[s].ReactorId;
		const FCandidateInfo* Chosen = nullptr;
		const FSlitCandidateInfo* ChosenSlit = nullptr;
		if (ChosenId > 0)
		{
			for (const FCandidateInfo* Info : Shortlist)
			{
				if (Info->ReactorId == ChosenId)
				{
					Chosen = Info;
					break;
				}
			}
		}
		else if (ChosenId < 0)
		{
			for (const FSlitCandidateInfo& Slit : SlitCandidates)
			{
				if (Slit.Id == ChosenId)
				{
					ChosenSlit = &Slit;
					break;
				}
			}
		}

		if (Chosen && Chosen->Entry)
		{
			const FWindReactorEntry& E = *Chosen->Entry;
			Voice.ReactorId = E.Id;
			Voice.Amount = Chosen->Score;
			Voice.Diameter_mm = E.Diameter_mm;
			Voice.EffectiveDiameter_mm = Chosen->Res.EffectiveDiameter_mm;
			Voice.Frequency_Hz = Chosen->Res.OutputFreq_Hz;
			Voice.ResonanceGain = Chosen->Res.Gain;
			Voice.bLocked = Chosen->Res.bLocked;
			Voice.LockedHarmonic = Chosen->Res.LockedHarmonic;
			Voice.bPullingPitch = Chosen->Res.bPullingPitch;
			Voice.WorldPosition = Chosen->Point;

			const AActor* OwnerActor = E.Primitive.IsValid() ? E.Primitive->GetOwner() : nullptr;
			const FString BaseName = OwnerActor ? OwnerActor->GetActorNameOrLabel() : GetNameSafe(E.Primitive.Get());
			Voice.Name = E.InstanceIndex != INDEX_NONE ? FString::Printf(TEXT("%s #%d"), *BaseName, E.InstanceIndex) : BaseName;

			Singers.Add({ E.Id, Chosen->Score });

			if (WindFieldCVars::Debug >= 2)
			{
				DrawDebugLine(GetWorld(), Cam - FVector(0.f, 0.f, 40.f), Chosen->Point, DebugColors[s], false, DebugDuration, 0, s == 0 ? 3.f : 2.f);
			}
		}
		else if (ChosenSlit)
		{
			Voice.ReactorId = ChosenSlit->Id;
			Voice.Name = FString::Printf(TEXT("Slit %.0f mm"), ChosenSlit->Opening.Width_m * 1000.f);
			Voice.Amount = ChosenSlit->Score;
			Voice.Diameter_mm = FMath::Clamp(ChosenSlit->Opening.Width_m * 1000.f, 0.5f, 100.f);
			Voice.Frequency_Hz = ChosenSlit->Opening.SlitFreq_Hz;
			// Allow slit compensation down to 0.05 mm so high-shelter rooms (low LocalSpeedFactor) still hit the real slit pitch.
			Voice.EffectiveDiameter_mm = (Voice.Frequency_Hz > KINDA_SMALL_NUMBER && LocalSpeed > KINDA_SMALL_NUMBER)
				? FMath::Clamp(200.f * LocalSpeed / Voice.Frequency_Hz, 0.05f, 100.f)
				: Voice.Diameter_mm;
			Voice.ResonanceGain = 1.f;
			Voice.bLocked = false;
			Voice.LockedHarmonic = 0;
			Voice.bPullingPitch = (Voice.Frequency_Hz > KINDA_SMALL_NUMBER);
			Voice.WorldPosition = ChosenSlit->Opening.WorldCenter;

			// Slit whistles have no reactor glow; only draw debug line when debug drawing is active.
			if (WindFieldCVars::Debug >= 2)
			{
				DrawDebugLine(GetWorld(), Cam - FVector(0.f, 0.f, 40.f), ChosenSlit->Opening.WorldCenter, DebugColors[s], false, DebugDuration, 0, s == 0 ? 3.f : 2.f);
			}
		}
		else
		{
			// Keep the last EffectiveDiameter_mm while silent so the MetaSound's InterpTo doesn't glide during fade-out.
			Voice.ReactorId = 0;
			Voice.Name.Reset();
			Voice.Amount = 0.f;
			Voice.Frequency_Hz = 0.f;
			Voice.ResonanceGain = 1.f;
			Voice.bLocked = false;
			Voice.LockedHarmonic = 0;
			Voice.bPullingPitch = false;
		}
	}

	EdgeAmount = SingingVoices[0].Amount;
	EdgeDiameter_mm = SingingVoices[0].EffectiveDiameter_mm;
	Edge2Amount = SingingVoices[1].Amount;
	Edge2Diameter_mm = SingingVoices[1].EffectiveDiameter_mm;
	Edge3Amount = SingingVoices[2].Amount;
	Edge3Diameter_mm = SingingVoices[2].EffectiveDiameter_mm;

	if (bPrimaryListener)
	{
		Wind->SetSingingReactors(Singers);
	}
}

void UWindListenerComponent::ResetGeometry()
{
	Exposure = 1.f;
	OmniOpen = 1.f;
	UpwindOpen = 1.f;
	Sky = 1.f;
	LocalSpeedFactor = 1.f;
	HeightFactor = 1.f;
	TerrainDeltaH_m = 0.f;
	TerrainUpwindSlope = 0.f;
	TerrainSpeedFactor = 1.f;
	bTerrainRingValid = false;
	TerrainSampleCount = 0;
	TerrainTraceCount = 0;
	bTerrainMeasuredOnce = false;
	UpwindObstacleHeight_m = 0.f;
	UpwindObstacleDistance_m = 0.f;
	UpwindObstaclePorosity = 0.f;
	ProbeTraceCount = 0;
	ResetRoomState();
	Channel = 0.f;
	ChannelSpeedFactor = 1.f;
	bSubterranean = false;
	Balance = 0.f;
	EdgeAmount = 0.f;
	Edge2Amount = 0.f;
	Edge3Amount = 0.f;
	SingingVoices.SetNum(MaxSingingVoices);
	for (FWindSingingVoice& Voice : SingingVoices)
	{
		Voice.ReactorId = 0;
		Voice.Name.Reset();
		Voice.Amount = 0.f;
		Voice.Frequency_Hz = 0.f;
		Voice.ResonanceGain = 1.f;
		Voice.bLocked = false;
		Voice.LockedHarmonic = 0;
		Voice.bPullingPitch = false;
		Voice.HoldRemaining_s = 0.f;
	}
	UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (Wind && Wind->IsPrimaryListener(this))
	{
		Wind->SetSingingReactors({});
	}
}

void UWindListenerComponent::SendParameters(float StepDeltaTime)
{
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	const FWindProfileRow Profile = Wind ? Wind->GetProfile() : FWindProfileRow();
	const float MeanSpeed = Wind ? Wind->GetSpeed() : 11.2f;
	const float Speed = MeanSpeed * LocalSpeedFactor;   // local speed at the listener (reactors sing with it)

	// Mirror the MetaSound's InterpTo smoothers using wall-clock RealDeltaTime (audio thread ignores TimeDilation)
	// so locked-in cables stay in pitch even during slow-mo.
	const UWorld* World = GetWorld();
	const float TimeDilation = (World && World->GetWorldSettings())
		? FMath::Max(World->GetWorldSettings()->GetEffectiveTimeDilation(), 0.01f) : 1.f;
	const float RealDeltaTime = FMath::Clamp(StepDeltaTime / TimeDilation, 0.f, 0.5f);

	const float SmoothedSpeed = SpeedSmoother.Update(Speed, RealDeltaTime, 2.f);
	const float SmoothedChannel = ChannelSmoother.Update(Channel, RealDeltaTime, 0.5f);
	const float SmoothedEdgeFront = EdgeFrontSmoother.Update(EdgeFront, RealDeltaTime, 0.15f);
	const float Draft = FMath::Lerp(1.f, 1.5f, SmoothedChannel);
	const float GraphSpeed = SmoothedSpeed * Draft * (1.f + 0.5f * SmoothedEdgeFront);

	const FVector Right = FRotator(0.f, LastViewRotation.Yaw, 0.f).RotateVector(FVector::RightVector);
	const FVector2D Right2D(Right.X, Right.Y);

	SingingVoices.SetNum(MaxSingingVoices);
	for (FWindSingingVoice& Voice : SingingVoices)
	{
		if (Voice.ReactorId != 0 && Voice.Amount > 0.f)
		{
			if (Voice.ReactorId < 0 && Voice.bPullingPitch && Voice.Frequency_Hz > KINDA_SMALL_NUMBER && GraphSpeed > KINDA_SMALL_NUMBER)
			{
				// Virtual room slit whistle: allow down to 0.05 mm to overcome indoor LeeSpeedFactor^2 attenuation.
				Voice.EffectiveDiameter_mm = FMath::Clamp(200.f * GraphSpeed / Voice.Frequency_Hz, 0.05f, 100.f);
			}
			else
			{
				Voice.EffectiveDiameter_mm = Voice.bPullingPitch
					? CompensatedDiameter(Voice.Frequency_Hz, GraphSpeed)
					: Voice.Diameter_mm;
			}
			const FVector2D ToVoice(Voice.WorldPosition.X - ListenerLocation.X, Voice.WorldPosition.Y - ListenerLocation.Y);
			Voice.Pan = ToVoice.IsNearlyZero() ? 0.f : FMath::Clamp(static_cast<float>(FVector2D::DotProduct(ToVoice.GetSafeNormal(), Right2D)), -1.f, 1.f);
		}
		else
		{
			Voice.Pan = 0.f;
		}
	}
	EdgeAmount = SingingVoices[0].Amount;
	EdgeDiameter_mm = SingingVoices[0].EffectiveDiameter_mm;
	EdgePan = SingingVoices[0].Pan;
	Edge2Amount = SingingVoices[1].Amount;
	Edge2Diameter_mm = SingingVoices[1].EffectiveDiameter_mm;
	Edge2Pan = SingingVoices[1].Pan;
	Edge3Amount = SingingVoices[2].Amount;
	Edge3Diameter_mm = SingingVoices[2].EffectiveDiameter_mm;
	Edge3Pan = SingingVoices[2].Pan;

	// Airflow at the head = wind (sheltered when indoors without double-multiplying HeightFactor * TerrainSpeedFactor) minus listener motion.
	const float GroundOpen = 0.4f * OmniOpen + 0.6f * UpwindOpen;
	const float IndoorShelter = FMath::Lerp(Profile.LeeSpeedFactor, 1.f, UpwindOpen)
		* FMath::Lerp(Profile.LeeSpeedFactor, 1.f, FMath::Max(Sky, GroundOpen));
	const float GlassAirflow = bInRoom ? ComputeGlassAirflowShare(RoomOpenings) : 0.f;
	const float TargetIndoorAir = bUnderwater ? 0.f
		: (bInRoom ? FMath::Max(FMath::Max(IndoorShelter, Opening * 0.6f), GlassAirflow) : 1.f);
	const float IndoorAirFactor = IndoorAirSmoother.Update(TargetIndoorAir, RealDeltaTime, 0.4f);
	const float OutdoorVenturi = bInRoom ? 1.f : ChannelSpeedFactor;
	const FVector WindVelocity = (Wind ? Wind->GetDirection() : FVector::ForwardVector) * MeanSpeed * HeightFactor * TerrainSpeedFactor * OutdoorVenturi * IndoorAirFactor;
	// Outdoors (!bInRoom) keeps physical movement airflow (1.0); indoors scales smoothly with IndoorAirFactor (and MovementAirflowScale handles closed vehicles/elevators).
	const float EffectiveMovementAirflow = Profile.MovementAirflow * FMath::Clamp(MovementAirflowScale, 0.f, 1.f) * IndoorAirFactor;
	const FVector Air = WindVelocity - ListenerVelocity / 100.f * EffectiveMovementAirflow;
	HeadAirflow_ms = Air.Size();
	const float MixDuck = Wind ? Wind->GetMixAttenuation() : 1.f;
	const float Intensity = bUnderwater ? 0.f : (HeadIntensity(HeadAirflow_ms, Profile, Wind ? Wind->GetIntensity() : 0.6f) * MixDuck);
	SentIntensity = Intensity;

	// The ear facing the airflow is louder; indoors, pull balance toward the dominant room opening/slit.
	const FVector From = FVector(-Air.X, -Air.Y, 0.f).GetSafeNormal();
	WindSide = From.IsNearlyZero() ? 0.f : FVector::DotProduct(From, Right);
	const float URef = FMath::Lerp(Profile.WindMin_ms, Profile.WindMax_ms, 0.6f);
	const float SideWeight = Profile.WindSideBalance * FMath::Clamp(HeadAirflow_ms / FMath::Max(URef, 1.f), 0.f, 1.5f);
	float BaseBalance = Balance;
	if (bInRoom && Opening > 0.05f && !RoomOpenings.IsEmpty())
	{
		const float OpeningSide = ComputeOpeningPan(RoomOpenings, Right2D);
		BaseBalance = FMath::Lerp(Balance, OpeningSide, FMath::Clamp(Opening, 0.f, 1.f));
	}
	SentBalance = FMath::Clamp(BaseBalance + SideWeight * WindSide, -1.f, 1.f);

	GustEnvelope = (Wind && WindFieldCVars::UseGustEnvelope != 0)
		? Wind->GetGustEnvelope()
		: WindFieldInterface::Defaults::GustEnvelope;

	using namespace WindFieldInterface;
	for (UAudioComponent* AC : Targets)
	{
		if (!IsValid(AC))
		{
			continue;
		}
		AC->SetFloatParameter(Inputs::Intensity, Intensity);
		AC->SetFloatParameter(Inputs::Speed, Speed);
		AC->SetFloatParameter(Inputs::Exposure, Exposure);
		AC->SetFloatParameter(Inputs::Channel, Channel);
		AC->SetFloatParameter(Inputs::Balance, SentBalance);
		AC->SetFloatParameter(Inputs::EdgeAmount, EdgeAmount);
		AC->SetFloatParameter(Inputs::EdgeDiameter, EdgeDiameter_mm);
		AC->SetFloatParameter(Inputs::FrontGust, FrontGust);
		AC->SetFloatParameter(Inputs::EdgeFront, EdgeFront);

		// v1.1 inputs only to sounds that declared 1.1: cache per USoundBase instead of querying interface registry at 20 Hz.
		bool bSupportsV11 = false;
		if (const USoundBase* Snd = AC->Sound)
		{
			if (const bool* Cached = CachedSupportsV11.Find(Snd))
			{
				bSupportsV11 = *Cached;
			}
			else
			{
				bSupportsV11 = WindFieldInterface::IsImplementedBy(Snd, WindFieldInterface::MinorVersionRoomAndChorus);
				CachedSupportsV11.Add(Snd, bSupportsV11);
			}
		}
		if (bSupportsV11)
		{
			AC->SetFloatParameter(Inputs::Edge2Amount, Edge2Amount);
			AC->SetFloatParameter(Inputs::Edge2Diameter, Edge2Diameter_mm);
			AC->SetFloatParameter(Inputs::Edge3Amount, Edge3Amount);
			AC->SetFloatParameter(Inputs::Edge3Diameter, Edge3Diameter_mm);
			AC->SetFloatParameter(Inputs::GustEnvelope, GustEnvelope);
			AC->SetFloatParameter(Inputs::Opening, Opening);
			AC->SetFloatParameter(Inputs::RoomResonance, RoomResonance_Hz);
			AC->SetFloatParameter(Inputs::EdgePan, EdgePan);
			AC->SetFloatParameter(Inputs::Edge2Pan, Edge2Pan);
			AC->SetFloatParameter(Inputs::Edge3Pan, Edge3Pan);
		}
	}
}
