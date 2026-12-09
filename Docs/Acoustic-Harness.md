# WindField — Acoustic Walkthrough Harness, Test Scenes & Loudness Calibration

[Русская версия](Acoustic-Harness.ru.md) · [Plugin README](../README.md) · [Explained (interactive)](WindField-Explained.html)

Reproducible PIE walkthrough harness and offline ITU-R BS.1770-4 / psychoacoustic QA pipeline for **Wind Field**: drives a pawn continuously across walkable test routes, captures bit-exact dual WAV streams + 20 Hz telemetry, and validates loudness headroom, gust surge, spectral harshness, transition artifacts, and spatial/acoustic contrasts.

---

## 1. Background Game-Wind Calibration

Physical wind buffeting on a microphone ($p \propto \rho U^2$, +12 dB per speed doubling) overwhelms a game mix (dialogue at −18…−20 LUFS, music at −20…−22 LUFS). In games, a convincing gust is carried by **timbral opening, Strouhal cable pitch rise, and 3D front motion**, while broadband amplitude stays bounded as a background bed.

### Root causes caught by the baseline ("before") walkthroughs
1. **Gust front double-counting:** `Wind.GustEnvelope` (Stage C) already incorporates passing fronts, while `Wind.FrontGust` (unclamped up to `1.64`) simultaneously boosted `Level` in Block 7 via `FrontBoost = 1.0`.
2. **Quadratic `HeadIntensity` (`LoudnessFollowsWind = Natural`):** sprinting into wind, 20 m rooftops, or hill crests routinely pegged `Wind.Intensity` at `2.0` (+12.8 dB above calm field).
3. **Unclamped Body LPF `MapRange` in `MS_Amb_Wind`:** `Level > 1` opened the Pink Noise LPF to 6–9 kHz.
4. **Linear pan boost (`1.5 / 0.3`) and no `Level` ceiling:** raw `MS_Amb_Wind` clipped (`+0.22 dBTP`, 5 clips).
5. **3D `MS_Amb_GustFront` (`Gain_dB = -3`, unclamped `S`):** added up to `+3.6 LU` of high-frequency `S²` rustle on top of the 2D bed.

### Applied calibration (scripted & reproducible)
- **`DT_WindProfile.csv`** (`reimport_wind_profile.py`): `LoudnessFollowsWind = Gentle` (`LoudnessExponent = 1`; `Natural` remains available in *Wind Designer*).
- **`MS_Amb_Wind`** (`Scripts/calibrate_wind_mix.py`) & **`MSP_WindGeometry`** (`Scripts/make_wind_patch.py`): `FrontBoost = 0.30`, `Gain_dB = 9.0`, `Brightness_Hz = 950`, clamped Body LPF `MapRange` (`0.70…1.75`), balanced panning (`1.18…0.50`), `Level` ceiling `Clamp(0…0.85)`, and 3-voice chorus ceiling (`EdgeLevel = 0.16`, `EdgeGain Clamp(0…0.35)`).
- **`MS_Amb_GustFront`** (`Scripts/make_wind_gust_front.py`): `Gain_dB = -10.0`, `Flutter = 0.25`, `Clamp(S, 0…1)`.

---

## 2. Before / After Walkthrough Measurements (48 kHz, BS.1770-4)

Dual capture: `mix_ambience.wav` (`SMX_Ambience` = `MS_Amb_Wind` + 3D `MS_Amb_GustFront`) and `bed_wind.wav` (isolated 32-bit float stereo output of `MS_Amb_Wind` via `AAudioDebugMonitor::StartWavCapture`).

