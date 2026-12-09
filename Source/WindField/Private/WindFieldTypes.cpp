#include "WindFieldTypes.h"

float FWindProfileRow::TerrainRoughness_m(EWindTerrain InTerrain)
{
	// Roughness lengths of the Davenport classification (WMO), m.
	switch (InTerrain)
	{
	case EWindTerrain::Sea:       return 0.0002f;
	case EWindTerrain::Sand:      return 0.005f;
	case EWindTerrain::OpenField: return 0.03f;
	case EWindTerrain::Farmland:  return 0.1f;
	case EWindTerrain::Town:      return 0.5f;
	case EWindTerrain::Forest:    return 1.0f;
	case EWindTerrain::City:      return 2.0f;
	default:                      return 0.03f;
	}
}

float FWindProfileRow::TerrainDisplacement_m(EWindTerrain InTerrain)
{
	// d ~ 0.7 x the height of the roughness elements: low houses ~7 m, trees ~14 m, city blocks ~21 m.
	switch (InTerrain)
	{
	case EWindTerrain::Town:   return 5.f;
	case EWindTerrain::Forest: return 10.f;
	case EWindTerrain::City:   return 15.f;
	default:                   return 0.f;
	}
}

float FWindProfileRow::GustsPerMinuteActual() const
{
	// Start to start in a typical wind (intensity 0.6), from the numbers the plugin really uses.
	const float WaveSpeed = FMath::Max(FMath::Lerp(WindMin_ms, WindMax_ms, 0.6f) * SpeedScale, 0.5f);
	const float Crossing = 2.f * Span_cm / 100.f / WaveSpeed;
	const float Pause = 0.5f * (IntervalMin_s + IntervalMax_s) * FMath::Lerp(1.6f, 0.7f, 0.6f);
	return 60.f / FMath::Max(Crossing + Pause, 0.5f);
}

FWindProfileRow FWindProfileRow::Resolved() const
{
	FWindProfileRow R = *this;
	if (Mode != EWindProfileMode::Simple)
	{
		return R;
	}

	// Terrain -> roughness and displacement for the height profile.
	R.RoughnessLength_m = TerrainRoughness_m(Terrain);
	R.DisplacementHeight_m = TerrainDisplacement_m(Terrain);

	// Gustiness -> turbulence intensity 0.06 (sea) .. 0.35 (city), gusts shorter and wandering more when gustier.
	// 0.5 gives Iu 0.2, the open-country value.
	const float G = FMath::Clamp(Gustiness, 0.f, 1.f);
	R.TurbulenceIntensity = FMath::Lerp(0.06f, 0.35f, G);
	R.GustDuration_s = FMath::Lerp(4.5f, 2.f, G);
	R.YawJitter_deg = FMath::Lerp(15.f, 45.f, G);
	// Smooth wind carries wide coherent fronts; ragged turbulent wind breaks into narrower bands (G = 0.5 -> 1.5 default).
	R.FrontWidthFactor = FMath::Lerp(2.2f, 0.8f, G);

	// Gusts per minute, start to start, in a typical wind (intensity 0.6): a gust first crosses the level (2 x Span at
	// the gust wave speed), then the pause runs (scaled x1.06 at intensity 0.6). Frequent gusts get a shorter path,
	// down to 25 m, so the knob means what it says; GustsPerMinuteActual() reports what is reachable.
	const float Period = 60.f / FMath::Clamp(GustsPerMinute, 0.5f, 30.f);
	const float WaveSpeed = FMath::Max(FMath::Lerp(WindMin_ms, WindMax_ms, 0.6f) * SpeedScale, 0.5f);   // m/s
	const float MaxSpan_m = 0.35f * Period * WaveSpeed;          // crossing takes at most 70 % of the period
	R.Span_cm = FMath::Clamp(MaxSpan_m * 100.f, FMath::Min(2500.f, Span_cm), Span_cm);
	const float Crossing = 2.f * R.Span_cm / 100.f / WaveSpeed;
	const float MeanPause = FMath::Max(Period - Crossing, 1.f) / FMath::Lerp(1.6f, 0.7f, 0.6f);
	R.IntervalMin_s = 0.6f * MeanPause;
	R.IntervalMax_s = 1.4f * MeanPause;

	// Shelter of walls -> how slow the flow is in the lee and how much a wall hides a singing element.
	// 0.7 gives the demo values (lee speed 0.35, hidden element x0.3).
	const float S = FMath::Clamp(WallShelter, 0.f, 1.f);
	R.LeeSpeedFactor = FMath::Lerp(0.8f, 0.15f, S);
	R.HiddenEdgeGain = FMath::Lerp(0.6f, 0.15f, S);
	// ... and how far the lee reaches behind an obstacle: 4 heights (barely) .. 10 heights; 0.7 gives ~8.
	R.LeeLengthFactor = FMath::Lerp(4.f, 10.f, S);

	// Terrain relief uses fixed Jackson-Hunt defaults in Simple mode (no extra Simple knobs).
	R.TerrainSampleRadius_m = 60.f;
	R.TerrainSpeedUp = 1.6f;

	// Rooms and openings: fixed perceptual thresholds in Simple mode; opening/thump gain follows WallShelter.
	R.RoomSkyThreshold = 0.3f;
	R.RoomOpenThreshold = 0.4f;
	R.OpeningRayThreshold = 0.6f;
	R.DownwindOpeningShare = 0.2f;
	R.SlitMaxWidth_m = 0.10f;
	R.RoomOpeningGain = FMath::Lerp(0.4f, 1.25f, S);

	R.MovementAirflow = FMath::Clamp(HearPlayerMovement, 0.f, 1.f);
	R.LoudnessExponent = LoudnessFollowsWind == EWindLoudnessResponse::Natural ? 2.f
		: (LoudnessFollowsWind == EWindLoudnessResponse::Gentle ? 1.f : 0.f);
	R.WindSideBalance = FMath::Clamp(EarFacingWind, 0.f, 1.f);
	return R;
}
