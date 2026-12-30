#include "WindFieldSubsystem.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WindDirectionalSourceComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/WindDirectionalSource.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "WindFieldConsole.h"
#include "WindFieldInterface.h"
#include "WindFieldLog.h"
#include "WindFieldSettings.h"
#include "WindObstacleUserData.h"
#include "WindProvider.h"
#include "WindReactorComponent.h"
#include "WindReactorUserData.h"
#include "WindZone.h"
#if WITH_WINDFIELD_NIAGARA
#include "NiagaraFunctionLibrary.h"
#include "NiagaraParameterCollection.h"
#endif

DECLARE_CYCLE_STAT(TEXT("Subsystem Tick"), STAT_WindField_Tick, STATGROUP_WindField);
DECLARE_DWORD_COUNTER_STAT(TEXT("Reactors registered"), STAT_WindField_Reactors, STATGROUP_WindField);
DECLARE_DWORD_COUNTER_STAT(TEXT("Reactors in range"), STAT_WindField_ReactorsInRange, STATGROUP_WindField);

namespace WindFieldCVars
{
	int32 Debug = 0;
	int32 BypassGeometry = 0;
	int32 BypassFronts = 0;
	int32 UseGustEnvelope = 1;
	int32 SeedOverride = -1;

#if !UE_BUILD_SHIPPING
	static FAutoConsoleVariableRef CVarDebug(TEXT("wind.Debug"), Debug,
		TEXT("Wind Field debug: 0 off, 1 on-screen text, 2 text + rays, front line and 3D layer position."));
	static FAutoConsoleVariableRef CVarBypassGeometry(TEXT("wind.Bypass.Geometry"), BypassGeometry,
		TEXT("1 = the listener sends open-space defaults (A/B of the geometry probe)."));
	static FAutoConsoleVariableRef CVarBypassFronts(TEXT("wind.Bypass.Fronts"), BypassFronts,
		TEXT("1 = no gust fronts (A/B)."));
	static FAutoConsoleVariableRef CVarUseGustEnvelope(TEXT("wind.GustEnvelope"), UseGustEnvelope,
		TEXT("1 = send unified gust envelope (0..1) to Wind 1.1 sounds (default); 0 = send -1 (legacy LFO, for A/B)."));
#endif
}

namespace
{
	const FName NAME_WindDirSpeed(TEXT("WindDirSpeed"));
	const FName NAME_WindFront(TEXT("WindFront"));
	const FName NAME_WindFrontShape(TEXT("WindFrontShape"));
	const FName NAME_WindFrontLateral(TEXT("WindFrontLateral"));
	const FName NAME_WindGustEnvelope(TEXT("WindGustEnvelope"));

	FVector FlatDirection(const FVector& V, const FVector& Fallback)
	{
		const FVector Flat(V.X, V.Y, 0.f);
		return Flat.IsNearlyZero() ? Fallback : Flat.GetSafeNormal();
	}

	FVector DirectionFromYaw(float YawDeg)
	{
		const float Rad = FMath::DegreesToRadians(YawDeg);
		return FVector(FMath::Cos(Rad), FMath::Sin(Rad), 0.f);
	}

	float YawFromDirection(const FVector& Dir)
	{
		return FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X));
	}

	void ForEachWindWorld(UWorld* World, TFunctionRef<void(UWindFieldSubsystem&)> Fn)
	{
		if (UWindFieldSubsystem* Wind = World ? World->GetSubsystem<UWindFieldSubsystem>() : nullptr)
		{
			Fn(*Wind);
		}
	}

#if !UE_BUILD_SHIPPING
	FAutoConsoleCommandWithWorld CmdTriggerGust(TEXT("wind.TriggerGust"),
		TEXT("Start the next gust front now."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachWindWorld(World, [](UWindFieldSubsystem& Wind) { Wind.TriggerGust(); });
		}));

	FAutoConsoleCommandWithWorldAndArgs CmdProfile(TEXT("wind.Profile"),
		TEXT("wind.Profile <Row>: switch to another row of the wind profile table."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (Args.Num() < 1)
			{
				UE_LOG(LogWindField, Display, TEXT("Usage: wind.Profile <Row>"));
				return;
			}
			ForEachWindWorld(World, [&Args](UWindFieldSubsystem& Wind) { Wind.SetProfileRow(FName(*Args[0])); });
		}));

	FAutoConsoleCommandWithWorldAndArgs CmdSeed(TEXT("wind.Seed"),
		TEXT("wind.Seed <int>: restart the gust sequence with this seed (same seed = same gusts)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (Args.Num() < 1)
			{
				UE_LOG(LogWindField, Display, TEXT("Usage: wind.Seed <int>"));
				return;
			}
			const int32 NewSeed = FCString::Atoi(*Args[0]);
			WindFieldCVars::SeedOverride = NewSeed;
			ForEachWindWorld(World, [NewSeed](UWindFieldSubsystem& Wind) { Wind.SetSeed(NewSeed); });
		}));

	FAutoConsoleCommandWithWorldAndArgs CmdIntensity(TEXT("wind.Intensity"),
		TEXT("wind.Intensity <0..1>: set the game wind intensity."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (Args.Num() < 1)
			{
				UE_LOG(LogWindField, Display, TEXT("Usage: wind.Intensity <0..1>"));
				return;
			}
			const float Value = FCString::Atof(*Args[0]);
			ForEachWindWorld(World, [Value](UWindFieldSubsystem& Wind) { Wind.SetIntensity(Value); });
		}));
#endif
}

// ============================================================================ lifetime

UWindFieldSubsystem* UWindFieldSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr;
	return World ? World->GetSubsystem<UWindFieldSubsystem>() : nullptr;
}

bool UWindFieldSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (IsRunningDedicatedServer())
	{
		return false;
	}
	return Super::ShouldCreateSubsystem(Outer);
}

bool UWindFieldSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UWindFieldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	GameIntensity = Settings->DefaultIntensity;
	MeanIntensity = GameIntensity;

	BaseProfileRow = Settings->ProfileRow;
	LoadProfile(Settings->ProfileRow);
	LoadSettingsAssets();

#if WITH_EDITOR
	// Live tuning: edit the profile table (or the Wind Designer) while playing and hear it at once.
	if (UDataTable* Table = Settings->ProfileTable.Get())
	{
		WatchedProfileTable = Table;
		ProfileTableChangedHandle = Table->OnDataTableChanged().AddUObject(this, &UWindFieldSubsystem::HandleProfileTableChanged);
	}
#endif

	LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UWindFieldSubsystem::HandleLevelAdded);
	LevelRemovedHandle = FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &UWindFieldSubsystem::HandleLevelRemoved);
	if (UWorld* World = GetWorld())
	{
		ActorSpawnedHandle = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UWindFieldSubsystem::HandleActorSpawned));
	}
}

void UWindFieldSubsystem::Deinitialize()
{
#if WITH_EDITOR
	if (UDataTable* Table = WatchedProfileTable.Get())
	{
		Table->OnDataTableChanged().Remove(ProfileTableChangedHandle);
	}
#endif
	FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
	FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemovedHandle);
	if (UWorld* World = GetWorld())
	{
		World->RemoveOnActorSpawnedHandler(ActorSpawnedHandle);
	}

	if (FrontAudio)
	{
		FrontAudio->Stop();
		FrontAudio = nullptr;
	}
	Reactors.Reset();
	Super::Deinitialize();
}

void UWindFieldSubsystem::LoadSettingsAssets()
{
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	FrontSound = Settings->FrontSound.LoadSynchronous();
	FrontAttenuation = Settings->FrontAttenuation.LoadSynchronous();
	ParameterCollection = Settings->ParameterCollection.LoadSynchronous();
	NiagaraCollection = Settings->NiagaraParameterCollection.LoadSynchronous();

	if (!Settings->FrontSound.IsNull() && !FrontSound)
	{
		UE_LOG(LogWindField, Warning, TEXT("FrontSound %s did not load: gust fronts run without the 3D layer"), *Settings->FrontSound.ToString());
	}
	// A path that is set but does not load (renamed plugin, moved asset) must not fail silently. An empty path is a choice.
	if (!Settings->FrontAttenuation.IsNull() && !FrontAttenuation)
	{
		UE_LOG(LogWindField, Warning, TEXT("FrontAttenuation %s did not load: the 3D gust layer plays without attenuation"), *Settings->FrontAttenuation.ToString());
	}
	if (!Settings->ParameterCollection.IsNull() && !ParameterCollection)
	{
		UE_LOG(LogWindField, Warning, TEXT("ParameterCollection %s did not load: materials get no wind (MPC_Wind is not updated)"), *Settings->ParameterCollection.ToString());
	}
	if (!Settings->NiagaraParameterCollection.IsNull() && !NiagaraCollection)
	{
		UE_LOG(LogWindField, Warning, TEXT("NiagaraParameterCollection %s did not load: Niagara systems get no wind"), *Settings->NiagaraParameterCollection.ToString());
	}
	if (FrontSound && !WindFieldInterface::IsImplementedBy(FrontSound))
	{
		UE_LOG(LogWindField, Warning, TEXT("FrontSound %s does not implement the Wind interface: Wind.FrontStrength will not reach it"), *FrontSound->GetName());
	}
	if (ParameterCollection)
	{
		for (const FName& Param : { NAME_WindDirSpeed, NAME_WindFront, NAME_WindFrontShape, NAME_WindFrontLateral })
		{
			if (!ParameterCollection->GetVectorParameterByName(Param))
			{
				UE_LOG(LogWindField, Warning, TEXT("MPC %s has no vector parameter %s"), *ParameterCollection->GetName(), *Param.ToString());
			}
		}
		if (!ParameterCollection->GetScalarParameterByName(NAME_WindGustEnvelope))
		{
			UE_LOG(LogWindField, Warning, TEXT("MPC %s has no scalar parameter %s"), *ParameterCollection->GetName(), *NAME_WindGustEnvelope.ToString());
		}
	}
}

