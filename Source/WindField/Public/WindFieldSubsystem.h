#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "WindFieldTypes.h"
#include "WindFieldSubsystem.generated.h"

class AWindDirectionalSource;
class UAudioComponent;
class UMaterialParameterCollection;
class UPrimitiveComponent;
class USoundAttenuation;
class USoundBase;
class UWindReactorComponent;
class UWindReactorUserData;
class UMaterialInstanceDynamic;
class ULevel;
class AWindZone;
class UInstancedStaticMeshComponent;
class UNiagaraParameterCollection;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FWindGustDelegate, int32, GustIndex);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FWindShelterDelegate, bool, bInRoom, float, Exposure);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FWindGustHitDelegate, float, Strength);

/**
 * A registered singing reactor: a mesh with user data, one instance of an instanced mesh (ISM / HISM, foliage,
 * PCG), or a WindReactor component. Identified by Id; the index in GetReactors() may change after a rebuild.
 */
struct FWindReactorEntry
{
	int32 Id = 0;
	TWeakObjectPtr<UPrimitiveComponent> Primitive;
	/** Instance of an instanced static mesh component, INDEX_NONE for a plain component. */
	int32 InstanceIndex = INDEX_NONE;
	/** World location, cached for static reactors (refreshed every step for movable ones). */
	FVector Location = FVector::ZeroVector;
	/** World-space long axis of the element; zero = sings in any direction. */
	FVector Axis = FVector::ZeroVector;
	bool bMovable = false;
	TWeakObjectPtr<UWindReactorComponent> Component;
	float Diameter_mm = 3.f;
	float Radius_cm = 900.f;
	/** Bounding sphere radius around Location, cm: cheap pre-check before per-body closest-point queries. */
	float BoundRadius_cm = 0.f;
	/** Own fundamental frequency, Hz (0 = no resonance: sings at any wind speed). */
	float NaturalFrequency_Hz = 0.f;
	/** Relative half-width of the lock-in band around each harmonic (e.g. 0.15 = +-15%). */
	float LockInWidth = 0.15f;
	/** Number of harmonics (1..8) that can lock in. */
	int32 Harmonics = 4;
	float FrontGust = 0.f;
	float Sing = 0.f;
	bool bInRange = false;

	// Visual reaction from Wind Reactor User Data (GlowParameter), driven without Blueprint.
	TWeakObjectPtr<UMaterialInstanceDynamic> GlowMID;
	FName GlowParameter;
	/** Instances glow through per-instance custom data (one MID would light every instance). */
	int32 GlowCustomDataIndex = INDEX_NONE;
	float GlowBase = 1.f;
	float GlowScale = 10.f;
	float FrontGlowWeight = 0.6f;
	float LastGlow = -1.f;
};

/** One gust that happened (for QA and statistics). */
USTRUCT(BlueprintType)
struct FWindGustRecord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Wind Field")
	int32 Index = 0;

	/** Seconds since the previous gust started (0 for the first). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field")
	float Interval_s = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind Field")
	float YawOffset_deg = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind Field")
	float Strength = 0.f;

	/** Front length along the wind, m (U x gust duration). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field")
	float Length_m = 0.f;

	/** Lateral band full width across the wind, m (0 = infinite plane). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field")
	float Width_m = 0.f;

	/** Lateral band center offset across the wind, m. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind Field")
	float LateralOffset_m = 0.f;
};

/** The random part of one gust: what the seed decides. */
struct FWindGustDraw
{
	/** Pause before the gust, s, before the intensity scaling (x1.6 calm .. x0.7 strong). */
	float Pause_s = 0.f;
	float YawOffset_deg = 0.f;
	float Strength = 1.f;
	/** Normalized lateral center offset in [-1, +1] (scaled by 0.45 * Span_cm when starting a front). */
	float LateralOffsetNorm = 0.f;
};

