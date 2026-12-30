#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "WindFieldTypes.h"
#include "WindListenerComponent.generated.h"

class UAudioComponent;
class UPrimitiveComponent;

/**
 * Put it on the actor that plays the wind bed (an Ambient Sound with a MetaSound that implements the
 * Wind interface). It probes the geometry around the camera, picks the nearest singing reactor, reads
 * the gust front and sends everything as Wind.* parameters. The MetaSound smooths; this only measures.
 */
/** Where the listener measures from. */
class UWindFieldSubsystem;
struct FCollisionQueryParams;

UENUM(BlueprintType)
enum class EWindProbeOrigin : uint8
{
	/** The local player's audio listener: the camera, or the character with Audio Listener Override. */
	AudioListener,
	/** The local player's camera, even when the audio listener is moved elsewhere. */
	PlayerCamera,
	/** The actor this component sits on (a camera actor, a drone, a cinematic rig). */
	Owner,
	/** Third-person blended mode: geometry/room probes at the local player pawn's eyes, stereo panning from the camera rotation. */
	CharacterPositionCameraRotation
};

/** One active singing voice tracked by the listener (slot 0 = Wind 1.0 + 1.1; slots 1-2 = Wind 1.1 chorus). */
USTRUCT(BlueprintType)
struct WINDFIELD_API FWindSingingVoice
{
	GENERATED_BODY()

	/** Reactor Id in UWindFieldSubsystem (0 = silent slot). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	int32 ReactorId = 0;

	/** Human-readable actor/instance name for debug overlays. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FString Name;

	/** Singing strength sent to the MetaSound (0..1: proximity x cross-flow x resonance x hidden). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Amount = 0.f;

	/** Effective diameter sent to the MetaSound, mm (equals physical Diameter_mm when not locked). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float EffectiveDiameter_mm = 3.f;

	/** Physical (jittered) diameter of the reactor, mm. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Diameter_mm = 3.f;

	/** Current singing note, Hz (locked harmonic when bLocked, otherwise Strouhal vortex frequency). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Frequency_Hz = 0.f;

	/** Resonance gain multiplier (1 = no resonance or on a harmonic peak, floor ~0.25 off-resonance). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float ResonanceGain = 1.f;

	/** True when vortex shedding is locked onto a harmonic of the element. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bLocked = false;

	/** Locked harmonic number (1..8), or 0 when not locked. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	int32 LockedHarmonic = 0;

	/** Stereo pan of this singing voice relative to listener view (-1 left .. +1 right). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Pan = 0.f;

	/** World position of the singing point (closest point on reactor or slit center). */
	FVector WorldPosition = FVector::ZeroVector;

	/** True when inside the lock-in band or its smooth release skirt (d_eff tracks Frequency_Hz). */
	bool bPullingPitch = false;

	/** Seconds left in the minimum hold window before a louder challenger can replace this slot. */
	float HoldRemaining_s = 0.f;
};

/** Pure result of evaluating vortex lock-in resonance for one reactor at a wind speed. */
struct WINDFIELD_API FWindResonanceResult
{
	/** Resonance gain multiplier in [ResonanceFloor, 1] (1 when NaturalFrequency_Hz <= 0). */
	float Gain = 1.f;
	/** Raw Strouhal vortex-shedding frequency f_v = 0.2 * U / d, Hz. */
	float VortexFreq_Hz = 0.f;
	/** Output frequency after lock-in (exact n * f1 inside the band, smooth release skirt, f_v outside). */
	float OutputFreq_Hz = 0.f;
	/** Effective diameter d_eff = 0.2 * U / OutputFreq_Hz, mm (equals Diameter_mm when not pulling pitch). */
	float EffectiveDiameter_mm = 3.f;
	/** Nearest harmonic index (1..8) when locked, 0 otherwise. */
	int32 LockedHarmonic = 0;
	/** True when strictly inside the +-LockInWidth band around n * f1. */
	bool bLocked = false;
	/** True when OutputFreq_Hz differs from VortexFreq_Hz (locked or in smooth release skirt). */
	bool bPullingPitch = false;
};

/** Minimal slot state for pure chorus selection + hysteresis (tested independently of UWorld). */
struct WINDFIELD_API FWindChorusSlot
{
	int32 ReactorId = 0;
	float Score = 0.f;
	float HoldRemaining_s = 0.f;
};