bool UWindFieldSubsystem::LoadProfile(FName Row, bool bKeepSeed)
{
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	UDataTable* Table = Settings->ProfileTable.LoadSynchronous();

	bool bFound = false;
	FWindProfileRow Loaded;
	if (Table)
	{
		if (Table->GetRowStruct() != FWindProfileRow::StaticStruct())
		{
			UE_LOG(LogWindField, Warning, TEXT("%s is not a table of FWindProfileRow: using built-in defaults"), *Table->GetName());
		}
		else if (const FWindProfileRow* Found = Table->FindRow<FWindProfileRow>(Row, TEXT("WindField"), false))
		{
			Loaded = Found->Resolved();   // Simple rows: physics worked out from the knobs
			bFound = true;
		}
		else
		{
			UE_LOG(LogWindField, Warning, TEXT("No row '%s' in %s: using built-in defaults"), *Row.ToString(), *Table->GetName());
		}
	}
	else if (!Settings->ProfileTable.IsNull())
	{
		UE_LOG(LogWindField, Warning, TEXT("Profile table %s did not load: using built-in defaults"), *Settings->ProfileTable.ToString());
	}
	else if (!Row.IsNone() && Row != Settings->ProfileRow)
	{
		// No table at all: Wind Zones, SetProfileRow and wind.Profile would all silently get the same built-in values.
		static TSet<FName> WarnedRows;
		bool bAlreadyWarned = false;
		WarnedRows.Add(Row, &bAlreadyWarned);
		if (!bAlreadyWarned)
		{
			UE_LOG(LogWindField, Warning, TEXT("Profile '%s' requested, but Project Settings -> Plugins -> Wind Field -> Profile Table is empty: using built-in defaults"), *Row.ToString());
		}
	}

	if (!bFound)
	{
		Loaded = FWindProfileRow().Resolved();
	}
	Profile = Loaded;
	TargetProfile = Loaded;
	BlendFromProfile = Loaded;
	ZoneBlendAlpha = 1.f;
	ProfileRowName = bFound ? Row : NAME_None;

	if (!bKeepSeed)
	{
		Seed = WindFieldCVars::SeedOverride >= 0 ? WindFieldCVars::SeedOverride : Profile.Seed;
	}
	return bFound;
}

void UWindFieldSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	FindWindSource();
	UpdateMeanWind();

	if (GetDefault<UWindFieldSettings>()->bAutoRegisterMeshReactors)
	{
		for (ULevel* Level : InWorld.GetLevels())
		{
			ScanLevel(Level);
		}
	}

	SeedStartTime = InWorld.GetTimeSeconds();
	NextGustIndex = 0;
	PrepareNextGust();
	UpdateGustEnvelope();
	RebuildReactorGrid(); // now, not in the first step: it also warms the reactor queries up while the level is loading
}

void UWindFieldSubsystem::FindWindSource()
{
	WindSource.Reset();
	if (GetDefault<UWindFieldSettings>()->WindSourceUsage == EWindSourceUsage::Ignore)
	{
		return;
	}
	for (TActorIterator<AWindDirectionalSource> It(GetWorld()); It; ++It)
	{
		WindSource = *It;
		UE_LOG(LogWindField, Log, TEXT("Using %s as wind direction"), *It->GetName());
		break;
	}
}

// ============================================================================ control

void UWindFieldSubsystem::SetIntensity(float NewIntensity)
{
	GameIntensity = FMath::Clamp(NewIntensity, 0.f, 1.f);
}

void UWindFieldSubsystem::PushWindDuck(FName Reason, float TargetScale, float FadeTime_s)
{
	if (Reason.IsNone())
	{
		return;
	}
	const float Clamped = FMath::Clamp(TargetScale, 0.f, 1.f);
	DuckFadeTime_s = FMath::Max(FadeTime_s, 0.f);
	for (FWindDuckEntry& E : DuckStack)
	{
		if (E.Reason == Reason)
		{
			E.TargetScale = Clamped;
			if (DuckFadeTime_s <= KINDA_SMALL_NUMBER)
			{
				UpdateMixDucking(0.f);
			}
			return;
		}
	}
	DuckStack.Add({ Reason, Clamped });
	if (DuckFadeTime_s <= KINDA_SMALL_NUMBER)
	{
		UpdateMixDucking(0.f);
	}
}

void UWindFieldSubsystem::PopWindDuck(FName Reason, float FadeTime_s)
{
	DuckFadeTime_s = FMath::Max(FadeTime_s, 0.f);
	DuckStack.RemoveAll([Reason](const FWindDuckEntry& E) { return E.Reason == Reason; });
	if (DuckFadeTime_s <= KINDA_SMALL_NUMBER)
	{
		UpdateMixDucking(0.f);
	}
}

void UWindFieldSubsystem::UpdateMixDucking(float DeltaTime)
{
	float Target = 1.f;
	for (const FWindDuckEntry& E : DuckStack)
	{
		Target = FMath::Min(Target, E.TargetScale);
	}
	if (DuckFadeTime_s <= KINDA_SMALL_NUMBER || DeltaTime <= 0.f)
	{
		MixAttenuation = Target;
	}
	else
	{
		MixAttenuation = FMath::FInterpTo(MixAttenuation, Target, DeltaTime, 3.f / DuckFadeTime_s);
	}
}

void UWindFieldSubsystem::SetListenerExposure(float Exposure, bool bInRoom)
{
	ListenerExposure = FMath::Clamp(Exposure, 0.f, 1.f);
	const bool bNowSheltered = bInRoom || ListenerExposure < 0.35f;
	if (bNowSheltered != bListenerSheltered || bInRoom != bListenerInRoom)
	{
		bListenerInRoom = bInRoom;
		bListenerSheltered = bNowSheltered;
		OnShelterStateChanged.Broadcast(bInRoom, ListenerExposure);
	}
}

bool UWindFieldSubsystem::ClaimPrimaryListener(const UObject* Listener)
{
	if (!Listener)
	{
		return false;
	}
	if (!PrimaryListener.IsValid())
	{
		PrimaryListener = Listener;
	}
	return PrimaryListener.Get() == Listener;
}

void UWindFieldSubsystem::ReleasePrimaryListener(const UObject* Listener)
{
	if (Listener && PrimaryListener.Get() == Listener)
	{
		PrimaryListener.Reset();
	}
}

void UWindFieldSubsystem::SetProvider(UObject* Provider)
{
	if (Provider && !Provider->GetClass()->ImplementsInterface(UWindProvider::StaticClass()))
	{
		UE_LOG(LogWindField, Warning, TEXT("SetProvider: %s does not implement IWindProvider, ignored"), *Provider->GetName());
		return;
	}
	CustomProvider = Provider;
}

void UWindFieldSubsystem::HandleProfileTableChanged()
{
	// Re-read the row in use (the zone's or the base one); the gust schedule carries on.
	const FName Row = ProfileRowName.IsNone() ? BaseProfileRow : ProfileRowName;
	LoadProfile(Row);
	UE_LOG(LogWindField, Display, TEXT("Profile '%s' reloaded from the table (live edit)"), *Row.ToString());
}

bool UWindFieldSubsystem::SetProfileRow(FName Row, float BlendTime_s)
{
	BaseProfileRow = Row;
	const AWindZone* Zone = ActiveZone.Get();
	if (Zone && !Zone->ProfileRow.IsNone())
	{
		UE_LOG(LogWindField, Log, TEXT("Profile row '%s' stored: zone %s keeps '%s' until the listener leaves"),
			*Row.ToString(), *Zone->GetName(), *Zone->ProfileRow.ToString());
		return true;
	}
	if (Row == ProfileRowName)
	{
		return true;
	}
	if (BlendTime_s > KINDA_SMALL_NUMBER)
	{
		const bool bFound = ApplyProfileRow(Row, BlendTime_s);
		UE_LOG(LogWindField, Log, TEXT("Profile row '%s' %s"), *Row.ToString(),
			bFound ? *FString::Printf(TEXT("blending over %.2f s"), BlendTime_s) : TEXT("missing, keeping current profile"));
		return bFound;
	}
	const bool bFound = LoadProfile(Row);
	UE_LOG(LogWindField, Log, TEXT("Profile row '%s' %s"), *Row.ToString(), bFound ? TEXT("loaded") : TEXT("missing, defaults in use"));
	return bFound;
}

void UWindFieldSubsystem::SetSeed(int32 NewSeed)
{
	Seed = NewSeed;
	SeedStartTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	EndAllGusts();
	NextGustIndex = 0;
	PrepareNextGust();
	UpdateGustEnvelope();
}

void UWindFieldSubsystem::TriggerGust()
{
	if (!AreFrontsBypassed())
	{
		StartGust();
	}
}

AWindZone* UWindFieldSubsystem::GetActiveZone() const
{
	return ActiveZone.Get();
}

void UWindFieldSubsystem::RegisterZone(AWindZone* Zone)
{
	Zones.AddUnique(Zone);
}

void UWindFieldSubsystem::UnregisterZone(AWindZone* Zone)
{
	Zones.Remove(Zone);
}

bool UWindFieldSubsystem::ApplyProfileRow(FName Row, float BlendTime_s)
{
	if (Row == ProfileRowName)
	{
		return true;
	}
	if (BlendTime_s > KINDA_SMALL_NUMBER)
	{
		const FWindProfileRow PrevProfile = Profile;
		const FName PrevRowName = ProfileRowName;
		if (!LoadProfile(Row, /*bKeepSeed=*/ true))
		{
			Profile = PrevProfile;
			ProfileRowName = PrevRowName;
			return false;
		}
		BlendFromProfile = PrevProfile;
		TargetProfile = Profile;
		Profile = PrevProfile;
		ActiveProfileBlendTime_s = BlendTime_s;
		ZoneBlendAlpha = 0.f;
		return true;
	}
	const bool bFound = LoadProfile(Row, /*bKeepSeed=*/ false);
	ZoneBlendAlpha = 1.f;
	return bFound;
}