/**
 * One wind for the whole world. Audio, visuals and gameplay ask the same SampleWind(), so a gust can
 * never contradict the foliage. Exists in every game world by itself (no actor to place) and not on
 * dedicated servers: fronts are cosmetic and deterministic by seed.
 */
UCLASS()
class WINDFIELD_API UWindFieldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Null outside game worlds (editor preview, dedicated server). Always check. */
	UFUNCTION(BlueprintPure, Category = "Wind Field", meta = (WorldContext = "WorldContext"))
	static UWindFieldSubsystem* Get(const UObject* WorldContext);

	// ---- Queries ---------------------------------------------------------------------

	/** Mean wind plus the gust front at a point. The one function every consumer should use. */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	FWindSample SampleWind(FVector Location) const;

	/**
	 * Mean wind plus gust front at a point, attenuated by local geometry shelter (1 upwind ray + optional roof ray).
	 * Pass IgnoreActor (e.g. the calling prop/foliage actor) so the rays do not hit the caller's own collision.
	 */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	FWindSample SampleWindWithShelter(FVector Location, float& OutExposure, bool bCheckRoof = true, const AActor* IgnoreActor = nullptr) const;

	/** Active gust front (dominant when two fronts overlap). */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	FWindFront GetActiveFront() const { return DominantFront(); }

	UFUNCTION(BlueprintPure, Category = "Wind Field")
	float GetIntensity() const { return MeanIntensity; }

	UFUNCTION(BlueprintPure, Category = "Wind Field")
	float GetSpeed() const { return MeanSpeed_ms; }

	/** Direction the wind blows to (flat, unit). */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	FVector GetDirection() const { return MeanDirection; }

	/** The last gusts, oldest first (up to 8). */
	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	TArray<FWindGustRecord> GetRecentGusts() const { return RecentGusts; }

	UFUNCTION(BlueprintPure, Category = "Wind Field")
	EWindProviderKind GetProviderKind() const { return ProviderKind; }

	UFUNCTION(BlueprintPure, Category = "Wind Field")
	FWindProfileRow GetProfile() const { return Profile; }

	/** Row the profile came from. None = built-in defaults (no table or no such row). */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	FName GetProfileRowName() const { return ProfileRowName; }

	UFUNCTION(BlueprintPure, Category = "Wind Field")
	int32 GetSeed() const { return Seed; }

	/** Current unified gustiness envelope (0..1) at the listener: von Karman background plus passing fronts. */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	float GetGustEnvelope() const { return GustEnvelope; }

	UFUNCTION(BlueprintPure, Category = "Wind Field")
	bool IsGustActive() const { return Fronts[0].bActive || Fronts[1].bActive; }

	/** Index of the gust that starts next, and the time until it does (0 while a gust is active). */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	int32 GetNextGust(float& OutSeconds) const;

	/** Registered reactors; OutInRange = within ReactorCullDistance_cm of the listener. */
	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	int32 GetReactorCount(int32& OutInRange) const;

	/** Last subsystem Tick() duration in milliseconds (for QA overlay & profiling). */
	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	float GetLastTickTime_ms() const { return LastTickTime_ms; }

	/** Subsystem cost per frame in milliseconds, averaged over the last second (most frames have no wind step and cost nothing). */
	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	float GetAverageFrameTime_ms() const { return CostMeter.GetAverage_ms(); }

	/** Approximate runtime RAM footprint of WindFieldSubsystem containers in bytes (reactors, grid, zones, duck stack). */
	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	int64 GetMemoryFootprintBytes() const;

	/** True when MPC_Wind or NiagaraParameterCollection is actively published on GPU. */
	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	bool IsPublishingToGPU(bool& bOutHasMPC, bool& bOutHasNiagara) const;

	// ---- Control ---------------------------------------------------------------------

	/** Intensity the game wants (state machine, drama). Used by the default provider and by DirectionOnly. */
	UFUNCTION(BlueprintCallable, Category = "Wind Field")
	void SetIntensity(float NewIntensity);

	/** Weather object implementing IWindProvider. Pass null to go back to the level / default wind. */
	UFUNCTION(BlueprintCallable, Category = "Wind Field")
	void SetProvider(UObject* Provider);

	/**
	 * Switch to another row of the profile table (biome, weather preset). Returns false if the row is missing.
	 * Pass BlendTime_s > 0 to smoothly crossfade continuous parameters over time (e.g. weather transitions, Sequencer).
	 * Inside a Wind Zone with its own row this becomes the row used after leaving it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field")
	bool SetProfileRow(FName Row, float BlendTime_s = 0.f);

	/** The Wind Zone the listener is in (highest priority), or null. */
	UFUNCTION(BlueprintPure, Category = "Wind Field")
	AWindZone* GetActiveZone() const;

	void RegisterZone(AWindZone* Zone);
	void UnregisterZone(AWindZone* Zone);

	/** Start the next gust now (the same gust the schedule would have started). */
	UFUNCTION(BlueprintCallable, Category = "Wind Field")
	void TriggerGust();

	/** Share of a horizontal wind that flows across an element with this axis: 1 across, 0 along. Zero axis = 1. */
	static float CrossFlowFactor(const FVector& Axis, const FVector& WindDirection);

	/**
	 * Deterministic per-instance acoustic diameter with jitter within [1 - Jitter, 1 + Jitter], clamped to 0.5..100 mm.
	 * InstanceIndex == INDEX_NONE or Jitter <= 0 returns BaseDiameter_mm (clamped). Pure, for tests.
	 */
	static float JitteredDiameter(float BaseDiameter_mm, float DiameterJitter, int32 InstanceIndex);

	/** Gust number Index of the sequence Seed. Pure: the same seed and index always give the same gust. */
	static FWindGustDraw DrawGust(int32 InSeed, int32 Index, const FWindProfileRow& InProfile);

	/** Number of spectral sinusoids used to synthesize the von Karman background turbulence. */
	static constexpr int32 TurbulenceModeCount = 32;

	/** EN 1991-1-4 integral turbulence length scale L_u(z) in metres: 300 * (max(z, 1) / 200)^alpha. Pure, for tests. */
	static float IntegralLengthScale_m(float Height_m, float Roughness_m);

	/**
	 * Deterministic von Karman longitudinal turbulence fluctuation u'(t) in m/s (std = Iu * U) synthesized as a
	 * sum of TurbulenceModeCount log-spaced sinusoids with phases from Seed. Pure function of (Seed, Time_s).
	 */
	static float SampleTurbulence_ms(int32 InSeed, float Time_s, float MeanSpeed_ms, float TurbulenceIntensity, float LengthScale_m);

	/**
	 * Unified gustiness envelope in 0..1 combining the von Karman background at Time_s with the passing front
	 * strength at the listener. Pure, for Wind Designer preview and tests.
	 */
	static float ComputeGustEnvelope(int32 InSeed, float Time_s, const FWindProfileRow& InProfile, float MeanSpeed_ms, float FrontGustAtListener);

	/** Restart the gust sequence with a seed. The same seed gives the same gusts. */
	UFUNCTION(BlueprintCallable, Category = "Wind Field")
	void SetSeed(int32 NewSeed);

	/** A/B: listener sends defaults (open space, nothing sings). */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Debug")
	void SetBypassGeometry(bool bBypass) { bBypassGeometry = bBypass; }

	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	bool IsGeometryBypassed() const;

	/** A/B: no gust fronts. */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Debug")
	void SetBypassFronts(bool bBypass) { bBypassFronts = bBypass; }

	UFUNCTION(BlueprintPure, Category = "Wind Field|Debug")
	bool AreFrontsBypassed() const;

	/**
	 * Mix-aware ducking stack for dialogue, cutscenes, or pause menus (does not fight SetIntensity()).
	 * Effective attenuation is the minimum TargetScale (0..1) across all active reasons.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field|Mix")
	void PushWindDuck(FName Reason, float TargetScale = 0.25f, float FadeTime_s = 0.5f);

	UFUNCTION(BlueprintCallable, Category = "Wind Field|Mix")
	void PopWindDuck(FName Reason, float FadeTime_s = 0.5f);

	/** Current smoothed mix attenuation multiplier (0..1) from active PushWindDuck entries. */
	UFUNCTION(BlueprintPure, Category = "Wind Field|Mix")
	float GetMixAttenuation() const { return MixAttenuation; }

	UPROPERTY(BlueprintAssignable, Category = "Wind Field")
	FWindGustDelegate OnGustStarted;

	UPROPERTY(BlueprintAssignable, Category = "Wind Field")
	FWindGustDelegate OnGustEnded;

	/** Fires when the listener transitions between sheltered/indoors and exposed/outdoors. */
	UPROPERTY(BlueprintAssignable, Category = "Wind Field|Gameplay")
	FWindShelterDelegate OnShelterStateChanged;

	/** Fires when a travelling gust front hits the listener with Strength > 0.25 (2 s cooldown). */
	UPROPERTY(BlueprintAssignable, Category = "Wind Field|Gameplay")
	FWindGustHitDelegate OnGustHitListener;

	// ---- Used by the plugin's components ----------------------------------------------

	/**
	 * Registers the reactors of a component whose static mesh is marked (Wind Reactor User Data): one for a plain
	 * mesh, one per instance for ISM / HISM (foliage, PCG). Level actors are scanned automatically; call this for
	 * components created later, e.g. after runtime PCG generation. Returns the number registered.
	 */
	UFUNCTION(BlueprintCallable, Category = "Wind Field")
	int32 RegisterMeshReactors(UPrimitiveComponent* Component);

	/** Visual = the mesh's user data (glow settings), may be null. Instanced components register every instance. */
	void RegisterReactor(UPrimitiveComponent* Primitive, float Diameter_mm, float Radius_cm, UWindReactorComponent* Component,
		const UWindReactorUserData* Visual = nullptr);

	/** Removes every reactor of the component (all its instances). */
	UFUNCTION(BlueprintCallable, Category = "Wind Field")
	void UnregisterReactor(UPrimitiveComponent* Primitive);

	const TArray<FWindReactorEntry>& GetReactors() const { return Reactors; }

	/** Indices into GetReactors() within ReactorCullDistance_cm of the listener, valid until the next step. */
	const TArray<int32>& GetReactorsInRange() const { return InRangeIndices; }

	const FWindReactorEntry* FindReactor(int32 Id) const;

	/** Closest point of a reactor's collision (per instance for instanced meshes). Returns the distance, -1 if gone. */
	float GetReactorClosestPoint(const FWindReactorEntry& Entry, const FVector& From, FVector& OutPoint) const;

	/**
	 * Asks for the closest point once per different reactor mesh and returns how many meshes there were.
	 * The very first such query of a run waits until the engine's distance code is read from the disk: 8-190 ms were
	 * measured on a hard drive, a visible hitch at the first cable the player walks up to.
	 * Runs by itself when the level starts and when the set of reactors changes; a repeated query costs microseconds.
	 */
	int32 WarmUpReactorQueries() const;

	/** One singing reactor and its current singing strength (0..1), passed to SetSingingReactors. */
	struct FWindSingingState
	{
		int32 ReactorId = 0;
		float Amount = 0.f;
	};

	/** Sets the active singing reactors (up to 3) and silences any reactor that stopped singing. */
	void SetSingingReactors(TArrayView<const FWindSingingState> Singers);

	/** Sets the singing amount of one reactor (by Id, 0 = none) and silences any previous singers. Wrapper over SetSingingReactors. */
	void SetSingingReactor(int32 ReactorId, float Amount);

	/** Listener exposure & room state, used to cover the 3D gust layer indoors, publish MPC_Wind.W, and fire OnShelterStateChanged. */
	void SetListenerExposure(float Exposure, bool bInRoom = false);

	/**
	 * One Wind Listener drives the shared listener state (view, exposure, singing reactors). Another listener in the same
	 * world only sends Wind.* to its own audio. Returns true if Listener is, or has just become, that primary listener.
	 */
	bool ClaimPrimaryListener(const UObject* Listener);

	/** Frees the primary slot if Listener holds it, so the next listener can take over. */
	void ReleasePrimaryListener(const UObject* Listener);

	bool IsPrimaryListener(const UObject* Listener) const { return Listener && PrimaryListener.Get() == Listener; }

	/** The point the wind is heard from: set by the Wind Listener (its ProbeOrigin), else the local audio listener. */
	bool GetListenerView(FVector& OutLocation, FRotator& OutRotation) const;

	/** Audio listener of the first local player (honours Audio Listener Override). False if there is none yet. */
	bool GetLocalAudioListenerView(FVector& OutLocation, FRotator& OutRotation) const;

	/** Called by the Wind Listener every frame with the point it measures from. */
	void SetListenerView(const FVector& Location, const FRotator& Rotation);

	float FrontGustAt(const FVector& Location) const
	{
		return FMath::Clamp(Fronts[0].ProfileAt(Location) + Fronts[1].ProfileAt(Location), 0.f, 1.f);
	}

	//~ USubsystem / UWorldSubsystem
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void LoadSettingsAssets();
	bool LoadProfile(FName Row, bool bKeepSeed = false);
	void FindWindSource();
	void UpdateMeanWind();
	void PrepareNextGust();
	void StartGust();
	void EndGust(int32 Slot);
	void EndAllGusts();
	const FWindFront& DominantFront() const;
	void StepFront(float DeltaTime);
	void UpdateGustEnvelope();
	void UpdateReactors();
	void UpdateFrontAudio();
	void PublishParameterCollection();
	void UpdateZone(float DeltaTime);
	void UpdateMixDucking(float DeltaTime);
	void HandleProfileTableChanged();
	bool ApplyProfileRow(FName Row, float BlendTime_s);
	void DrawDebug(float Duration) const;

	using FDirtyISMList = TArray<UInstancedStaticMeshComponent*, TInlineAllocator<8>>;
	void ApplyReactorState(FWindReactorEntry& Entry, FDirtyISMList* DirtyISMs = nullptr);
	void AddReactorEntry(UPrimitiveComponent* Primitive, int32 InstanceIndex, float Diameter_mm, float Radius_cm,
		UWindReactorComponent* Component, const UWindReactorUserData* Visual, bool bSkipDuplicateCheck = false,
		FDirtyISMList* DirtyISMs = nullptr);
	void RebuildReactorGrid();
	FIntPoint GridCellOf(const FVector& Location) const;
	void ScanLevel(ULevel* Level);
	void HandleLevelAdded(ULevel* Level, UWorld* World);
	void HandleLevelRemoved(ULevel* Level, UWorld* World);
	void HandleActorSpawned(AActor* Actor);

	FWindProfileRow Profile;
	FWindProfileRow BlendFromProfile;
	FWindProfileRow TargetProfile;
	float ZoneBlendAlpha = 1.f;
	float BlendedZoneIntensity = -1.f;
	FName ProfileRowName;
	/** Row set by the game / settings; zones override it while the listener is inside. */
	FName BaseProfileRow;

	TArray<TWeakObjectPtr<AWindZone>> Zones;
	TArray<FWindGustRecord> RecentGusts;
	TWeakObjectPtr<UDataTable> WatchedProfileTable;
	FDelegateHandle ProfileTableChangedHandle;
	double LastGustStartTime = -1.0;
	TWeakObjectPtr<AWindZone> ActiveZone;

	UPROPERTY(Transient)
	TObjectPtr<USoundBase> FrontSound;

	UPROPERTY(Transient)
	TObjectPtr<USoundAttenuation> FrontAttenuation;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> ParameterCollection;

	UPROPERTY(Transient)
	TObjectPtr<UNiagaraParameterCollection> NiagaraCollection;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> FrontAudio;

	TWeakObjectPtr<UObject> CustomProvider;
	TWeakObjectPtr<AWindDirectionalSource> WindSource;

	EWindProviderKind ProviderKind = EWindProviderKind::Default;
	FVector MeanDirection = FVector::ForwardVector;
	float MeanSpeed_ms = 11.2f;
	float MeanIntensity = 0.6f;
	float GameIntensity = 0.6f;

	static constexpr int32 MaxActiveFronts = 2;
	FWindFront Fronts[MaxActiveFronts];
	int32 Seed = 1234;
	int32 NextGustIndex = 0;
	float TimeToNextGust = 0.f;
	float PendingYawOffset = 0.f;
	float PendingStrength = 1.f;
	float PendingLateralOffsetNorm = 0.f;
	float StepAccumulator = 0.f;
	float GustEnvelope = 0.35f;
	double SeedStartTime = 0.0;

	/** Cached 32-mode von Karman spectral coefficients, rebuilt only when seed or wind parameters change. */
	struct FTurbulenceSpectrumCache
	{
		int32 Seed = 0;
		float Speed_ms = -1.f;
		float TurbulenceIntensity = -1.f;
		float LengthScale_m = -1.f;
		bool bValid = false;
		float FreqHz[TurbulenceModeCount] = {};
		float AmpMs[TurbulenceModeCount] = {};
		float PhaseRad[TurbulenceModeCount] = {};

		void EnsureBuilt(int32 InSeed, float InSpeed_ms, float InIu, float InLengthScale_m);
		float Evaluate_ms(float Time_s) const;
	};
	FTurbulenceSpectrumCache SpectrumCache;

	TWeakObjectPtr<const UObject> PrimaryListener;
	float ListenerExposure = 1.f;
	bool bListenerInRoom = false;
	bool bListenerSheltered = false;
	double LastGustHitTime = -10.0;

	struct FWindDuckEntry
	{
		FName Reason;
		float TargetScale = 1.f;
	};
	TArray<FWindDuckEntry, TInlineAllocator<8>> DuckStack;
	float MixAttenuation = 1.f;
	float DuckFadeTime_s = 0.5f;

	FVector ListenerViewLocation = FVector::ZeroVector;
	FRotator ListenerViewRotation = FRotator::ZeroRotator;
	double ListenerViewTime = -1.0;

	bool bBypassGeometry = false;
	bool bBypassFronts = false;

	TArray<FWindReactorEntry> Reactors;
	int32 NextReactorId = 1;
	TArray<int32, TInlineAllocator<4>> SingingReactorIds;

	/** Uniform XY grid over static reactors: a step touches only the cells around the listener. */
	TMap<FIntPoint, TArray<int32>> ReactorGrid;
	TArray<int32> MovableReactors;
	TMap<int32, int32> ReactorIdToIndex;
	TArray<int32> InRangeIndices;
	TArray<int32> PreviousInRangeIndices;
	float MaxStaticBoundRadius_cm = 0.f;
	bool bReactorGridDirty = true;
	static constexpr float ReactorGridCell_cm = 2000.f;

	FDelegateHandle LevelAddedHandle;
	FDelegateHandle LevelRemovedHandle;
	FDelegateHandle ActorSpawnedHandle;
	TArray<TWeakObjectPtr<AActor>> PendingSpawnedActors;
	float ActiveProfileBlendTime_s = 1.5f;
	float LastTickTime_ms = 0.f;
	FWindCostMeter CostMeter;
};