| Scene / Scenario | Pass | Verdict | Int LUFS (`mix`) | `M_max` (`mix`) | True Peak (`mix`) | True Peak (`bed`) | Clips (`bed`) | Gust surge vs open | Acoustic contrasts |
|---|---|---|---:|---:|---:|---:|---:|---:|---|
| **`L_WindField`** (`main_walk`, `Default` + `Zone_Storm`) | Before | **FAIL** | −31.29 | **−15.44** | **−2.78 dBTP** | **+0.22 dBTP** | **5** | **+18.47 LU** | mixed with transit |
| **`L_WindField`** (`main_walk`) | After | **PASS** | −35.97 | **−22.90** | **−12.37 dBTP** | **−9.37 dBTP** | **0** | **+13.23 LU** (in `Zone_Storm`) | open → bunker **+11.52 LU** |
| **`L_Wind_UrbanRooms`** (`urban_rooms`, `City`) | Before | **FAIL** | −31.00 | **−14.29** | **−2.04 dBTP** | −4.90 dBTP | 0 | **+14.78 LU** | mixed with transit |
| **`L_Wind_UrbanRooms`** (`urban_rooms_v2`, post-v2.0) | After | **PASS (20/20)** | −35.02 | **−25.79** | **−14.96 dBTP** | **−13.19 dBTP** | **0** | **+5.72 LU** | upwind vs closed **+25.23 LU**, vs downwind **+18.94 LU**, 1 m fence vs 8 m wall **+7.89 LU**, 2.5 cm slit **1196 Hz**, speech `−45.5 dBFS`, small-speaker `−1.67 LU` |
| **`L_Wind_TerrainStorm`** (`terrain_storm`, `Storm`) | Before | PASS | −30.64 | −19.37 | −9.51 dBTP | −6.50 dBTP | 0 | +14.56 LU | crest vs hollow +7.53 LU |
| **`L_Wind_TerrainStorm`** (`terrain_storm`) | After | **WARN (0 FAIL)** | −35.46 | **−22.08** | **−12.35 dBTP** | **−9.34 dBTP** | **0** | **+14.11 LU** | crest vs hollow **+5.41 LU** |
| **`L_Wind_ChaosStress`** (`chaos_stress`, 11 stress cases + Storm canyon) | Before (audit) | **FAIL** | −31.15 | **−13.68** | **−6.59 dBTP** | **−3.58 dBTP** | 0 | **+22.58 LU** | canyon 39.7% 2–5 kHz; hallway −38.5 LUFS; floor 3–5 `hf` collapse |
| **`L_Wind_ChaosStress`** (`chaos_stress`, post-polish) | After | **PASS (17/17)** | −33.96 | **−24.60** | **−12.24 dBTP** | **−9.50 dBTP** | **0** | **+10.39 LU** | canyon **17.9%** 2–5 kHz; porch **−42.1** vs hallway **−55.9 LUFS**; speech `−44.4 dBFS`, small-speaker `−1.46 LU` |
| **`L_Wind_Empty`** (`empty_baseline`, empty world + void edge) | After | **PASS (17/17)** | −34.23 | **−29.50** | **−15.58 dBTP** | **−12.58 dBTP** | **0** | **+5.41 LU** | centroid **209 Hz**, void **`hf = 1.00`**, speech `−44.1 dBFS`, small-speaker `−1.68 LU` |
| **`L_Wind_UrbanRooms`** (`urban_rooms_v21_reg`, post-v2.1) | After (v2.1) | **PASS (20/20)** | −34.93 | **−26.39** | **−16.00 dBTP** | **−13.71 dBTP** | **0** | **+5.08 LU** | upwind vs closed **+13.98 LU**, vs downwind **+9.93 LU**, 1 m fence vs 8 m wall **+2.52 LU** |
| **`L_Wind_ChaosStress`** (`chaos_stress_v21_reg`, post-v2.1) | After (v2.1) | **PASS (17/17)** | −33.85 | **−24.51** | **−10.83 dBTP** | **−7.82 dBTP** | **0** | **+10.12 LU** | max harshness **7.9%**; blind hallway **−56.0 LUFS** (`Opening = 0`), porch **−46.0 LUFS** |
| **`L_Wind_ComplexBuilding`** (`complex_building_v22_native`, 4-storey + glass + balcony + basement) | After (v2.2, native) | **0 clips / 0 artifacts** | −35.03 | **−24.17** | **−11.69 dBTP** | **−8.8 dBTP** | **0** | +14.6 LU (indoor→roof range) | balcony **−38.4** vs room **−42.9 LUFS** (**+4.5 LU** fixed); glass room **−37.8 LUFS** (`Exp 0.092`); stereo corr `+0.040` |
| **`L_Wind_UrbanRooms`** (`urban_rooms_v22_sample`, custom `MS_Amb_Wind_Sample`) | After (v2.2, sample) | **PASS** | −34.83 | **−25.75** | **−13.15 dBTP** | — | **0** | within **0.02 LU** of native | `MS_Amb_Wind_Sample` matches native `MS_Amb_Wind` within **0.01–0.03 LU** across `main_walk`, `urban_rooms`, `complex_building` |