void UWindFieldSubsystem::UpdateZone(float DeltaTime)
{
	FVector Loc;
	FRotator Rot;
	AWindZone* Best = nullptr;
	double BestDistSq = TNumericLimits<double>::Max();
	if (GetListenerView(Loc, Rot))
	{
		for (int32 i = Zones.Num() - 1; i >= 0; --i)
		{
			AWindZone* Zone = Zones[i].Get();
			if (!Zone)
			{
				Zones.RemoveAtSwap(i);
				continue;
			}
			if (!Zone->ContainsPoint(Loc))
			{
				continue;
			}
			const double DistSq = FVector::DistSquared(Loc, Zone->GetActorLocation());
			const bool bBetter = !Best
				|| Zone->Priority > Best->Priority
				|| (Zone->Priority == Best->Priority && (DistSq < BestDistSq - 1.0
					|| (FMath::IsNearlyEqual(DistSq, BestDistSq, 1.0) && Zone->GetFName().LexicalLess(Best->GetFName()))));
			if (bBetter)
			{
				Best = Zone;
				BestDistSq = DistSq;
			}
		}
	}
	const float BlendTime = GetDefault<UWindFieldSettings>()->ZoneBlendTime_s;
	if (Best != ActiveZone.Get())
	{
		ActiveZone = Best;
		const FName Row = (Best && !Best->ProfileRow.IsNone()) ? Best->ProfileRow : BaseProfileRow;
		ApplyProfileRow(Row, BlendTime);
		// Start intensity crossfade from current MeanIntensity even when only Intensity (not ProfileRow) changed.
		if (BlendTime > KINDA_SMALL_NUMBER)
		{
			BlendedZoneIntensity = MeanIntensity;
			if (ZoneBlendAlpha >= 1.f)
			{
				BlendFromProfile = Profile;
				TargetProfile = Profile;
				ActiveProfileBlendTime_s = BlendTime;
				ZoneBlendAlpha = 0.f;
			}
		}
		UE_LOG(LogWindField, Log, TEXT("Wind zone: %s (profile '%s')"), Best ? *Best->GetName() : TEXT("none"), *Row.ToString());
	}

	if (ZoneBlendAlpha < 1.f)
	{
		const float EffectiveBlend = ActiveProfileBlendTime_s > KINDA_SMALL_NUMBER ? ActiveProfileBlendTime_s : BlendTime;
		ZoneBlendAlpha = EffectiveBlend > KINDA_SMALL_NUMBER ? FMath::Min(1.f, ZoneBlendAlpha + DeltaTime / EffectiveBlend) : 1.f;
		const float T = FMath::SmoothStep(0.f, 1.f, ZoneBlendAlpha);
		Profile = TargetProfile;
		Profile.BaseYaw_deg = BlendFromProfile.BaseYaw_deg + FMath::FindDeltaAngleDegrees(BlendFromProfile.BaseYaw_deg, TargetProfile.BaseYaw_deg) * T;
		Profile.WindMin_ms = FMath::Lerp(BlendFromProfile.WindMin_ms, TargetProfile.WindMin_ms, T);
		Profile.WindMax_ms = FMath::Lerp(BlendFromProfile.WindMax_ms, TargetProfile.WindMax_ms, T);
		Profile.TurbulenceIntensity = FMath::Lerp(BlendFromProfile.TurbulenceIntensity, TargetProfile.TurbulenceIntensity, T);
		Profile.RoughnessLength_m = FMath::Lerp(BlendFromProfile.RoughnessLength_m, TargetProfile.RoughnessLength_m, T);
		Profile.DisplacementHeight_m = FMath::Lerp(BlendFromProfile.DisplacementHeight_m, TargetProfile.DisplacementHeight_m, T);
		Profile.LeeSpeedFactor = FMath::Lerp(BlendFromProfile.LeeSpeedFactor, TargetProfile.LeeSpeedFactor, T);
		Profile.LeeLengthFactor = FMath::Lerp(BlendFromProfile.LeeLengthFactor, TargetProfile.LeeLengthFactor, T);
		Profile.TerrainSpeedUp = FMath::Lerp(BlendFromProfile.TerrainSpeedUp, TargetProfile.TerrainSpeedUp, T);
		Profile.LoudnessExponent = FMath::Lerp(BlendFromProfile.LoudnessExponent, TargetProfile.LoudnessExponent, T);
		Profile.RoomOpeningGain = FMath::Lerp(BlendFromProfile.RoomOpeningGain, TargetProfile.RoomOpeningGain, T);
		Profile.WindSideBalance = FMath::Lerp(BlendFromProfile.WindSideBalance, TargetProfile.WindSideBalance, T);
		Profile.MovementAirflow = FMath::Lerp(BlendFromProfile.MovementAirflow, TargetProfile.MovementAirflow, T);
		Profile.HiddenEdgeGain = FMath::Lerp(BlendFromProfile.HiddenEdgeGain, TargetProfile.HiddenEdgeGain, T);
		Profile.SecondaryOpeningScale = FMath::Lerp(BlendFromProfile.SecondaryOpeningScale, TargetProfile.SecondaryOpeningScale, T);
		Profile.SkyConeAngle_deg = FMath::Lerp(BlendFromProfile.SkyConeAngle_deg, TargetProfile.SkyConeAngle_deg, T);
		Profile.ChannelVenturiMax = FMath::Lerp(BlendFromProfile.ChannelVenturiMax, TargetProfile.ChannelVenturiMax, T);
	}

	const AWindZone* Zone = ActiveZone.Get();
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	float TargetIntensity = GameIntensity;
	if (Zone && Zone->bOverrideIntensity)
	{
		TargetIntensity = Zone->Intensity;
	}
	else if (Settings->WindSourceUsage == EWindSourceUsage::DirectionAndStrength)
	{
		if (const AWindDirectionalSource* Source = WindSource.Get())
		{
			if (const UWindDirectionalSourceComponent* Comp = Source->GetComponent())
			{
				TargetIntensity = FMath::Clamp(Comp->Strength * Settings->WindSourceStrengthScale, 0.f, 1.f);
			}
		}
	}
	if (ZoneBlendAlpha < 1.f && BlendedZoneIntensity >= 0.f && BlendTime > KINDA_SMALL_NUMBER)
	{
		BlendedZoneIntensity = FMath::FInterpTo(BlendedZoneIntensity, TargetIntensity, DeltaTime, 3.f / BlendTime);
	}
	else
	{
		// Steady state outside zone transitions: SetIntensity() / WindDirectionalSource responds immediately.
		BlendedZoneIntensity = -1.f;
	}
}

int32 UWindFieldSubsystem::GetNextGust(float& OutSeconds) const
{
	OutSeconds = IsGustActive() ? 0.f : TimeToNextGust;
	return NextGustIndex;
}

int32 UWindFieldSubsystem::GetReactorCount(int32& OutInRange) const
{
	OutInRange = InRangeIndices.Num();
	return Reactors.Num();
}

int64 UWindFieldSubsystem::GetMemoryFootprintBytes() const
{
	int64 Bytes = sizeof(*this);
	Bytes += Reactors.GetAllocatedSize();
	Bytes += ReactorGrid.GetAllocatedSize();
	for (const TPair<FIntPoint, TArray<int32>>& Cell : ReactorGrid)
	{
		Bytes += Cell.Value.GetAllocatedSize();
	}
	Bytes += MovableReactors.GetAllocatedSize();
	Bytes += ReactorIdToIndex.GetAllocatedSize();
	Bytes += InRangeIndices.GetAllocatedSize();
	Bytes += PreviousInRangeIndices.GetAllocatedSize();
	Bytes += Zones.GetAllocatedSize();
	Bytes += PendingSpawnedActors.GetAllocatedSize();
	return Bytes;
}

bool UWindFieldSubsystem::IsPublishingToGPU(bool& bOutHasMPC, bool& bOutHasNiagara) const
{
	bOutHasMPC = ParameterCollection != nullptr;
	bOutHasNiagara = NiagaraCollection != nullptr;
	return bOutHasMPC || bOutHasNiagara;
}

bool UWindFieldSubsystem::IsGeometryBypassed() const
{
	return bBypassGeometry || WindFieldCVars::BypassGeometry != 0;
}

bool UWindFieldSubsystem::AreFrontsBypassed() const
{
	return bBypassFronts || WindFieldCVars::BypassFronts != 0;
}

// ============================================================================ queries

FWindSample UWindFieldSubsystem::SampleWind(FVector Location) const
{
	FWindSample Sample;
	Sample.Direction = MeanDirection;
	Sample.Speed_ms = MeanSpeed_ms;
	Sample.Intensity = MeanIntensity;
	Sample.FrontGust = FrontGustAt(Location);
	return Sample;
}

FWindSample UWindFieldSubsystem::SampleWindWithShelter(FVector Location, float& OutExposure, bool bCheckRoof, const AActor* IgnoreActor) const
{
	FWindSample Sample = SampleWind(Location);
	OutExposure = 1.f;
	const UWorld* World = GetWorld();
	if (!World || IsGeometryBypassed())
	{
		return Sample;
	}
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	const ECollisionChannel Channel = Settings->ProbeTraceChannel;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(WindSampleShelter), false);
	if (IgnoreActor)
	{
		Params.AddIgnoredActor(IgnoreActor);
	}

	auto ComponentPorosity = [](const UPrimitiveComponent* Comp) -> float
	{
		if (!Comp)
		{
			return 0.f;
		}
		UPrimitiveComponent* Mut = const_cast<UPrimitiveComponent*>(Comp);
		const UWindObstacleUserData* Data = Cast<UWindObstacleUserData>(Mut->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
		if (!Data)
		{
			if (const UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(Comp))
			{
				if (UStaticMesh* Mesh = SMC->GetStaticMesh())
				{
					Data = Cast<UWindObstacleUserData>(Mesh->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
				}
			}
		}
		return Data ? FMath::Clamp(Data->Porosity, 0.f, 1.f) : 0.f;
	};

	// 1 upwind ray against MeanDirection (15 m) + optional roof ray (RoofHeight_cm).
	const FVector Upwind = (-MeanDirection).GetSafeNormal2D();
	const float Span = FMath::Max(1.f, Profile.RayLength_cm - Profile.NearDist_cm);
	float UpwindOpen = 1.f;
	if (!Upwind.IsNearlyZero())
	{
		FHitResult Hit;
		if (World->LineTraceSingleByChannel(Hit, Location, Location + Upwind * Profile.RayLength_cm, Channel, Params))
		{
			const float Raw = FMath::Clamp((Hit.Distance - Profile.NearDist_cm) / Span, 0.f, 1.f);
			UpwindOpen = FMath::Lerp(Raw, 1.f, ComponentPorosity(Hit.GetComponent()));
		}
	}

	float SkyOpen = 1.f;
	if (bCheckRoof && Profile.RoofHeight_cm > 0.f)
	{
		FHitResult RoofHit;
		if (World->LineTraceSingleByChannel(RoofHit, Location, Location + FVector(0.f, 0.f, Profile.RoofHeight_cm), Channel, Params))
		{
			const float Raw = FMath::Clamp((RoofHit.Distance - 300.f) / FMath::Max(Profile.RoofHeight_cm - 300.f, 1.f), 0.f, 1.f);
			SkyOpen = FMath::Lerp(Raw, 1.f, ComponentPorosity(RoofHit.GetComponent()));
		}
	}

	OutExposure = UpwindOpen * FMath::Lerp(FMath::Lerp(0.35f, 1.f, UpwindOpen), 1.f, SkyOpen);
	const float SpeedScale = FMath::Lerp(Profile.LeeSpeedFactor, 1.f, OutExposure);
	Sample.Speed_ms *= SpeedScale;
	Sample.Intensity *= OutExposure;
	Sample.FrontGust *= OutExposure;
	return Sample;
}

void UWindFieldSubsystem::SetListenerView(const FVector& Location, const FRotator& Rotation)
{
	ListenerViewLocation = Location;
	ListenerViewRotation = Rotation;
	ListenerViewTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
}

bool UWindFieldSubsystem::GetListenerView(FVector& OutLocation, FRotator& OutRotation) const
{
	// A Wind Listener that measured within the last half second decides; otherwise the local audio listener.
	const UWorld* World = GetWorld();
	if (World && ListenerViewTime >= 0.0 && World->GetTimeSeconds() - ListenerViewTime < 0.5)
	{
		OutLocation = ListenerViewLocation;
		OutRotation = ListenerViewRotation;
		return true;
	}
	return GetLocalAudioListenerView(OutLocation, OutRotation);
}

bool UWindFieldSubsystem::GetLocalAudioListenerView(FVector& OutLocation, FRotator& OutRotation) const
{
	// The audio listener of the local player, not the camera: it honours Audio Listener Override
	// (third-person games often hear from the character), so the probe measures where the sound is heard.
	UWorld* World = GetWorld();
	const APlayerController* PC = (World && GEngine) ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
	if (!PC)
	{
		return false;
	}
	FVector FrontDir, RightDir;
	PC->GetAudioListenerPosition(OutLocation, FrontDir, RightDir);
	OutRotation = FrontDir.Rotation();
	return true;
}

// ============================================================================ reactors

int32 UWindFieldSubsystem::RegisterMeshReactors(UPrimitiveComponent* Component)
{
	UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(Component);
	UStaticMesh* Mesh = SMC ? SMC->GetStaticMesh() : nullptr;
	const UWindReactorUserData* Data = Mesh ? Cast<UWindReactorUserData>(Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass())) : nullptr;
	if (!Data)
	{
		return 0;
	}
	const int32 Before = Reactors.Num();
	RegisterReactor(SMC, Data->Diameter_mm, Data->Radius_cm, nullptr, Data);
	return Reactors.Num() - Before;
}