/** One candidate reactor scored for chorus selection. */
struct WINDFIELD_API FWindChorusCandidate
{
	int32 ReactorId = 0;
	float Score = 0.f;
};

/** One point of the 8-sample terrain relief ring around the listener (for pure evaluation/tests). */
struct WINDFIELD_API FWindTerrainRingSample
{
	/** Unit horizontal direction from the listener to the sample point. */
	FVector2D Direction = FVector2D::UnitX();
	/** Terrain surface elevation at this sample point, m. */
	float GroundZ_m = 0.f;
	/** False when the terrain trace missed (no Landscape/WindGround at this point). */
	bool bValid = false;
};

/** Pure result of evaluating the terrain relief ring around the listener. */
struct WINDFIELD_API FWindTerrainResult
{
	/** Listener terrain elevation minus ring mean elevation, m (+ crest, - hollow). */
	float DeltaH_m = 0.f;
	/** Upwind terrain slope: (UpwindMeanZ - ListenerGroundZ) / Radius (+ upwind ridge above listener = lee slope). */
	float UpwindSlope = 0.f;
	/** Terrain speed multiplier in [TerrainSpeedMin, TerrainSpeedMax] (1 when ring invalid). */
	float SpeedFactor = 1.f;
	/** Number of ring samples that hit valid ground (0..8). */
	int32 ValidCount = 0;
	/** True when at least one valid terrain sample exists and terrain relief is active. */
	bool bValid = false;
};

/** One detected opening (window, door, or narrow whistling slit) in an enclosed room. */
USTRUCT(BlueprintType)
struct WINDFIELD_API FWindRoomOpening
{
	GENERATED_BODY()

	/** Unit horizontal world direction from the listener toward the opening center. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector2D Direction = FVector2D::UnitX();

	/** Approximate world-space center of the opening. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector WorldCenter = FVector::ZeroVector;

	/** Maximum ray openness (0..1) through this opening. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Openness = 0.f;

	/** Measured opening width across the wall, m. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Width_m = 0.f;

	/** Measured opening height, m. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Height_m = 0.f;

	/** Measured wall thickness at the opening edge, m. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float WallThickness_m = 0.3f;

	/** Horizontal distance from the listener to the opening plane, m. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Distance_m = 0.f;

	/** Directional wind weight: 1 facing upwind, DownwindOpeningShare on leeward/crosswind sides. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float WindWeight = 0.f;

	/** True when Width_m < SlitMaxWidth_m: this gap whistles by Strouhal into the singing chorus. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bIsSlit = false;

	/** Strouhal whistle frequency for this slit (Hz), 0 when not a slit. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float SlitFreq_Hz = 0.f;

	/** True when this doorway leads into an adjacent room that has an exterior window (1-bounce coupled room). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bIsSecondary = false;

	/** True when this opening represents acoustic transmission through closed glass rather than open airflow. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bIsGlass = false;

	/** Effective admission multiplier (1.0 direct open window, SecondaryOpeningScale coupled room, 0.3*Trans closed glass). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float TransmissionScale = 1.f;

	bool bRefined = false;
	int32 SeedRayIndex = INDEX_NONE;
};

UCLASS(ClassGroup = (Audio), meta = (BlueprintSpawnableComponent, DisplayName = "Wind Listener"))
class WINDFIELD_API UWindListenerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UWindListenerComponent();

	/** Send to every Audio Component of the owner. Off = only to the components added with AddTarget. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	bool bSendToOwnerAudioComponents = true;

	UFUNCTION(BlueprintCallable, Category = "Wind")
	void AddTarget(UAudioComponent* Target);

	/** The point the rays start from. The wind field (fronts, reactor range, 3D layer) uses the same point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind")
	EWindProbeOrigin ProbeOrigin = EWindProbeOrigin::AudioListener;

	/** Runtime scale on listener-motion airflow (0 = inside enclosed vehicle/elevator/photo-mode, 1 = normal). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Wind", meta = (ClampMin = "0", ClampMax = "1"))
	float MovementAirflowScale = 1.f;

	/** Set listener-motion airflow scale at runtime (e.g. 0 when entering a closed car cockpit, 1 when exiting). */
	UFUNCTION(BlueprintCallable, Category = "Wind")
	void SetMovementAirflowScale(float NewScale) { MovementAirflowScale = FMath::Clamp(NewScale, 0.f, 1.f); }

