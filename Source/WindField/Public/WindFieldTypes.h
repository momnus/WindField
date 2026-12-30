#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "WindFieldTypes.generated.h"

/** Where the mean wind (direction, strength) comes from. */
UENUM(BlueprintType)
enum class EWindProviderKind : uint8
{
	/** Profile BaseYaw and the intensity the game sets with SetIntensity. */
	Default,
	/** An AWindDirectionalSource placed in the level (the actor that also drives SpeedTree). */
	WindDirectionalSource,
	/** An object implementing IWindProvider, passed to SetProvider (game weather). */
	Custom
};

/** How much of an AWindDirectionalSource the wind field takes over. */
UENUM(BlueprintType)
enum class EWindSourceUsage : uint8
{
	Ignore,
	/** Direction from the arrow, intensity still from the game (state machine). */
	DirectionOnly,
	/** Direction from the arrow, intensity from the component Strength. */
	DirectionAndStrength
};

/** How a profile row is edited. */
UENUM(BlueprintType)
enum class EWindProfileMode : uint8
{
	/** A few plain knobs; the physics numbers are worked out from them. */
	Simple,
	/** Every physics number by hand (the knobs are ignored). */
	Advanced
};

/** The ground the wind blows over. Rougher ground slows the wind near the ground and makes it grow faster with height. */
UENUM(BlueprintType)
enum class EWindTerrain : uint8
{
	Sea UMETA(DisplayName = "Sea or lake"),
	Sand UMETA(DisplayName = "Sand, snow, desert"),
	OpenField UMETA(DisplayName = "Open field, grass"),
	Farmland UMETA(DisplayName = "Farmland, hedges"),
	Town UMETA(DisplayName = "Village, low houses"),
	Forest UMETA(DisplayName = "Forest"),
	City UMETA(DisplayName = "City, tall buildings")
};

/** How the loudness of the wind bed follows the wind at the ears. */
UENUM(BlueprintType)
enum class EWindLoudnessResponse : uint8
{
	/** Like a real ear: twice the wind is about 12 dB louder. */
	Natural,
	/** Half as steep: twice the wind is about 6 dB louder. */
	Gentle,
	/** Loudness follows only the game's intensity; running and height do not change it. */
	Fixed
};

/**
 * One wind profile (a Data Table row). Defaults are the demo values, so the plugin works
 * without any table: missing data degrades to these numbers with one log warning.
 */
USTRUCT(BlueprintType)
struct WINDFIELD_API FWindProfileRow : public FTableRowBase
{
	GENERATED_BODY()

	// ---- Simple knobs: what a sound designer sets. Hover any knob for what you will hear. -------------------------

	/** Simple: set the knobs below, the physics numbers are worked out from them. Advanced: every number by hand. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple")
	EWindProfileMode Mode = EWindProfileMode::Simple;

	/** What this preset is for (free text, shown in the Wind Designer). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (MultiLine = "true"))
	FString Notes;

	/** The ground the wind blows over. Rougher ground: weaker wind at your feet, much stronger on roofs and towers. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (EditCondition = "Mode == EWindProfileMode::Simple"))
	EWindTerrain Terrain = EWindTerrain::OpenField;

	/** 0 = smooth, steady wind (sea). 1 = ragged, punchy, changing direction (city). Higher: stronger, shorter gusts. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Gustiness", ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1", EditCondition = "Mode == EWindProfileMode::Simple"))
	float Gustiness = 0.5f;

	/** How many big gusts sweep through per minute in a typical wind, on average. They come irregularly: sometimes two in a row, sometimes a long lull. Stronger wind brings them a little more often. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Gusts per minute", ClampMin = "0.5", ClampMax = "30", UIMin = "0.5", UIMax = "10", EditCondition = "Mode == EWindProfileMode::Simple"))
	float GustsPerMinute = 2.4f;

	/**
	 * How much walls, rocks and rooms quiet the wind behind them, and how far that quiet reaches.
	 * 0 = barely, 1 = almost silent in their shadow. A tall wall shelters much further than a low fence.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Shelter of walls", ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1", EditCondition = "Mode == EWindProfileMode::Simple"))
	float WallShelter = 0.7f;

	/** Running into the wind gets louder, running with it quieter, falling makes its own wind. 0 = ignore the player's movement. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Hear the player's movement", ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1", EditCondition = "Mode == EWindProfileMode::Simple"))
	float HearPlayerMovement = 1.f;

	/** How the loudness follows the wind at the ears. Natural is like a real ear; Fixed leaves loudness to the game only. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Loudness follows the wind", EditCondition = "Mode == EWindProfileMode::Simple"))
	EWindLoudnessResponse LoudnessFollowsWind = EWindLoudnessResponse::Natural;

	/** How much louder the ear facing the wind is. 0 = both ears the same (only walls make one side louder). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Ear facing the wind", ClampMin = "0", ClampMax = "1", UIMin = "0", UIMax = "1", EditCondition = "Mode == EWindProfileMode::Simple"))
	float EarFacingWind = 0.5f;

	/** Works out the physics numbers from the Simple knobs (Advanced rows come back unchanged). The plugin uses this copy. */
	FWindProfileRow Resolved() const;