void UWindFieldSubsystem::RegisterReactor(UPrimitiveComponent* Primitive, float Diameter_mm, float Radius_cm, UWindReactorComponent* Component,
	const UWindReactorUserData* Visual)
{
	if (!Primitive)
	{
		return;
	}
	if (UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(Primitive))
	{
		// Every instance is its own reactor; it glows through per-instance custom data.
		UnregisterReactor(ISM);
		if (Visual && !Visual->GlowParameter.IsNone() && Visual->GlowCustomDataIndex >= 0
			&& ISM->NumCustomDataFloats <= Visual->GlowCustomDataIndex)
		{
			ISM->SetNumCustomDataFloats(Visual->GlowCustomDataIndex + 1);
		}
		Reactors.Reserve(Reactors.Num() + ISM->GetInstanceCount());
		FDirtyISMList InitDirtyISMs;
		for (int32 i = 0; i < ISM->GetInstanceCount(); ++i)
		{
			AddReactorEntry(ISM, i, Diameter_mm, Radius_cm, Component, Visual, /*bSkipDuplicateCheck=*/ true, &InitDirtyISMs);
		}
		for (UInstancedStaticMeshComponent* DirtyISM : InitDirtyISMs)
		{
			if (DirtyISM)
			{
				DirtyISM->MarkRenderStateDirty();
			}
		}
		return;
	}
	AddReactorEntry(Primitive, INDEX_NONE, Diameter_mm, Radius_cm, Component, Visual, /*bSkipDuplicateCheck=*/ false, nullptr);
}

void UWindFieldSubsystem::AddReactorEntry(UPrimitiveComponent* Primitive, int32 InstanceIndex, float Diameter_mm, float Radius_cm,
	UWindReactorComponent* Component, const UWindReactorUserData* Visual, bool bSkipDuplicateCheck, FDirtyISMList* DirtyISMs)
{
	FWindReactorEntry* Entry = bSkipDuplicateCheck ? nullptr : Reactors.FindByPredicate([Primitive, InstanceIndex](const FWindReactorEntry& E)
	{
		return E.Primitive.Get() == Primitive && E.InstanceIndex == InstanceIndex;
	});
	if (!Entry)
	{
		Entry = &Reactors.AddDefaulted_GetRef();
		Entry->Id = NextReactorId++;
		Entry->Primitive = Primitive;
		Entry->InstanceIndex = InstanceIndex;
	}
	Entry->Component = Component;
	const float Jitter = Visual ? Visual->DiameterJitter : 0.f;
	Entry->Diameter_mm = JitteredDiameter(Diameter_mm, Jitter, InstanceIndex);
	Entry->Radius_cm = FMath::Max(50.f, Radius_cm);
	Entry->NaturalFrequency_Hz = Visual ? FMath::Clamp(Visual->NaturalFrequency_Hz, 0.f, 4000.f) : 0.f;
	Entry->LockInWidth = Visual ? FMath::Clamp(Visual->LockInWidth, 0.02f, 0.5f) : 0.15f;
	Entry->Harmonics = Visual ? FMath::Clamp(Visual->Harmonics, 1, 8) : 4;
	Entry->bMovable = Primitive->Mobility == EComponentMobility::Movable;
	Entry->Location = Primitive->GetComponentLocation();

	// Long axis of the element in world space (only the flow across it makes it sing).
	FVector LocalAxis = FVector::ZeroVector;
	const EWindReactorAxis AxisMode = Visual ? Visual->Axis : EWindReactorAxis::Auto;
	if (AxisMode == EWindReactorAxis::X) { LocalAxis = FVector::XAxisVector; }
	else if (AxisMode == EWindReactorAxis::Y) { LocalAxis = FVector::YAxisVector; }
	else if (AxisMode == EWindReactorAxis::Z) { LocalAxis = FVector::ZAxisVector; }
	else if (AxisMode == EWindReactorAxis::Auto)
	{
		const UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(Primitive);
		if (const UStaticMesh* Mesh = SMC ? SMC->GetStaticMesh() : nullptr)
		{
			const FVector Size = Mesh->GetBoundingBox().GetSize();
			float Dims[3] = { (float)Size.X, (float)Size.Y, (float)Size.Z };
			const int32 Longest = Dims[0] >= Dims[1] && Dims[0] >= Dims[2] ? 0 : (Dims[1] >= Dims[2] ? 1 : 2);
			float Second = 0.f;
			for (int32 k = 0; k < 3; ++k) { if (k != Longest) { Second = FMath::Max(Second, Dims[k]); } }
			if (Dims[Longest] > 1.5f * Second)
			{
				LocalAxis = Longest == 0 ? FVector::XAxisVector : (Longest == 1 ? FVector::YAxisVector : FVector::ZAxisVector);
			}
		}
	}
	FQuat WorldRotation = Primitive->GetComponentQuat();
	float MeshRadius = 0.f;
	if (const UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(Primitive))
	{
		if (const UStaticMesh* Mesh = SMC->GetStaticMesh())
		{
			// Farthest local corner from the pivot (handles asymmetric AABBs) so Distance(Location, Cam) > Radius_cm + BoundRadius_cm is safe.
			const FBox Box = Mesh->GetBoundingBox();
			const FVector Farthest(
				FMath::Max(FMath::Abs(Box.Min.X), FMath::Abs(Box.Max.X)),
				FMath::Max(FMath::Abs(Box.Min.Y), FMath::Abs(Box.Max.Y)),
				FMath::Max(FMath::Abs(Box.Min.Z), FMath::Abs(Box.Max.Z)));
			MeshRadius = static_cast<float>(Farthest.Size());
		}
	}
	if (InstanceIndex != INDEX_NONE)
	{
		FTransform Instance;
		const UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(Primitive);
		if (ISM && ISM->GetInstanceTransform(InstanceIndex, Instance, true))
		{
			Entry->Location = Instance.GetLocation();
			WorldRotation = Instance.GetRotation();
			const float MaxScale = static_cast<float>(Instance.GetScale3D().GetAbsMax());
			Entry->BoundRadius_cm = MeshRadius > 0.f ? (MeshRadius * MaxScale + 20.f) : 0.f;
		}
	}
	else
	{
		const float MaxScale = static_cast<float>(Primitive->GetComponentScale().GetAbsMax());
		Entry->BoundRadius_cm = MeshRadius > 0.f
			? (MeshRadius * MaxScale + 20.f)
			: static_cast<float>(Primitive->Bounds.SphereRadius + 20.f);
	}
	Entry->Axis = LocalAxis.IsZero() ? FVector::ZeroVector : WorldRotation.RotateVector(LocalAxis).GetSafeNormal();

	// Visual reaction straight from the mesh data: every marked instance glows, no Blueprint needed.
	if (Visual && !Visual->GlowParameter.IsNone())
	{
		Entry->GlowParameter = Visual->GlowParameter;
		Entry->GlowBase = Visual->GlowBase;
		Entry->GlowScale = Visual->GlowScale;
		Entry->FrontGlowWeight = Visual->FrontGlowWeight;
		Entry->LastGlow = -1.f;
		if (InstanceIndex != INDEX_NONE)
		{
			Entry->GlowCustomDataIndex = Visual->GlowCustomDataIndex;
		}
		else
		{
			UMeshComponent* Mesh = Cast<UMeshComponent>(Primitive);
			if (Mesh && !Entry->GlowMID.IsValid() && Visual->GlowMaterialSlot < Mesh->GetNumMaterials())
			{
				Entry->GlowMID = Mesh->CreateDynamicMaterialInstance(Visual->GlowMaterialSlot);
			}
		}
		ApplyReactorState(*Entry, DirtyISMs);
	}
	bReactorGridDirty = true;
}

void UWindFieldSubsystem::ApplyReactorState(FWindReactorEntry& Entry, FDirtyISMList* DirtyISMs)
{
	if (UWindReactorComponent* Comp = Entry.Component.Get())
	{
		Comp->ApplyWind(Entry.Sing, Entry.FrontGust);
	}
	if (Entry.GlowParameter.IsNone())
	{
		return;
	}
	const float Glow = Entry.GlowBase + Entry.GlowScale * FMath::Max(Entry.Sing, Entry.FrontGlowWeight * Entry.FrontGust);
	if (FMath::IsNearlyEqual(Glow, Entry.LastGlow, 0.01f))
	{
		return;
	}
	if (UMaterialInstanceDynamic* MID = Entry.GlowMID.Get())
	{
		MID->SetScalarParameterValue(Entry.GlowParameter, Glow);
		Entry.LastGlow = Glow;
	}
	else if (Entry.GlowCustomDataIndex >= 0 && Entry.InstanceIndex != INDEX_NONE)
	{
		if (UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(Entry.Primitive.Get()))
		{
			ISM->SetCustomDataValue(Entry.InstanceIndex, Entry.GlowCustomDataIndex, Glow, DirtyISMs == nullptr);
			if (DirtyISMs)
			{
				DirtyISMs->AddUnique(ISM);
			}
			Entry.LastGlow = Glow;
		}
	}
}

void UWindFieldSubsystem::UnregisterReactor(UPrimitiveComponent* Primitive)
{
	const int32 Removed = Reactors.RemoveAll([Primitive](const FWindReactorEntry& Entry)
	{
		return !Entry.Primitive.IsValid() || Entry.Primitive.Get() == Primitive;
	});
	if (Removed > 0)
	{
		ReactorIdToIndex.Reset();
		InRangeIndices.Reset();
		PreviousInRangeIndices.Reset();
		bReactorGridDirty = true;
	}
}