	/** Where the last measurement was taken: the local player's audio listener. Debug tools read it. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector ListenerLocation = FVector::ZeroVector;

	/** False until the first measurement (no local player yet). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bHasMeasured = false;

	/**
	 * Sent as Wind.Exposure: 0 = enclosed, 1 = open. Mixes the openness all around with the openness toward where the
	 * wind comes from (the lee of a wall is sheltered, the windward side is not) and is lowered under a roof.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Exposure = 1.f;

	/** Openness all around (the 8 rays, no direction). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float OmniOpen = 1.f;

	/** Openness toward where the wind comes from: 0 = full lee, 1 = open to the wind. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float UpwindOpen = 1.f;

	/** 1 = open sky above, 0 = a ceiling right overhead (indoors). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Sky = 1.f;

	/** Local wind speed / mean wind speed: lee, roof and height above ground. Wind.Speed = mean x this. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float LocalSpeedFactor = 1.f;

	/**
	 * Height of the listener for the wind profile, m: above the terrain (Landscape or WindGround) when there is one
	 * under the listener, otherwise above the surface below (100 = nothing found).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float GroundHeight_m = 2.f;

	/** True when GroundHeight_m is measured from the terrain; false = from the nearest surface below (a roof counts). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bHeightFromTerrain = false;

	/** Wind speed at this height / at the reference height (log profile). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float HeightFactor = 1.f;

	/** Terrain elevation under the listener minus the 60 m ring mean, m (+ crest, - hollow). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float TerrainDeltaH_m = 0.f;

	/** Upwind terrain slope: (upwind ring mean Z - listener terrain Z) / radius (+ = lee slope behind a ridge). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float TerrainUpwindSlope = 0.f;

	/** Wind speed multiplier from terrain relief (0.5..1.8; 1 when no terrain ring). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float TerrainSpeedFactor = 1.f;

	/** True when the last 1 Hz terrain ring probe hit valid ground. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bTerrainRingValid = false;

	/** Number of valid ground hits in the 8-point terrain ring (0..8). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	int32 TerrainSampleCount = 0;

	/** Traces cast by the last 1 Hz terrain ring probe (0 when skipped). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	int32 TerrainTraceCount = 0;

	/** The upwind obstacle that shelters the listener most: its height above the listener's floor, m (0 = none). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float UpwindObstacleHeight_m = 0.f;

	/** Its horizontal distance from the listener, m. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float UpwindObstacleDistance_m = 0.f;

	/** Its porosity (Wind Obstacle User Data, 0 = solid). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float UpwindObstaclePorosity = 0.f;

	/** Rays (traces) cast by the last geometry probe: horizontal, low, obstacle tops, roof, floor, terrain. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	int32 ProbeTraceCount = 0;

	/** Cost of the last geometry probe (rays, channel, singing element), ms. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float ProbeTime_ms = 0.f;

	/** Cost of this listener per frame, averaged over the last second: probes, smoothing and sending to the sound, ms. */
	UFUNCTION(BlueprintPure, Category = "Wind")
	float GetAverageFrameTime_ms() const { return CostMeter.GetAverage_ms(); }

	/** Velocity of the listener point, cm/s (smoothed). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector ListenerVelocity = FVector::ZeroVector;

	/** Airflow at the head: wind minus the listener's own motion, m/s. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float HeadAirflow_ms = 11.2f;

	/** Side the airflow hits the head from: +1 right ear, -1 left ear, 0 front or back. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float WindSide = 0.f;

	/** What was sent as Wind.Intensity (loudness at the ears). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float SentIntensity = 0.6f;

	/** What was sent as Wind.Balance (geometry + the ear facing the airflow). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float SentBalance = 0.f;

	/**
	 * Wind speed factor at a height above ground for the log profile ln((z - d) / z0), relative to ReferenceHeight_m.
	 * d = 0 is the plain ln(z / z0). Monotonic in height, capped at 3. Pure, for tests.
	 */
	static float HeightSpeedFactor(float Height_m, float Roughness_m, float ReferenceHeight_m, float Displacement_m = 0.f);