	/** Gusts per minute this row really gives in a typical wind (call on a resolved row). */
	float GustsPerMinuteActual() const;

	/** Roughness length (m) of a terrain type, the number behind the Terrain knob. */
	static float TerrainRoughness_m(EWindTerrain InTerrain);

	/** Displacement height (m) of a terrain type: where the trees or the roofs lift the wind, 0 for open ground. */
	static float TerrainDisplacement_m(EWindTerrain InTerrain);


	// ---- Listener probe --------------------------------------------------------------

	/** Seconds between geometry probes. The MetaSound graph smooths over 0.5 s anyway. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (ClampMin = "0.02"))
	float ProbeInterval_s = 0.2f;

	/** Horizontal rays around the camera. Must be a multiple of 4 (channel test pairs opposite rays). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (ClampMin = "4"))
	int32 RayCount = 8;

	/** Beyond this distance a wall no longer shelters the listener. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (ClampMin = "100"))
	float RayLength_cm = 1500.f;

	/** A wall closer than this closes the direction completely. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (ClampMin = "0"))
	float NearDist_cm = 200.f;

	/** Gain of a singing reactor hidden behind a wall. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float HiddenEdgeGain = 0.3f;

	// ---- Mean wind -------------------------------------------------------------------

	/** Wind speed in m/s at intensity 0. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Wind at intensity 0 (calm), m/s", ToolTip = "Wind speed when the game says 0. About: 2 light air, 5 breeze, 10 fresh, 15 strong, 25 storm.", ClampMin = "0"))
	float WindMin_ms = 4.f;

	/** Wind speed in m/s at intensity 1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Wind at intensity 1 (strongest), m/s", ToolTip = "Wind speed when the game says 1. About: 10 fresh, 15 strong, 20 gale, 30 storm.", ClampMin = "0"))
	float WindMax_ms = 16.f;

	/** Where the wind blows to (yaw, degrees) when no provider gives a direction. 90 = +Y. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Wind direction without a wind arrow, degrees", ToolTip = "Where the wind blows to when the level has no Wind Directional Source. 0 = +X, 90 = +Y."))
	float BaseYaw_deg = 70.f;

	// ---- Gust fronts -----------------------------------------------------------------

	/** Seconds between front updates. The 3D layer moves, so this is faster than the probe. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (ClampMin = "0.01"))
	float FrontInterval_s = 0.05f;

	/** Pause between gusts, seconds (scaled x1.6 at intensity 0, x0.7 at intensity 1). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0"))
	float IntervalMin_s = 8.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0"))
	float IntervalMax_s = 20.f;

	/** Each gust deviates from the mean direction by up to this many degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "180"))
	float YawJitter_deg = 35.f;

	/** The front travels from -Span to +Span along the wind, measured from the listener at gust start. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (ClampMin = "100"))
	float Span_cm = 6000.f;

	/** Fade-in and fade-out length at both ends of the path (fade-out by distance to the end). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (ClampMin = "1"))
	float FadeDist_cm = 1500.f;

	/** Width of the steep leading edge. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (ClampMin = "1"))
	float LeadWidth_cm = 400.f;

	/** Width of the long tail behind the front. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (ClampMin = "1"))
	float TailWidth_cm = 1500.f;

	/** The 3D layer never goes further than this from the listener along the wind. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (ClampMin = "0"))
	float ApproachMax_cm = 3000.f;

	/** The 3D layer travels this much above the camera. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts")
	float Height_cm = 150.f;

	/** 1 = physical speed. Below 1 the front is easier to follow on camera. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Gust wave speed (1 = real)", ToolTip = "How fast a gust travels across the level. 1 = with the wind, like in life; 0.5 = twice slower, easier to film.", ClampMin = "0.05"))
	float SpeedScale = 1.f;

	/** Legacy gusts only (TurbulenceIntensity = 0): strength uniform in [StrengthMin, 1]. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (ClampMin = "0", ClampMax = "1"))
	float StrengthMin = 0.6f;

	/**
	 * Turbulence intensity Iu = sigma_u / U of the terrain: ~0.1 open sea, 0.15-0.2 open country, 0.25-0.35 town.
	 * > 0 switches to physical gusts: intervals of a Poisson process (mean = (IntervalMin_s + IntervalMax_s) / 2),
	 * gust excess = peak factor g ~ N(3, 0.6) x Iu (strength 1 = 0.6, i.e. g = 3 at Iu = 0.2), direction ~ N(0, atan(0.75 Iu)).
	 * 0 = the legacy uniform draws.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "0.6"))
	float TurbulenceIntensity = 0.2f;

	/** Duration of one gust, s (the WMO gust is 3 s). > 0: the front is U x duration long (25 % lead, 75 % tail). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0"))
	float GustDuration_s = 3.f;

	/**
	 * Width of a gust front across the wind as a multiple of its length along the wind (default 1.5 -> ~50 m wide in
	 * average wind). 0 = infinite plane. Simple mode: wider in smooth wind, narrower in ragged wind (from Gustiness).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Gusts", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "10"))
	float FrontWidthFactor = 1.5f;

	/** Local wind speed in full lee of a wall or under a roof, as a fraction of the mean (Wind.Speed is local). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float LeeSpeedFactor = 0.35f;

	/**
	 * Roughness length z0 of the terrain, m: 0.0002 sea, 0.03 open country, 0.1 farmland, 0.5-1 town. The wind grows
	 * with height as ln(z / z0) (log profile), so on a tower it is stronger than at ear height. 0 = no height effect.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0"))
	float RoughnessLength_m = 0.03f;

	/** Height above ground where WindMin_ms / WindMax_ms hold, m (ear height). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (ClampMin = "0.5"))
	float ReferenceHeight_m = 2.f;

	/**
	 * Displacement height d of the terrain, m: about 0.7 x the height of the trees or the buildings (0 for open ground).
	 * The wind grows as ln((z - d) / z0): among trees or houses it stays low up to about their tops, then picks up.
	 * Simple mode takes it from Terrain (town 5, forest 10, city 15).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "100"))
	float DisplacementHeight_m = 0.f;

	/**
	 * Lee length in obstacle heights: behind an obstacle H high the shelter fades out over LeeLengthFactor x H
	 * (x (1 - porosity) for a fence that lets air through). Real lees reach 5-10 heights. Simple mode: from Shelter of walls.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0.5", ClampMax = "20"))
	float LeeLengthFactor = 8.f;

	/**
	 * Radius of the 8-point terrain relief ring around the listener, m (sampled once per second on TerrainTraceChannel).
	 * 0 disables terrain relief (hilltop speed-up / hollow shelter). Simple mode keeps 60 m.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "500"))
	float TerrainSampleRadius_m = 60.f;

	/**
	 * Jackson-Hunt crest speed-up factor: 1 + TerrainSpeedUp * dH / TerrainSampleRadius_m, clamped to 0.5..1.8
	 * (1.6 gives ~1.6 * H / L on hilltops; lee slopes behind a ridge are sheltered too). 0 disables terrain relief. Simple mode keeps 1.6.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "5"))
	float TerrainSpeedUp = 1.6f;

	/** How much the listener's own motion adds to the airflow at the head: 1 = physical, 0 = ignore movement. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float MovementAirflow = 1.f;

	/**
	 * Loudness law of the wind bed: Wind.Intensity = 0.6 x (airflow at the head / speed at intensity 0.6) ^ exponent.
	 * 2 = physical (pressure ~ speed squared: +12 dB per doubling). 0 = send the game's intensity unchanged.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "4"))
	float LoudnessExponent = 2.f;

	/** How far the ear facing the airflow is pushed into Wind.Balance (0 = geometry only). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float WindSideBalance = 0.5f;

	/** A ceiling lower than this above the listener counts as a roof (indoors). 0 = no roof test. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (ClampMin = "0"))
	float RoofHeight_cm = 1500.f;

	/** Ceiling openness (Sky) below this counts as indoors when OmniOpen is also below RoomOpenThreshold. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float RoomSkyThreshold = 0.3f;

	/** Mean horizontal openness (OmniOpen) below this counts as enclosed (a room) when under a roof. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float RoomOpenThreshold = 0.4f;

	/** Horizontal ray openness above this among closed neighbours counts as a room opening (window, door, slit). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float OpeningRayThreshold = 0.6f;

	/** Wake-suction share for a downwind/crosswind opening relative to a windward one (w = lerp(share, 1, cos^2)). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float DownwindOpeningShare = 0.2f;

	/** Transmission multiplier for 1-bounce coupled rooms (open doorway leading into a windowed neighbour room). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "1"))
	float SecondaryOpeningScale = 0.35f;

	/** Half-angle (deg) of the 4 peripheral rays in the 5-ray upward sky cone (smooths balconies, overhangs, skylights). 0 = single vertical ray. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "60"))
	float SkyConeAngle_deg = 25.f;

	/** Max longitudinal Venturi speed-up factor in narrow canyons aligned with the wind (1.0 = off, 1.20 = +20% speed). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "1", ClampMax = "1.6"))
	float ChannelVenturiMax = 1.20f;

	/** Room openings narrower than this (m) whistle by Strouhal using their width as diameter. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0.01", ClampMax = "0.5"))
	float SlitMaxWidth_m = 0.10f;

	/** Scales how strongly room openings drive Wind.Opening and Helmholtz buffeting/resonance depth. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Advanced|Listener", meta = (EditCondition = "Mode == EWindProfileMode::Advanced", ClampMin = "0", ClampMax = "2"))
	float RoomOpeningGain = 1.0f;

	/** Gust sequence seed. The same seed gives the same gusts (wind.Seed overrides it). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Simple", meta = (DisplayName = "Random seed (same number = same gusts)", ToolTip = "Change it for another sequence of gusts; keep it to repeat a good take."))
	int32 Seed = 1234;
};

/** What every consumer (audio, visuals, gameplay) gets from SampleWind. */
USTRUCT(BlueprintType)
struct WINDFIELD_API FWindSample
{
	GENERATED_BODY()