const FWindReactorEntry* UWindFieldSubsystem::FindReactor(int32 Id) const
{
	if (Id == 0)
	{
		return nullptr;
	}
	const int32* Index = ReactorIdToIndex.Find(Id);
	if (Index && Reactors.IsValidIndex(*Index) && Reactors[*Index].Id == Id)
	{
		return &Reactors[*Index];
	}
	return Reactors.FindByPredicate([Id](const FWindReactorEntry& E) { return E.Id == Id; });
}

float UWindFieldSubsystem::GetReactorClosestPoint(const FWindReactorEntry& Entry, const FVector& From, FVector& OutPoint) const
{
	UPrimitiveComponent* Prim = Entry.Primitive.Get();
	if (!Prim)
	{
		return -1.f;
	}
	if (Entry.InstanceIndex != INDEX_NONE)
	{
		const UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(Prim);
		if (ISM && ISM->InstanceBodies.IsValidIndex(Entry.InstanceIndex) && ISM->InstanceBodies[Entry.InstanceIndex])
		{
			float DistSq = 0.f;
			if (ISM->InstanceBodies[Entry.InstanceIndex]->GetSquaredDistanceToBody(From, DistSq, OutPoint))
			{
				return FMath::Sqrt(DistSq);
			}
		}
		OutPoint = Entry.Location; // no per-instance collision: the pivot
		return FVector::Distance(From, OutPoint);
	}
	float Dist = Prim->GetClosestPointOnCollision(From, OutPoint);
	if (Dist < 0.f)
	{
		OutPoint = Prim->GetComponentLocation();
		Dist = FVector::Distance(From, OutPoint);
	}
	return Dist;
}

void UWindFieldSubsystem::SetSingingReactors(TArrayView<const FWindSingingState> Singers)
{
	TArray<FWindSingingState, TInlineAllocator<4>> Active;
	for (const FWindSingingState& Singer : Singers)
	{
		if (Singer.ReactorId != 0 && Singer.Amount > 0.f)
		{
			Active.Add(Singer);
		}
	}

	// Silence any reactor that was singing last step and dropped out of the active set.
	for (const int32 OldId : SingingReactorIds)
	{
		const bool bStillSinging = Active.ContainsByPredicate([OldId](const FWindSingingState& S) { return S.ReactorId == OldId; });
		if (!bStillSinging)
		{
			if (const FWindReactorEntry* Old = FindReactor(OldId))
			{
				FWindReactorEntry& OldEntry = const_cast<FWindReactorEntry&>(*Old);
				if (OldEntry.Sing != 0.f)
				{
					OldEntry.Sing = 0.f;
					ApplyReactorState(OldEntry);
				}
			}
		}
	}

	SingingReactorIds.Reset();
	for (const FWindSingingState& Singer : Active)
	{
		SingingReactorIds.AddUnique(Singer.ReactorId);
		if (const FWindReactorEntry* Current = FindReactor(Singer.ReactorId))
		{
			FWindReactorEntry& Entry = const_cast<FWindReactorEntry&>(*Current);
			if (!FMath::IsNearlyEqual(Entry.Sing, Singer.Amount, 0.001f))
			{
				Entry.Sing = Singer.Amount;
				ApplyReactorState(Entry);
			}
		}
	}
}

void UWindFieldSubsystem::SetSingingReactor(int32 ReactorId, float Amount)
{
	if (ReactorId != 0 && Amount > 0.f)
	{
		const FWindSingingState One { ReactorId, Amount };
		SetSingingReactors(MakeArrayView(&One, 1));
	}
	else
	{
		SetSingingReactors({});
	}
}

float UWindFieldSubsystem::JitteredDiameter(float BaseDiameter_mm, float DiameterJitter, int32 InstanceIndex)
{
	const float ClampedBase = FMath::Clamp(BaseDiameter_mm, 0.5f, 100.f);
	if (InstanceIndex == INDEX_NONE || DiameterJitter <= 0.f)
	{
		return ClampedBase;
	}
	const float J = FMath::Clamp(DiameterJitter, 0.f, 0.3f);
	// Murmur3 32-bit finalizer on the instance index: uniform, deterministic and well-spread across adjacent indices.
	uint32 H = static_cast<uint32>(InstanceIndex) ^ 0x9E3779B9u;
	H ^= H >> 16;
	H *= 0x85EBCA6Bu;
	H ^= H >> 13;
	H *= 0xC2B2AE35u;
	H ^= H >> 16;
	const float Unit = static_cast<float>(H & 0x00FFFFFFu) / static_cast<float>(0x00FFFFFFu); // 0..1
	const float Factor = 1.f + (Unit * 2.f - 1.f) * J;
	return FMath::Clamp(ClampedBase * Factor, 0.5f, 100.f);
}

float UWindFieldSubsystem::CrossFlowFactor(const FVector& Axis, const FVector& WindDirection)
{
	if (Axis.IsNearlyZero())
	{
		return 1.f;
	}
	const FVector Flow = FVector(WindDirection.X, WindDirection.Y, 0.f).GetSafeNormal();
	const float Along = FVector::DotProduct(Axis, Flow);
	return FMath::Sqrt(FMath::Max(0.f, 1.f - Along * Along));
}

FIntPoint UWindFieldSubsystem::GridCellOf(const FVector& Location) const
{
	return FIntPoint(FMath::FloorToInt(Location.X / ReactorGridCell_cm), FMath::FloorToInt(Location.Y / ReactorGridCell_cm));
}

void UWindFieldSubsystem::RebuildReactorGrid()
{
	Reactors.RemoveAll([](const FWindReactorEntry& Entry) { return !Entry.Primitive.IsValid(); });
	ReactorGrid.Reset();
	MovableReactors.Reset();
	ReactorIdToIndex.Reset();
	InRangeIndices.Reset();
	PreviousInRangeIndices.Reset();
	MaxStaticBoundRadius_cm = 0.f;
	for (int32 i = 0; i < Reactors.Num(); ++i)
	{
		const FWindReactorEntry& Entry = Reactors[i];
		ReactorIdToIndex.Add(Entry.Id, i);
		if (Entry.bMovable)
		{
			MovableReactors.Add(i);
		}
		else
		{
			ReactorGrid.FindOrAdd(GridCellOf(Entry.Location)).Add(i);
			MaxStaticBoundRadius_cm = FMath::Max(MaxStaticBoundRadius_cm, Entry.BoundRadius_cm);
		}
		if (Entry.bInRange)
		{
			InRangeIndices.Add(i);
		}
	}
	bReactorGridDirty = false;
	WarmUpReactorQueries();
}

int32 UWindFieldSubsystem::WarmUpReactorQueries() const
{
	TSet<const UObject*> Warmed;
	const UPrimitiveComponent* Previous = nullptr;
	for (const FWindReactorEntry& Entry : Reactors)
	{
		const UPrimitiveComponent* Prim = Entry.Primitive.Get();
		if (!Prim || Prim == Previous)
		{
			continue; // gone, or the next instance of the same instanced mesh
		}
		Previous = Prim;
		const UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(Prim);
		const UObject* Shape = SMC ? static_cast<const UObject*>(SMC->GetStaticMesh()) : nullptr;
		bool bAlreadyWarm = false;
		Warmed.Add(Shape ? Shape : static_cast<const UObject*>(Prim->GetClass()), &bAlreadyWarm);
		if (!bAlreadyWarm)
		{
			// From outside the mesh, as the listener asks: a point inside would take the short way out.
			FVector Point;
			GetReactorClosestPoint(Entry, Entry.Location + FVector(Entry.BoundRadius_cm + 100.f, 0.f, 0.f), Point);
		}
	}
	return Warmed.Num();
}

void UWindFieldSubsystem::ScanLevel(ULevel* Level)
{
	if (!Level)
	{
		return;
	}
	for (AActor* Actor : Level->Actors)
	{
		if (!IsValid(Actor) || Actor->FindComponentByClass<UWindReactorComponent>())
		{
			continue; // the component registers itself with its own overrides
		}
		// Includes instanced meshes: foliage (InstancedFoliageActor), PCG actors, hand-made ISM / HISM.
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
		for (UStaticMeshComponent* SMC : Meshes)
		{
			RegisterMeshReactors(SMC);
		}
	}
}

void UWindFieldSubsystem::HandleLevelAdded(ULevel* Level, UWorld* World)
{
	if (World != GetWorld() || !World->HasBegunPlay())
	{
		return;
	}
	if (!WindSource.IsValid())
	{
		FindWindSource();
	}
	if (GetDefault<UWindFieldSettings>()->bAutoRegisterMeshReactors)
	{
		ScanLevel(Level);
	}
}

void UWindFieldSubsystem::HandleLevelRemoved(ULevel* Level, UWorld* World)
{
	if (World != GetWorld())
	{
		return;
	}
	Reactors.RemoveAll([Level](const FWindReactorEntry& Entry)
	{
		const UPrimitiveComponent* Prim = Entry.Primitive.Get();
		return !Prim || !Level || Prim->GetComponentLevel() == Level;
	});
	ReactorIdToIndex.Reset();
	InRangeIndices.Reset();
	PreviousInRangeIndices.Reset();
	bReactorGridDirty = true;
}

void UWindFieldSubsystem::HandleActorSpawned(AActor* Actor)
{
	if (!IsValid(Actor) || !GetDefault<UWindFieldSettings>()->bAutoRegisterMeshReactors)
	{
		return;
	}
	const UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay())
	{
		return;
	}
	// Defer to next tick so FinishSpawning, Construction Script, and runtime PCG/ISM population have completed.
	PendingSpawnedActors.Add(Actor);
}

// ============================================================================ tick

TStatId UWindFieldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UWindFieldSubsystem, STATGROUP_WindField);
}

void UWindFieldSubsystem::Tick(float DeltaTime)
{
	SCOPE_CYCLE_COUNTER(STAT_WindField_Tick);

	StepAccumulator += DeltaTime;
	if (StepAccumulator < Profile.FrontInterval_s)
	{
		CostMeter.AddFrame(0.0, DeltaTime);
		return;
	}
	const uint64 TickStartCycles = FPlatformTime::Cycles64();
	const float Step = StepAccumulator;
	StepAccumulator = 0.f;

	if (!PendingSpawnedActors.IsEmpty())
	{
		TArray<TWeakObjectPtr<AActor>> Batch = MoveTemp(PendingSpawnedActors);
		PendingSpawnedActors.Reset();
		for (const TWeakObjectPtr<AActor>& WeakActor : Batch)
		{
			AActor* Actor = WeakActor.Get();
			if (!IsValid(Actor) || Actor->FindComponentByClass<UWindReactorComponent>())
			{
				continue;
			}
			TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
			for (UStaticMeshComponent* SMC : Meshes)
			{
				if (UStaticMesh* Mesh = SMC ? SMC->GetStaticMesh() : nullptr)
				{
					if (Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()))
					{
						RegisterMeshReactors(SMC);
					}
				}
			}
		}
	}

	UpdateZone(Step);
	UpdateMixDucking(Step);
	UpdateMeanWind();
	StepFront(Step);
	UpdateGustEnvelope();
	UpdateReactors();
	UpdateFrontAudio();
	PublishParameterCollection();
	LastTickTime_ms = static_cast<float>(FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - TickStartCycles));
	CostMeter.AddFrame(LastTickTime_ms, DeltaTime);