	/**
	 * Openness toward the wind behind an obstacle Height_m high, Distance_m away: 0 right behind it, 1 where its lee ends
	 * (LeeLengthFactor x height x (1 - Porosity)). Pure, for tests.
	 */
	static float LeeOpenness(float Distance_m, float ObstacleHeight_m, float Porosity, float LeeLengthFactor);

	/** Wind.Intensity for an airflow at the head under the profile's loudness law. Pure, for tests. */
	static float HeadIntensity(float Airflow_ms, const FWindProfileRow& Profile, float GameIntensity);

	/** Floor gain off-resonance (~-12 dB): faint aerodynamic hum remains between harmonic bands. */
	static constexpr float ResonanceFloor = 0.25f;
	/** Maximum number of simultaneous singing voices (voice 1 on Wind 1.0/1.1, voices 2-3 on Wind 1.1). */
	static constexpr int32 MaxSingingVoices = 3;
	/** Default minimum time a chorus slot holds its reactor before allowing replacement, s. */
	static constexpr float ChorusHoldDuration_s = 1.f;
	/** Default loudness ratio a challenger must exceed to replace an expired chorus slot (+25% ~ +2 dB). */
	static constexpr float ChorusReplaceRatio = 1.25f;

	/**
	 * Vortex lock-in resonance for one reactor: Gaussian gain curve in log-frequency around harmonics n * f1
	 * (n <= Harmonics) with half-width LockInWidth; inside the band the pitch locks to n * f1 and returns an
	 * effective diameter d_eff = 200 * U / f_locked. NaturalFrequency_Hz <= 0 returns Gain = 1 and raw Diameter_mm.
	 */
	static FWindResonanceResult EvaluateResonance(float LocalSpeed_ms, float Diameter_mm, float NaturalFrequency_Hz,
		float LockInWidth = 0.15f, int32 Harmonics = 4);

	/**
	 * Effective diameter (mm, clamped to 0.5..100) that makes the MetaSound's Strouhal formula (200 * GraphSpeed / d)
	 * produce TargetFreq_Hz, compensating graph speed smoothing, draft and EdgeFront x1.5. Pure, for tests.
	 */
	static float CompensatedDiameter(float TargetFreq_Hz, float GraphSpeed_ms);

	/**
	 * Updates up to MaxSingingVoices chorus slots from the scored candidates with hysteresis: each assigned voice
	 * is held for HoldDuration_s and only replaced afterwards if a challenger exceeds Score * ReplaceRatio.
	 * Pure, for tests.
	 */
	static void SelectChorusVoices(TArray<FWindChorusSlot>& Slots, TArrayView<const FWindChorusCandidate> Candidates,
		float DeltaTime, float HoldDuration_s = ChorusHoldDuration_s, float ReplaceRatio = ChorusReplaceRatio);

	/** Number of traces in the terrain relief ring around the listener. */
	static constexpr int32 TerrainRingCount = 8;
	/** Interval between terrain ring probes, s (terrain does not move). */
	static constexpr float TerrainProbeInterval_s = 1.f;
	/** Minimum terrain relief speed multiplier (sheltered hollow / lee slope). */
	static constexpr float TerrainSpeedMin = 0.5f;
	/** Maximum terrain relief speed multiplier (exposed hilltop / crest). */
	static constexpr float TerrainSpeedMax = 1.8f;

	/**
	 * Jackson-Hunt terrain relief speed factor: 1 + TerrainSpeedUp * DeltaH_m / Radius_m, blended smoothly with a
	 * lee-slope shadow when UpwindSlope > 0 (upwind ridge higher than listener), clamped to [0.5, 1.8]. Pure, for tests.
	 */
	static float TerrainReliefSpeedFactor(float DeltaH_m, float UpwindSlope, float Radius_m, float TerrainSpeedUp);

	/**
	 * Evaluates an 8-point terrain ring around the listener: computes DeltaH_m, cos^2-weighted UpwindSlope and
	 * SpeedFactor (1 when no valid samples or radius/speed-up <= 0). Pure, for tests.
	 */
	static FWindTerrainResult EvaluateTerrainRing(float ListenerGroundZ_m, TArrayView<const FWindTerrainRingSample> Samples,
		const FVector2D& WindDirection, float Radius_m, float TerrainSpeedUp);