	/** Unit vector the wind blows towards (horizontal). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector Direction = FVector::ForwardVector;

	/** Mean wind speed, m/s. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Speed_ms = 0.f;

	/** Mean wind intensity 0..1. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Intensity = 0.f;

	/** Gust front strength at the sampled point, 0..1. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float FrontGust = 0.f;
};

/**
 * Average CPU cost of the wind per frame. The wind works in steps (gust front 20 times a second, geometry probe 5 times a second),
 * so the cost of the last step says little about a frame: frames with nothing to do count too, as zero.
 */
struct FWindCostMeter
{
	/** Game seconds in one average. */
	static constexpr float Window_s = 1.f;

	/** Call once per frame. */
	void AddFrame(double Cost_ms, float DeltaTime)
	{
		Sum_ms += Cost_ms;
		++Frames;
		Elapsed_s += DeltaTime;
		const bool bWindowDone = Elapsed_s >= Window_s;
		if (bWindowDone || !bHasWindow)
		{
			// Until the first window is over, show what there is so far.
			Average_ms = static_cast<float>(Sum_ms / Frames);
		}
		if (bWindowDone)
		{
			bHasWindow = true;
			Sum_ms = 0.0;
			Frames = 0;
			Elapsed_s = 0.f;
		}
	}

	float GetAverage_ms() const { return Average_ms; }

private:
	double Sum_ms = 0.0;
	int32 Frames = 0;
	float Elapsed_s = 0.f;
	float Average_ms = 0.f;
	bool bHasWindow = false;
};

/** The gust front currently crossing the world: a plane moving along Direction. */
USTRUCT(BlueprintType)
struct WINDFIELD_API FWindFront
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	bool bActive = false;