#if !UE_BUILD_SHIPPING
	if (WindFieldCVars::Debug > 0)
	{
		DrawDebug(Step + 0.02f);
	}
#endif
}

void UWindFieldSubsystem::UpdateMeanWind()
{
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	const FVector ProfileDir = DirectionFromYaw(Profile.BaseYaw_deg);

	FVector Dir = ProfileDir;
	const AWindZone* Zone = ActiveZone.Get();
	const bool bZoneOverridesIntensity = Zone && Zone->bOverrideIntensity;
	const float RawGameOrZone = bZoneOverridesIntensity ? Zone->Intensity : GameIntensity;
	const float GameOrZone = BlendedZoneIntensity >= 0.f ? BlendedZoneIntensity : RawGameOrZone;
	float Intensity = GameOrZone;
	float Speed = -1.f;
	ProviderKind = EWindProviderKind::Default;

	UObject* Provider = CustomProvider.Get();
	FVector ProvidedDir = FVector::ZeroVector;
	float ProvidedSpeed = -1.f;
	float ProvidedIntensity = GameOrZone;
	if (Provider && IWindProvider::Execute_GetWind(Provider, ProvidedDir, ProvidedSpeed, ProvidedIntensity))
	{
		ProviderKind = EWindProviderKind::Custom;
		Dir = FlatDirection(ProvidedDir, ProfileDir);
		Intensity = FMath::Clamp(ProvidedIntensity, 0.f, 1.f);
		Speed = ProvidedSpeed;
	}
	else if (const AWindDirectionalSource* Source = WindSource.Get())
	{
		if (const UWindDirectionalSourceComponent* Comp = Source->GetComponent())
		{
			ProviderKind = EWindProviderKind::WindDirectionalSource;
			Dir = FlatDirection(Comp->GetForwardVector(), ProfileDir);
			if (Settings->WindSourceUsage == EWindSourceUsage::DirectionAndStrength && !bZoneOverridesIntensity && BlendedZoneIntensity < 0.f)
			{
				Intensity = FMath::Clamp(Comp->Strength * Settings->WindSourceStrengthScale, 0.f, 1.f);
			}
		}
	}

	MeanDirection = Dir;
	MeanIntensity = Intensity;
	MeanSpeed_ms = Speed > 0.f ? Speed : FMath::Lerp(Profile.WindMin_ms, Profile.WindMax_ms, Intensity);
}

void UWindFieldSubsystem::PrepareNextGust()
{
	const FWindGustDraw Draw = DrawGust(Seed, NextGustIndex, Profile);
	PendingYawOffset = Draw.YawOffset_deg;
	PendingStrength = Draw.Strength;
	PendingLateralOffsetNorm = Draw.LateralOffsetNorm;
	TimeToNextGust = Draw.Pause_s * FMath::Lerp(1.6f, 0.7f, MeanIntensity);
}

FWindGustDraw UWindFieldSubsystem::DrawGust(int32 InSeed, int32 Index, const FWindProfileRow& InProfile)
{
	// One stream per gust index: the sequence of gusts depends only on the seed, not on timing.
	FRandomStream Stream(static_cast<int32>(HashCombine(GetTypeHash(InSeed), GetTypeHash(Index))));
	FWindGustDraw Draw;
	const float Min = InProfile.IntervalMin_s;
	const float Max = FMath::Max(InProfile.IntervalMin_s, InProfile.IntervalMax_s);
	const float Iu = InProfile.TurbulenceIntensity;
	if (Iu <= 0.f)
	{
		// Legacy: uniform draws.
		Draw.Pause_s = Stream.FRandRange(Min, Max);
		Draw.YawOffset_deg = Stream.FRandRange(-InProfile.YawJitter_deg, InProfile.YawJitter_deg);
		Draw.Strength = Stream.FRandRange(InProfile.StrengthMin, 1.f);
		Draw.LateralOffsetNorm = Stream.FRandRange(-0.5f, 0.5f);
		return Draw;
	}
	auto Gaussian = [&Stream]()
	{
		// Box-Muller: one standard normal value from two uniforms.
		const float U1 = FMath::Max(Stream.FRand(), 1e-6f);
		const float U2 = Stream.FRand();
		return FMath::Sqrt(-2.f * FMath::Loge(U1)) * FMath::Cos(2.f * PI * U2);
	};
	// Gusts arrive as a Poisson process: exponential pauses around the mean, clamped to keep a game pace.
	const float Mean = 0.5f * (Min + Max);
	Draw.Pause_s = FMath::Clamp(-Mean * FMath::Loge(FMath::Max(1.f - Stream.FRand(), 1e-6f)), 0.3f * Min, 2.5f * Max);
	// Gust excess = peak factor x turbulence intensity; strength 1 = an excess of 0.6 (g = 3 at Iu = 0.2).
	const float PeakFactor = FMath::Clamp(3.f + 0.6f * Gaussian(), 1.f, 5.f);
	Draw.Strength = FMath::Clamp(PeakFactor * Iu / 0.6f, 0.15f, 1.6f);
	// Direction wanders with the lateral turbulence: sigma_theta = atan(sigma_v / U), sigma_v ~ 0.75 sigma_u.
	const float SigmaYaw = FMath::RadiansToDegrees(FMath::Atan(0.75f * Iu));
	Draw.YawOffset_deg = FMath::Clamp(SigmaYaw * Gaussian(), -InProfile.YawJitter_deg, InProfile.YawJitter_deg);
	// Drawn AFTER Pause/Strength/Yaw so existing draws stay bit-identical to pre-Stage-C.
	Draw.LateralOffsetNorm = FMath::Clamp(0.5f * Gaussian(), -1.f, 1.f);
	return Draw;
}

float UWindFieldSubsystem::IntegralLengthScale_m(float Height_m, float Roughness_m)
{
	// EN 1991-1-4 Eq. B.1: L(z) = L_t * (z / z_t)^alpha, L_t = 300 m, z_t = 200 m, alpha = 0.67 + 0.05 ln(z0).
	const float Z0 = Roughness_m > 0.f ? FMath::Clamp(Roughness_m, 0.0002f, 5.f) : 0.03f;
	const float Alpha = 0.67f + 0.05f * FMath::Loge(Z0);
	const float Z = FMath::Max(Height_m, 1.f);
	return 300.f * FMath::Pow(Z / 200.f, Alpha);
}

namespace WindSpectrumPrivate
{
	void BuildModes(int32 InSeed, float MeanSpeed_ms, float TurbulenceIntensity, float LengthScale_m,
		float* OutFreqHz, float* OutAmpMs, float* OutPhaseRad)
	{
		constexpr int32 N = UWindFieldSubsystem::TurbulenceModeCount;
		if (TurbulenceIntensity <= 0.f || MeanSpeed_ms <= KINDA_SMALL_NUMBER)
		{
			for (int32 k = 0; k < N; ++k)
			{
				OutFreqHz[k] = 0.f;
				OutAmpMs[k] = 0.f;
				OutPhaseRad[k] = 0.f;
			}
			return;
		}
		const float U = FMath::Max(MeanSpeed_ms, 0.5f);
		const float Lu = FMath::Max(LengthScale_m, 1.f);
		const float T = Lu / U;
		// Log-spaced reduced frequency band n = f * T: keeps f_max <= 8 Hz (below 20 Hz Nyquist) while covering the -5/3 tail.
		constexpr float NLo = 0.01f;
		const float NHi = FMath::Clamp(8.0f * T, NLo * 2.f, 8.0f);
		const float Ratio = FMath::Pow(NHi / NLo, 1.f / static_cast<float>(N));

		float Weights[N] = {};
		double WeightSum = 0.0;
		for (int32 k = 0; k < N; ++k)
		{
			const float E0 = NLo * FMath::Pow(Ratio, static_cast<float>(k));
			const float E1 = E0 * Ratio;
			const float NK = FMath::Sqrt(E0 * E1);
			const float FK = NK / T;
			const float DfK = (E1 - E0) / T;
			// von Karman longitudinal PSD: S(f) / sigma^2 = 4 * T / (1 + 70.8 * (f * T)^2)^(5/6).
			const float S = 4.f * T / FMath::Pow(1.f + 70.8f * NK * NK, 5.f / 6.f);
			const float W = S * DfK;
			OutFreqHz[k] = FK;
			Weights[k] = W;
			WeightSum += W;

			FRandomStream Stream(static_cast<int32>(HashCombine(GetTypeHash(InSeed ^ 0x5A3C9E17), GetTypeHash(k))));
			OutPhaseRad[k] = Stream.FRand() * UE_TWO_PI;
		}

		const float Sigma_ms = TurbulenceIntensity * U;
		const float InvWSum = WeightSum > 1e-12 ? static_cast<float>(1.0 / WeightSum) : 0.f;
		for (int32 k = 0; k < N; ++k)
		{
			OutAmpMs[k] = Sigma_ms * FMath::Sqrt(2.f * Weights[k] * InvWSum);
		}
	}
}

void UWindFieldSubsystem::FTurbulenceSpectrumCache::EnsureBuilt(int32 InSeed, float InSpeed_ms, float InIu, float InLengthScale_m)
{
	if (bValid && Seed == InSeed
		&& FMath::IsNearlyEqual(Speed_ms, InSpeed_ms, 1e-3f)
		&& FMath::IsNearlyEqual(TurbulenceIntensity, InIu, 1e-4f)
		&& FMath::IsNearlyEqual(LengthScale_m, InLengthScale_m, 1e-2f))
	{
		return;
	}
	Seed = InSeed;
	Speed_ms = InSpeed_ms;
	TurbulenceIntensity = InIu;
	LengthScale_m = InLengthScale_m;
	WindSpectrumPrivate::BuildModes(InSeed, InSpeed_ms, InIu, InLengthScale_m, FreqHz, AmpMs, PhaseRad);
	bValid = true;
}

float UWindFieldSubsystem::FTurbulenceSpectrumCache::Evaluate_ms(float Time_s) const
{
	double Sum = 0.0;
	for (int32 k = 0; k < TurbulenceModeCount; ++k)
	{
		if (AmpMs[k] > 0.f)
		{
			Sum += static_cast<double>(AmpMs[k]) * FMath::Cos(UE_TWO_PI * FreqHz[k] * Time_s + PhaseRad[k]);
		}
	}
	return static_cast<float>(Sum);
}