	/** Speed of sound in air at ~20 C, m/s (Helmholtz resonance formula). */
	static constexpr float SpeedOfSound_ms = 343.f;
	/** Minimum interval between full opening width/height/thickness refinement traces, s (1 Hz budget). */
	static constexpr float RoomRefineInterval_s = 1.f;
	/** Maximum tracked openings per room. */
	static constexpr int32 MaxRoomOpenings = 4;

	/** True when Sky < SkyThreshold and OmniOpen < OpenThreshold (listener is inside an enclosed room). Pure, for tests. */
	static bool IsInRoom(float SkyOpenness, float OmniOpenness, float SkyThreshold = 0.3f, float OpenThreshold = 0.4f);

	/** Room enclosure test with hysteresis: enters below (SkyThreshold, OpenThreshold), exits above (+Margin). Pure, for tests. */
	static bool IsInRoomWithHysteresis(bool bWasInRoom, float SkyOpenness, float OmniOpenness,
		float SkyThreshold = 0.3f, float OpenThreshold = 0.4f, float Margin = 0.1f);

	/**
	 * Wind admission weight for an opening pointing along OpeningDir when wind blows toward WindDirection:
	 * 1 when facing upwind (into the oncoming wind), DownwindOpeningShare when crosswind/downwind (cos^2 law). Pure, for tests.
	 */
	static float OpeningWindWeight(const FVector2D& OpeningDir, const FVector2D& WindDirection, float DownwindShare = 0.2f);

	/**
	 * Total Wind.Opening (0..1) from detected room openings: 0 outdoors or in a closed room, weighted toward upwind openings.
	 * Pure, for tests.
	 */
	static float ComputeRoomOpening(bool bIndoors, TArrayView<const FWindRoomOpening> Openings,
		const FVector2D& WindDirection, float DownwindShare = 0.2f, float OpeningGain = 1.f);

	/**
	 * Estimates enclosed room volume (m^3) from evenly spaced horizontal ray distances (m) and room ceiling height (m).
	 * Uses the exact radial polygon area 0.5 * sin(2*pi/N) * sum(r_i * r_{i+1}) * Height. Pure, for tests.
	 */
	static float EstimateRoomVolume_m3(TArrayView<const float> RayDistances_m, float RoomHeight_m);

	/**
	 * Helmholtz cavity resonance frequency (Hz): f = c/(2*pi) * sqrt(A / (V * L_eff)),
	 * with c = 343 m/s and flanged end-corrected neck length L_eff = WallThickness + 1.7 * sqrt(A/pi). Pure, for tests.
	 */
	static float HelmholtzFrequency_Hz(float OpeningArea_m2, float RoomVolume_m3, float WallThickness_m);

	/**
	 * Combined Helmholtz resonance frequency (Hz) for an indoor room with one or more openings (sums acoustic
	 * conductivities A_k / L_eff_k). Returns 0 outdoors, with no openings, or with invalid volume. Pure, for tests.
	 */
	static float ComputeRoomResonance_Hz(bool bIndoors, TArrayView<const FWindRoomOpening> Openings, float RoomVolume_m3);

	/** Strouhal whistle frequency (Hz) of a narrow slit: f = 0.2 * FlowSpeed_ms / SlitWidth_m. Pure, for tests. */
	static float SlitWhistleFrequency_Hz(float FlowSpeed_ms, float SlitWidth_m);

	/** Chorus candidate score (0..1) for a whistling slit opening (0 if not a slit or >= SlitMaxWidth_m). Pure, for tests. */
	static float EvaluateSlitScore(const FWindRoomOpening& Slit, float SlitMaxWidth_m, float WindWeight);

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Channel = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Balance = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float EdgeAmount = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float EdgeDiameter_mm = 3.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Edge2Amount = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Edge2Diameter_mm = 3.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Edge3Amount = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Edge3Diameter_mm = 3.f;