Zero sample clicks, zero abrupt 50 ms envelope jumps, DC `< 0.0003`, stereo correlation `+0.014…+0.047` across all 9 v2.2 runs (6 native + 3 custom sample), **40/40 `WindField.*` automation tests PASS**, and standalone **`RunUAT BuildPlugin`** (Win64 Editor + Game Dev + Game Shipping) verified.

---

## 3. Walkable Test Scenes & CLI Usage

Rebuild the walkable test scenes via `TechSD_UE5/Scripts/build_wind_test_scenes.py` and the two extreme diagnostic scenes via `TechSD_UE5/Scripts/build_wind_stress_scenes.py` (without `-nullrhi`):
- `/Game/Maps/L_WindField` — main showcase (+ walkable 20 m rooftop ramp `A_Building_Ramp`).
- `/Game/Maps/L_Wind_UrbanRooms` — open plaza, 1 m fence vs 8 m wall, 3 m slatted fence (`Porosity 0.4`), urban canyon + cables, 4 rooms (upwind/downwind/closed/2.5 cm door slit), walkable 20 m rooftop + antenna.
- `/Game/Maps/L_Wind_TerrainStorm` — flat `WindGround`, windward slope, +20 m crest + power-line lock-in, lee slope, −18 m hollow basin with walkable ramps, 100-rod HISM chorus, and `Zone_Storm` (`Storm`, `I = 0.90`).
- `/Game/Maps/L_Wind_ChaosStress` — 11 stress cases: head-spin pillar cluster, 85%-porous cage, doorway threshold, sealed 16 m interior hallway, 2.8 m covered porch overhang, dual-slit Helmholtz room, 5-storey multi-slab tower, equal-priority overlapping `City`/`Storm` zones, 160+ reactor Storm canyon with 2 overlapping fronts, and 15 m bunker-to-ridge teleport snap.
- `/Game/Maps/L_Wind_Empty` — minimal world without `WindDirectionalSource`/`WindGround`, testing empty-field spectral balance and void height fallback.
- `/Game/Maps/L_Wind_ComplexBuilding` (`build_wind_building_scene.py`) — 4-storey multi-room building with multi-window hall, 1-bounce coupled inner rooms, closed panoramic glass (`AcousticTransmission = 0.35`), covered upwind balcony, high-floor slits, rooftop skylight, and subterranean basement with high hopper window.

Available `--scenario` values: `main_walk`, `urban_rooms`, `terrain_storm`, `chaos_stress`, `empty_baseline`, `complex_building`.

```powershell
# 1. Run PIE walkthrough (writes WAVs + telemetry.jsonl to TechSD_UE5/Saved/WindHarness/<scenario>_<tag>/)
& "<UE_5.5>\Engine\Binaries\Win64\UnrealEditor.exe" `
  "<ProjectRoot>\TechSD_UE5\TechSD_UE5.uproject" /Game/Maps/L_Wind_UrbanRooms `
  -ExecCmds="py <ProjectRoot>/TechSD_UE5/Scripts/run_wind_harness.py --scenario urban_rooms --tag test" `
  -ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0 -nosplash -nop4

# 2. Run offline BS.1770-4 / True Peak / artifact analysis
py -3 <ProjectRoot>/tools/sound/analyze_wind_run.py <ProjectRoot>/TechSD_UE5/Saved/WindHarness/urban_rooms_test --profile City
```