float UWindFieldSubsystem::SampleTurbulence_ms(int32 InSeed, float Time_s, float MeanSpeed_ms, float TurbulenceIntensity, float LengthScale_m)
{
	float FreqHz[TurbulenceModeCount];
	float AmpMs[TurbulenceModeCount];
	float PhaseRad[TurbulenceModeCount];
	WindSpectrumPrivate::BuildModes(InSeed, MeanSpeed_ms, TurbulenceIntensity, LengthScale_m, FreqHz, AmpMs, PhaseRad);
	double Sum = 0.0;
	for (int32 k = 0; k < TurbulenceModeCount; ++k)
	{
		if (AmpMs[k] > 0.f)
		{
			Sum += static_cast<double>(AmpMs[k]) * FMath::Cos(UE_TWO_PI * FreqHz[k] * Time_s + PhaseRad[k]);
		}
	}
	return static_cast<float>(Sum);
}

float UWindFieldSubsystem::ComputeGustEnvelope(int32 InSeed, float Time_s, const FWindProfileRow& InProfile, float MeanSpeed_ms, float FrontGustAtListener)
{
	const float Lu = IntegralLengthScale_m(InProfile.ReferenceHeight_m, InProfile.RoughnessLength_m);
	const float U = FMath::Max(MeanSpeed_ms, 0.5f);
	const float URel = SampleTurbulence_ms(InSeed, Time_s, U, InProfile.TurbulenceIntensity, Lu) / U;
	return FMath::Clamp(0.35f + 0.5f * URel + 0.65f * FMath::Max(FrontGustAtListener, 0.f), 0.f, 1.f);
}

void UWindFieldSubsystem::UpdateGustEnvelope()
{
	const float Lu = IntegralLengthScale_m(Profile.ReferenceHeight_m, Profile.RoughnessLength_m);
	const float U = FMath::Max(MeanSpeed_ms, 0.5f);
	SpectrumCache.EnsureBuilt(Seed, U, Profile.TurbulenceIntensity, Lu);
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	const float Elapsed_s = static_cast<float>(FMath::Max(0.0, Now - SeedStartTime));
	const float URel = SpectrumCache.Evaluate_ms(Elapsed_s) / U;

	float FrontAtListener = 0.f;
	if (!AreFrontsBypassed())
	{
		FVector ListenerLoc;
		FRotator ListenerRot;
		if (GetListenerView(ListenerLoc, ListenerRot))
		{
			FrontAtListener = FrontGustAt(ListenerLoc);
			if (FrontAtListener > 0.25f && (Now - LastGustHitTime) >= 2.0)
			{
				LastGustHitTime = Now;
				OnGustHitListener.Broadcast(FrontAtListener);
			}
		}
	}
	GustEnvelope = FMath::Clamp(0.35f + 0.5f * URel + 0.65f * FrontAtListener, 0.f, 1.f);
}

const FWindFront& UWindFieldSubsystem::DominantFront() const
{
	if (Fronts[0].bActive && Fronts[1].bActive)
	{
		return Fronts[1].Amplitude > Fronts[0].Amplitude ? Fronts[1] : Fronts[0];
	}
	if (Fronts[1].bActive)
	{
		return Fronts[1];
	}
	return Fronts[0];
}

void UWindFieldSubsystem::StartGust()
{
	FVector ListenerLoc = FVector::ZeroVector;
	FRotator ListenerRot;
	GetListenerView(ListenerLoc, ListenerRot);

	// Pick an inactive slot; if both slots are active, recycle the weaker / further-downwind slot.
	int32 Slot = 0;
	if (!Fronts[0].bActive)
	{
		Slot = 0;
	}
	else if (!Fronts[1].bActive)
	{
		Slot = 1;
	}
	else
	{
		Slot = (Fronts[0].Position_cm > Fronts[1].Position_cm) ? 0 : 1;
		EndGust(Slot);
	}

	FWindFront& F = Fronts[Slot];
	F.bActive = true;
	F.Index = NextGustIndex;
	F.Yaw_deg = YawFromDirection(MeanDirection) + PendingYawOffset;
	F.Direction = DirectionFromYaw(F.Yaw_deg);
	F.Origin = FVector(ListenerLoc.X, ListenerLoc.Y, 0.f);
	F.Position_cm = -Profile.Span_cm;
	// Soft-bounded to 0..1 to honour the Wind.FrontGust / EdgeFront / FrontStrength contract even in Storm.
	const float RawStrength = PendingStrength * FMath::Lerp(0.4f, 1.0f, MeanIntensity);
	F.Strength = FMath::Clamp(RawStrength / (1.f + 0.35f * FMath::Max(0.f, RawStrength - 0.7f)), 0.f, 1.f);
	F.Speed_cms = MeanSpeed_ms * 100.f * Profile.SpeedScale;
	F.LeadWidth_cm = Profile.LeadWidth_cm;
	F.TailWidth_cm = Profile.TailWidth_cm;
	if (Profile.GustDuration_s > 0.f)
	{
		// A gust lasts GustDuration_s where it passes: in space it is U x duration long, so stronger wind = longer gusts.
		const float Length_cm = F.Speed_cms * Profile.GustDuration_s;
		F.LeadWidth_cm = FMath::Max(Profile.LeadWidth_cm, 0.25f * Length_cm);
		F.TailWidth_cm = FMath::Max(Profile.TailWidth_cm, 0.75f * Length_cm);
	}
	const float TotalLength_cm = F.LeadWidth_cm + F.TailWidth_cm;
	if (Profile.FrontWidthFactor > 0.f)
	{
		F.HalfWidth_cm = FMath::Max(100.f, 0.5f * Profile.FrontWidthFactor * TotalLength_cm);
		F.LateralOffset_cm = PendingLateralOffsetNorm * 0.45f * Profile.Span_cm;
	}
	else
	{
		F.HalfWidth_cm = 0.f;
		F.LateralOffset_cm = 0.f;
	}

	FWindGustRecord Record;
	Record.Index = NextGustIndex;
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	Record.Interval_s = LastGustStartTime >= 0.0 ? static_cast<float>(Now - LastGustStartTime) : 0.f;
	Record.YawOffset_deg = PendingYawOffset;
	Record.Strength = PendingStrength;
	Record.Length_m = TotalLength_cm / 100.f;
	Record.Width_m = (2.f * F.HalfWidth_cm) / 100.f;
	Record.LateralOffset_m = F.LateralOffset_cm / 100.f;
	LastGustStartTime = Now;
	RecentGusts.Add(Record);
	if (RecentGusts.Num() > 8)
	{
		RecentGusts.RemoveAt(0);
	}
	F.Amplitude = 0.f;

	if (FrontSound)
	{
		if (!FrontAudio)
		{
			FrontAudio = UGameplayStatics::SpawnSoundAtLocation(this, FrontSound, ListenerLoc, FRotator::ZeroRotator,
				1.f, 1.f, 0.f, FrontAttenuation, nullptr, /*bAutoDestroy*/ false);
		}
		if (FrontAudio)
		{
			if (FrontAudio->IsPlaying())
			{
				// Seamlessly cancel any FadeOut without hard Stop() truncation click.
				FrontAudio->AdjustVolume(0.05f, 1.f);
			}
			else
			{
				FrontAudio->SetFloatParameter(WindFieldInterface::Inputs::FrontStrength, 0.f);
				FrontAudio->Play();
			}
		}
	}

	++NextGustIndex;
	PrepareNextGust();
	OnGustStarted.Broadcast(F.Index);
}

void UWindFieldSubsystem::EndGust(int32 Slot)
{
	if (Slot < 0 || Slot >= MaxActiveFronts || !Fronts[Slot].bActive)
	{
		return;
	}
	const int32 EndedIndex = Fronts[Slot].Index;
	Fronts[Slot].bActive = false;
	Fronts[Slot].Amplitude = 0.f;

	if (!IsGustActive())
	{
		if (FrontAudio && FrontAudio->IsPlaying())
		{
			FrontAudio->FadeOut(1.f, 0.f);
		}
		UpdateReactors(); // everything back to 0
	}
	OnGustEnded.Broadcast(EndedIndex);
}

void UWindFieldSubsystem::EndAllGusts()
{
	for (int32 Slot = 0; Slot < MaxActiveFronts; ++Slot)
	{
		EndGust(Slot);
	}
}

void UWindFieldSubsystem::StepFront(float DeltaTime)
{
	if (AreFrontsBypassed())
	{
		if (IsGustActive())
		{
			EndAllGusts();
		}
		return;
	}

	if (!IsGustActive())
	{
		TimeToNextGust -= DeltaTime;
		if (TimeToNextGust <= 0.f)
		{
			StartGust();
		}
		return;
	}

	for (int32 Slot = 0; Slot < MaxActiveFronts; ++Slot)
	{
		FWindFront& F = Fronts[Slot];
		if (!F.bActive)
		{
			continue;
		}
		F.Position_cm += F.Speed_cms * DeltaTime;
		if (F.Position_cm > Profile.Span_cm)
		{
			EndGust(Slot);
			continue;
		}
		// Fade in over the first FadeDist, fade out by the distance left to the end of the path.
		const float Ramp = FMath::Clamp(FMath::Min(F.Position_cm + Profile.Span_cm, Profile.Span_cm - F.Position_cm) / Profile.FadeDist_cm, 0.f, 1.f);
		F.Amplitude = F.Strength * Ramp;
	}
}