	/** All active singing voices (fixed size MaxSingingVoices = 3; slot 0 is the primary voice). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	TArray<FWindSingingVoice> SingingVoices;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float FrontGust = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float EdgeFront = 0.f;

	/** Unified gustiness envelope sent as Wind.GustEnvelope (0..1; -1 when disabled via wind.GustEnvelope 0). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float GustEnvelope = -1.f;

	/** True when Sky < RoomSkyThreshold and OmniOpen < RoomOpenThreshold (enclosed room). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bInRoom = false;

	/** How much wind enters the room through openings, 0..1 (sent as Wind.Opening on Wind 1.1; 0 outdoors). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Opening = 0.f;

	/** Helmholtz resonance frequency of the room, Hz (< 30 Hz = buffeting, >= 30 Hz = resonant hum; 0 = none). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float RoomResonance_Hz = 0.f;

	/** Estimated enclosed room volume, m^3 (0 when outdoors). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float RoomVolume_m3 = 0.f;

	/** Estimated room ceiling height above floor, m (0 when outdoors). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float RoomHeight_m = 0.f;

	/** Stereo pan of singing chorus voices 1..3 relative to listener view (-1 left .. +1 right). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float EdgePan = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Edge2Pan = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Edge3Pan = 0.f;

	/** Suggested indoor reverb send level (0 outdoors, 0.2..1.0 indoors scaled by RoomVolume_m3). */
	UFUNCTION(BlueprintPure, Category = "Wind")
	float GetSuggestedReverbSend() const;

	/** Pure helper: computes directional window panning (-1 left .. +1 right) from room openings and listener right vector. */
	static float ComputeOpeningPan(TArrayView<const FWindRoomOpening> Openings, const FVector2D& ListenerRight);

	/** Pure helper: weighted 5-ray upward sky cone (center 0.4 + 4 peripheral 0.15 each). */
	static float ComputeSkyCone(float CenterSky, const float PeripheralSky[4]);

	/** Pure helper: longitudinal Venturi speed-up factor (1..MaxVenturi) when a narrow canyon aligns with the wind. */
	static float ComputeChannelVenturiFactor(float InChannel, const FVector2D& PassageAxis, const FVector2D& WindDir, float MaxVenturi);

	/**
	 * Pure helper: smooths the listener velocity (cm/s) from one frame's step. Returns true on a teleport and zeroes the velocity.
	 * A teleport is a step at 120 m/s or faster, or a step over 5 m that the previous frame's motion does not explain.
	 */
	static bool UpdateListenerVelocity(FVector& InOutVelocity, FVector& InOutLastRawVelocity, const FVector& Step_cm, float DeltaTime);

	/** Pure helper: acoustic transmission opening contribution for closed glass (0..1). */
	static float ComputeGlassOpeningContribution(float AcousticTransmission, float WindWeight);

	/**
	 * Pure helper: indoor airflow share (0..1) admitted through closed glass openings.
	 * Uses raw AcousticTransmission × a directional blend with a 0.6 leeward baseline, so windward glass breathes louder
	 * while leeward/crosswind glass still admits soft muffled wind from any heading.
	 */
	static float ComputeGlassAirflowShare(TArrayView<const FWindRoomOpening> Openings);