	/** Sequence number of the gust (with the seed it fully defines the gust). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	int32 Index = 0;

	/** Listener position at gust start; positions along the wind are measured from here. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector Origin = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	FVector Direction = FVector::ForwardVector;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Yaw_deg = 0.f;

	/** Front position along Direction relative to Origin, cm. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Position_cm = 0.f;

	/** Current amplitude = Strength x Ramp. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Amplitude = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Strength = 0.f;

	/** Front speed, cm/s. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float Speed_cms = 0.f;

	float LeadWidth_cm = 400.f;
	float TailWidth_cm = 1500.f;

	/** Lateral center offset of the band along Right(), cm (deterministic per gust and seed). */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float LateralOffset_cm = 0.f;

	/** Lateral 1/e half-width of the band, cm. <= 0 keeps an infinite plane across the wind. */
	UPROPERTY(BlueprintReadOnly, Category = "Wind")
	float HalfWidth_cm = 0.f;

	/** Distance of a point along the wind, measured from Origin. */
	float Along(const FVector& Point) const { return FVector::DotProduct(Point - Origin, Direction); }

	/** Unit horizontal vector to the right of Direction: (-Dir.Y, Dir.X, 0). Matches HLSL MF_WindFront. */
	FVector Right() const { return FVector(-Direction.Y, Direction.X, 0.f); }

	/** Distance of a point across the wind (along Right), measured from Origin. */
	float Cross(const FVector& Point) const
	{
		const FVector Delta = Point - Origin;
		return static_cast<float>(-Delta.X * Direction.Y + Delta.Y * Direction.X);
	}

	/** Front strength at (AlongDist, CrossDist): A * exp(-(X/W)^2) * exp(-((C - LateralOffset)/HalfWidth)^2). */
	float ProfileAt(float AlongDist, float CrossDist = 0.f) const
	{
		if (!bActive || Amplitude <= 0.f)
		{
			return 0.f;
		}
		const float X = AlongDist - Position_cm;
		const float W = FMath::Max(1.f, X > 0.f ? LeadWidth_cm : TailWidth_cm);
		const float R = X / W;
		float Value = Amplitude * FMath::Exp(-R * R);
		if (HalfWidth_cm > 0.f)
		{
			const float C = (CrossDist - LateralOffset_cm) / HalfWidth_cm;
			Value *= FMath::Exp(-C * C);
		}
		return FMath::Clamp(Value, 0.f, 1.f);
	}

	/** Front strength at a world point (both along and across the wind). */
	float ProfileAt(const FVector& Point) const { return ProfileAt(Along(Point), Cross(Point)); }
};