void UWindFieldSubsystem::UpdateReactors()
{
	if (bReactorGridDirty)
	{
		RebuildReactorGrid();
	}
	FVector ListenerLoc;
	FRotator ListenerRot;
	const bool bHasListener = GetListenerView(ListenerLoc, ListenerRot);
	const float Cull = GetDefault<UWindFieldSettings>()->ReactorCullDistance_cm;

	// Who was in range last step is cleared here and set again below; whoever stays false has left the range.
	Swap(PreviousInRangeIndices, InRangeIndices);
	InRangeIndices.Reset();
	for (const int32 Index : PreviousInRangeIndices)
	{
		if (Reactors.IsValidIndex(Index))
		{
			Reactors[Index].bInRange = false;
		}
	}

	auto Consider = [&](int32 Index)
	{
		FWindReactorEntry& Entry = Reactors[Index];
		if (!Entry.Primitive.IsValid())
		{
			bReactorGridDirty = true;
			return;
		}
		if (FVector::DistSquared(Entry.Location, ListenerLoc) <= FMath::Square(Cull + Entry.BoundRadius_cm))
		{
			Entry.bInRange = true;
			InRangeIndices.Add(Index);
		}
	};
	if (bHasListener)
	{
		const FIntPoint Center = GridCellOf(ListenerLoc);
		const int32 Radius = FMath::CeilToInt((Cull + MaxStaticBoundRadius_cm) / ReactorGridCell_cm);
		for (int32 DX = -Radius; DX <= Radius; ++DX)
		{
			for (int32 DY = -Radius; DY <= Radius; ++DY)
			{
				if (const TArray<int32>* Bucket = ReactorGrid.Find(Center + FIntPoint(DX, DY)))
				{
					for (const int32 Index : *Bucket)
					{
						Consider(Index);
					}
				}
			}
		}
		for (const int32 Index : MovableReactors)
		{
			FWindReactorEntry& Entry = Reactors[Index];
			if (const UPrimitiveComponent* Prim = Entry.Primitive.Get())
			{
				FTransform Instance;
				const UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(Prim);
				Entry.Location = (ISM && Entry.InstanceIndex != INDEX_NONE && ISM->GetInstanceTransform(Entry.InstanceIndex, Instance, true))
					? Instance.GetLocation() : Prim->GetComponentLocation();
			}
			Consider(Index);
		}
	}

	FDirtyISMList DirtyISMs;
	for (const int32 Index : PreviousInRangeIndices)
	{
		if (!Reactors.IsValidIndex(Index))
		{
			continue;
		}
		FWindReactorEntry& Entry = Reactors[Index];
		if (!Entry.bInRange && Entry.FrontGust != 0.f)
		{
			Entry.FrontGust = 0.f;
			ApplyReactorState(Entry, &DirtyISMs);
		}
	}
	for (const int32 Index : InRangeIndices)
	{
		FWindReactorEntry& Entry = Reactors[Index];
		const float NewGust = FrontGustAt(Entry.Location);
		if (!FMath::IsNearlyEqual(NewGust, Entry.FrontGust, 0.005f) || (NewGust == 0.f && Entry.FrontGust != 0.f))
		{
			Entry.FrontGust = NewGust;
			ApplyReactorState(Entry, &DirtyISMs);
		}
	}
	for (UInstancedStaticMeshComponent* ISM : DirtyISMs)
	{
		if (ISM)
		{
			ISM->MarkRenderStateDirty();
		}
	}

	SET_DWORD_STAT(STAT_WindField_Reactors, Reactors.Num());
	SET_DWORD_STAT(STAT_WindField_ReactorsInRange, InRangeIndices.Num());
}

void UWindFieldSubsystem::UpdateFrontAudio()
{
	const FWindFront& F = DominantFront();
	if (!FrontAudio || !F.bActive)
	{
		return;
	}
	FVector ListenerLoc;
	FRotator ListenerRot;
	if (!GetListenerView(ListenerLoc, ListenerRot))
	{
		return;
	}

	// The point of the dominant front nearest to the listener: upwind before arrival, overhead on arrival,
	// downwind after. Lateral offset tracks the finite gust band; FrontStrength fades outside the band.
	const float ListenerAlong = F.Along(ListenerLoc);
	const float ListenerCross = F.Cross(ListenerLoc);
	const float AlongOffset = FMath::Clamp(F.Position_cm - ListenerAlong, -Profile.ApproachMax_cm, Profile.ApproachMax_cm);
	float LatFactor = 1.f;
	float CrossOffset = 0.f;
	if (F.HalfWidth_cm > 0.f)
	{
		const float C = (ListenerCross - F.LateralOffset_cm) / F.HalfWidth_cm;
		LatFactor = FMath::Exp(-C * C);
		CrossOffset = FMath::Clamp(F.LateralOffset_cm - ListenerCross, -Profile.ApproachMax_cm, Profile.ApproachMax_cm);
	}
	const FVector Point = ListenerLoc + F.Direction * AlongOffset + F.Right() * CrossOffset + FVector(0.f, 0.f, Profile.Height_cm);
	const float Cover = ListenerExposure <= KINDA_SMALL_NUMBER ? 0.f : FMath::Lerp(0.3f, 1.f, ListenerExposure);

	FrontAudio->SetWorldLocation(Point);
	FrontAudio->SetFloatParameter(WindFieldInterface::Inputs::FrontStrength, FMath::Clamp(F.Amplitude * Cover * LatFactor * MixAttenuation, 0.f, 1.f));
}

void UWindFieldSubsystem::PublishParameterCollection()
{
	const FWindFront& F = DominantFront();
	const float LatOffset = F.bActive ? F.LateralOffset_cm : 0.f;
	const float LatHalfW = F.bActive ? F.HalfWidth_cm : 0.f;
#if WITH_WINDFIELD_NIAGARA
	if (NiagaraCollection)
	{
		if (UNiagaraParameterCollectionInstance* NPC = UNiagaraFunctionLibrary::GetNiagaraParameterCollection(GetWorld(), NiagaraCollection))
		{
			NPC->SetVector4Parameter(NAME_WindDirSpeed.ToString(), FVector4(MeanDirection.X, MeanDirection.Y, MeanSpeed_ms, MeanIntensity));
			NPC->SetVector4Parameter(NAME_WindFront.ToString(),
				FVector4(F.Origin.X, F.Origin.Y, F.Position_cm, F.bActive ? F.Amplitude : 0.f));
			NPC->SetVector4Parameter(NAME_WindFrontShape.ToString(),
				FVector4(F.Direction.X, F.Direction.Y, F.LeadWidth_cm, F.TailWidth_cm));
			NPC->SetVector4Parameter(NAME_WindFrontLateral.ToString(), FVector4(LatOffset, LatHalfW, GustEnvelope, ListenerExposure));
			NPC->SetFloatParameter(NAME_WindGustEnvelope.ToString(), GustEnvelope);
		}
	}
#endif
	if (!ParameterCollection)
	{
		return;
	}
	UWorld* World = GetWorld();
	UKismetMaterialLibrary::SetVectorParameterValue(World, ParameterCollection, NAME_WindDirSpeed,
		FLinearColor(MeanDirection.X, MeanDirection.Y, MeanSpeed_ms, MeanIntensity));
	UKismetMaterialLibrary::SetVectorParameterValue(World, ParameterCollection, NAME_WindFront,
		FLinearColor(F.Origin.X, F.Origin.Y, F.Position_cm, F.bActive ? F.Amplitude : 0.f));
	UKismetMaterialLibrary::SetVectorParameterValue(World, ParameterCollection, NAME_WindFrontShape,
		FLinearColor(F.Direction.X, F.Direction.Y, F.LeadWidth_cm, F.TailWidth_cm));
	UKismetMaterialLibrary::SetVectorParameterValue(World, ParameterCollection, NAME_WindFrontLateral,
		FLinearColor(LatOffset, LatHalfW, GustEnvelope, ListenerExposure));
	UKismetMaterialLibrary::SetScalarParameterValue(World, ParameterCollection, NAME_WindGustEnvelope, GustEnvelope);
}

// ============================================================================ debug

void UWindFieldSubsystem::DrawDebug(float Duration) const
{
#if !UE_BUILD_SHIPPING
	static const TCHAR* ProviderNames[] = { TEXT("default"), TEXT("WindDirectionalSource"), TEXT("custom") };
	const TCHAR* ProviderName = ProviderNames[FMath::Clamp(static_cast<int32>(ProviderKind), 0, 2)];

	FVector ListenerLoc;
	FRotator ListenerRot;
	const bool bHasListener = GetListenerView(ListenerLoc, ListenerRot);
	const FWindFront& F = DominantFront();

	if (GEngine)
	{
		const FString WidthStr = F.HalfWidth_cm > 0.f
			? FString::Printf(TEXT("w %.0fm off %+.0fm"), (2.f * F.HalfWidth_cm) / 100.f, F.LateralOffset_cm / 100.f)
			: TEXT("w inf");
		const FString Text = F.bActive
			? FString::Printf(TEXT("FRONT #%d  %.1f m  yaw %.0f  %s  A %.2f  you %.2f  env %.2f  |  U %.1f m/s  I %.2f  (%s)"),
				F.Index, F.Position_cm / 100.f, F.Yaw_deg, *WidthStr, F.Amplitude,
				bHasListener ? FrontGustAt(ListenerLoc) : 0.f, GustEnvelope, MeanSpeed_ms, MeanIntensity, ProviderName)
			: FString::Printf(TEXT("FRONT next #%d in %.1f s%s  env %.2f  |  U %.1f m/s  I %.2f  (%s)  reactors %d"),
				NextGustIndex, TimeToNextGust, AreFrontsBypassed() ? TEXT(" [BYPASS]") : TEXT(""), GustEnvelope,
				MeanSpeed_ms, MeanIntensity, ProviderName, Reactors.Num());
		GEngine->AddOnScreenDebugMessage(static_cast<uint64>(0x57494E44), Duration, FColor(80, 230, 255), Text);
	}

	if (WindFieldCVars::Debug < 2 || !F.bActive)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const float Z = bHasListener ? ListenerLoc.Z - 100.f : 50.f;
	const FVector Right = F.Right();
	const float HalfW = F.HalfWidth_cm > 0.f ? F.HalfWidth_cm : 4000.f;
	const FVector BandCenter = F.Origin + F.Direction * F.Position_cm + Right * F.LateralOffset_cm + FVector(0.f, 0.f, Z);
	const FVector Side = Right * HalfW;
	const FColor Cyan(80, 230, 255);
	const FColor BandTint(45, 165, 200);
	DrawDebugLine(World, BandCenter - Side, BandCenter + Side, Cyan, false, Duration, 0, 8.f);
	DrawDebugDirectionalArrow(World, BandCenter, BandCenter + F.Direction * 600.f, 200.f, Cyan, false, Duration, 0, 4.f);
	if (F.HalfWidth_cm > 0.f)
	{
		const FVector LeadEdge = F.Direction * F.LeadWidth_cm;
		const FVector TailEdge = -F.Direction * F.TailWidth_cm;
		const FVector FL = BandCenter + LeadEdge - Side;
		const FVector FR = BandCenter + LeadEdge + Side;
		const FVector BL = BandCenter + TailEdge - Side;
		const FVector BR = BandCenter + TailEdge + Side;
		DrawDebugLine(World, FL, FR, BandTint, false, Duration, 0, 2.f);
		DrawDebugLine(World, BL, BR, BandTint, false, Duration, 0, 2.f);
		DrawDebugLine(World, FL, BL, BandTint, false, Duration, 0, 2.f);
		DrawDebugLine(World, FR, BR, BandTint, false, Duration, 0, 2.f);
	}

	if (FrontAudio && bHasListener)
	{
		DrawDebugSphere(World, FrontAudio->GetComponentLocation(), 60.f, 8, FColor(255, 150, 25), false, Duration);
	}
#endif
}