	/** True when the probe point is inside a water APhysicsVolume (wind and 3D fronts are silenced underwater). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bUnderwater = false;

	/** True when Landscape / WindGround lies above the listener (basement, subway, cave: disables height speed-up & terrain ring). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bSubterranean = false;

	/** Longitudinal Venturi speed-up multiplier applied to LocalSpeedFactor in canyons aligned with the wind (1.0..ChannelVenturiMax). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float ChannelSpeedFactor = 1.f;

	/** Extra traces cast for room opening discovery and refinement on the last probe. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	int32 RoomTraceCount = 0;

	/** Detected openings in the current room (empty outdoors). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	TArray<FWindRoomOpening> RoomOpenings;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** Console wind.Probe.Bench [N]: runs the geometry probe N times where the listener stands, logs the mean cost. */
	static void RunProbeBench(const TArray<FString>& Args, UWorld* World);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	bool GetProbeView(const UWindFieldSubsystem& Wind, FVector& OutLocation, FRotator& OutRotation) const;
	void AddIgnoredActors(FCollisionQueryParams& Params) const;
	void Probe(const FVector& Cam, const FRotator& Rot, float DebugDuration);
	/** Floor below the listener and the height for the wind profile (terrain when found). Returns the floor Z, or false. */
	bool MeasureHeight(const FVector& Cam, const FCollisionQueryParams& Params, float ReferenceHeight_m, double& OutFloorZ, double& OutTerrainZ, float DebugDuration);
	/** Samples the 8-point terrain relief ring at 1 Hz around the listener and updates Terrain* telemetry. */
	void SampleTerrainRing(const FVector& Cam, double ListenerTerrainZ, const FCollisionQueryParams& Params, const FVector& WindDir, const FWindProfileRow& Profile);
	/** Draws the 8-point terrain relief ring when wind.Debug >= 2. */
	void DrawTerrainRingDebug(float DebugDuration) const;
	/** Height of the obstacle hit at HitPoint along Dir, above FloorZ, m (a trace down from 30 m above the floor). */
	float FindObstacleHeight(const FVector& HitPoint, const FVector& Dir, double FloorZ, const FCollisionQueryParams& Params, float DebugDuration);
	/** Detects room enclosure, discovers/refines openings (at 1 Hz budget), computes Wind.Opening & Helmholtz resonance. */
	void ProbeRoom(const FVector& Cam, const FRotator& Rot, double FloorZ, bool bHasCeiling, double CeilingZ,
		TArrayView<const float> RayDistances_m, TArrayView<const float> RayGlassTrans, TArrayView<const FVector> RayHitPoints,
		const FCollisionQueryParams& Params, const FVector& WindDir,
		const FWindProfileRow& Profile, float DebugDuration);
	/** Measures opening width (binary edge search), height, and wall thickness. */
	void RefineOpening(FWindRoomOpening& InOutOpening, const FVector& Cam, double FloorZ, double CeilingZ,
		float InRoomHeight_m, const FCollisionQueryParams& Params, const FWindProfileRow& Profile, float OpenDistThreshold_cm);
	void ResetRoomState();
	void DrawRoomDebug(const FVector& Cam, float DebugDuration) const;
	void ComputeChannel();
	void FindEdge(const FVector& Cam, float DeltaTime, float DebugDuration);
	void ResetGeometry();
	void SendParameters(float StepDeltaTime);
	void CheckTargets();

	/** Linear ramp mirroring MetaSound UE::InterpTo::Audio so locked-in d_eff stays in sync with graph smoothing. */
	struct FLinearSmoother
	{
		float Value = 0.f;
		float StartValue = 0.f;
		float TargetValue = 0.f;
		float Elapsed_s = 0.f;
		float Duration_s = 0.f;
		bool bInitialized = false;

		void Reset(float InitialValue = 0.f);
		float Update(float Target, float DeltaTime, float InterpTime_s);
	};

	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> Targets;

	TArray<float> Open;
	TArray<float, TInlineAllocator<32>> PrevOpen;
	FVector2D ChannelAxis2D = FVector2D::UnitX();
	FVector PrevViewLocation = FVector::ZeroVector;
	/** Unsmoothed velocity of the previous frame, cm/s: tells fast travel in a slow frame from a teleport. */
	FVector LastRawVelocity = FVector::ZeroVector;
	FRotator LastViewRotation = FRotator::ZeroRotator;
	bool bHasPrevView = false;

	FLinearSmoother SpeedSmoother;
	FLinearSmoother ChannelSmoother;
	FLinearSmoother EdgeFrontSmoother;
	FLinearSmoother IndoorAirSmoother;
	TArray<FWindChorusSlot> ChorusSlotsBuffer;

	float ProbeAccumulator = 0.f;
	float SendAccumulator = 0.f;
	FWindCostMeter CostMeter;
	float TerrainAccumulator = 0.f;
	float RoomRefineAccumulator = 0.f;
	bool bTargetsChecked = false;
	/** This listener drives the shared wind state (see UWindFieldSubsystem::ClaimPrimaryListener). */
	bool bPrimaryListener = false;
	bool bTerrainMeasuredOnce = false;
	bool bRoomRefinedOnce = false;
	FVector TerrainCenterPoint = FVector::ZeroVector;
	FVector TerrainRingPoints[TerrainRingCount] = {};
	bool TerrainRingHits[TerrainRingCount] = {};
	TArray<FWindRoomOpening> CachedRoomOpenings;
	FVector LastRoomRefineLocation = FVector::ZeroVector;
	TMap<TWeakObjectPtr<const USoundBase>, bool> CachedSupportsV11;
};
