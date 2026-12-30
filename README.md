# Wind Field — a shared wind for audio, visuals and gameplay (UE 5.5)

[Русская версия](README.ru.md) · [Sound Designer Handbook](Docs/SoundDesigner-Handbook.md) · [Acoustic Harness](Docs/Acoustic-Harness.md) · [Illustrated explainer (RU)](Docs/WindField-Explained.html)

One wind per world. Sound, foliage, VFX and gameplay all ask the same function, so a gust can never blow
across the trees. Audio consumes the wind instead of owning it. Integration happens in tiers, and each tier
is useful on its own.

- **Geometry-aware listener.** 8 rays and one up give `Exposure` (shelter: the side the wind comes from weighs
  most, a roof makes it a room), `Channel` (draft in a passage), `Balance` (open side) and the local wind speed,
  measured from the point the game hears from.
- **Singing reactors.** Thin elements sing at the Strouhal frequency f = 0.2·U/d. You mark a mesh asset once,
  not every actor: plain meshes, instanced meshes (ISM / HISM), foliage and PCG output all sing.
- **Travelling gust fronts & unified gust envelope.** A finite-width gust band (`FrontWidthFactor × length`,
  shifted laterally by seed) moves along the wind at the wind speed, with a steep leading edge and long tail.
  A single deterministic von Kármán turbulence envelope (`Wind.GustEnvelope` + `MPC_Wind`) combines background
  turbulence with passing fronts, so the wind bed, materials and gameplay breathe in sync.
- **Contract for sound designers.** The MetaSound parameter interface `Wind` uses the same registry as the
  engine's `UE.Attenuation`; the patch `MSP_WindGeometry` turns it into sound with one node.
- **Physical gusts.** Poisson arrivals, gust strength from the terrain's turbulence intensity, direction spread
  from the lateral turbulence, gust length = wind speed x gust duration (2–4.5 s, set by Gustiness).
- **Deterministic.** The gust sequence depends only on the seed, so there is nothing to replicate.

## Where the wind comes from, where it goes

In Unreal the wind is usually set in four places. The plugin reads the first two and writes to the last two,
so it fits whatever the project already has:

| Place | Who sets it | Wind Field |
|---|---|---|
| `WindDirectionalSource` actor (SpeedTree foliage, Chaos cloth) | level, tech art | **reads** the direction (and the strength, by `WindSourceUsage`) |
| Weather system: presets in a Data Asset or table, area volumes, Sequencer | game, designers | **reads** through `IWindProvider` + `SetProvider`; presets = rows of the profile table; areas = **Wind Zone** actors; Sequencer = an event track calling `SetIntensity` / `TriggerGust` / `SetProfileRow` |
| Material Parameter Collection (grass, foliage, cloth materials) | tech art | **writes** `MPC_Wind` (or yours): the mean wind, the current front (including lateral band) and the gust envelope |
| Niagara Parameter Collection (VFX) | VFX | **writes** the same four vectors and scalar `WindGustEnvelope` |

## Integration tiers

| Tier | Do | Get |
|---|---|---|
| 0 | Enable the plugin. Add **Wind Listener** to the actor that plays your wind bed. Add the **Wind** interface to that MetaSound and drop in **MSP_WindGeometry** (or wire your own) | The bed hears geometry: sheltered, draughty, one-sided. Fronts drive `Wind.FrontGust` |
| 1 | Mark cable, antenna and rod meshes: open **Tools → Wind Reactor Setup** to scan the **Current Scene** or **Whole Project** and batch-configure diameter, axis, resonance, instance jitter and glow (or edit Static Mesh → Asset User Data → **Wind Reactor User Data** / call `UWindFieldEditorLibrary::FindSceneReactorCandidates`, `FindReactorCandidates`, `SetMeshReactorData`) | Every instance sings at its own Strouhal note and rises on a front. With `GlowParameter` it also glows (a MID for plain meshes, per-instance custom data for ISM / HISM). No actors to place |
| 2 | Let the game own the wind: an **AWindDirectionalSource** in the level, or **IWindProvider** on your weather + `SetProvider`. Place **Wind Zone** actors for areas | Fronts follow the foliage's wind; a valley is calmer, a ridge is stormier, a biome switches its profile row |
| 3 | Keep **Parameter Collection** (`MPC_Wind` by default) and/or set a **Niagara Parameter Collection** in the settings; use **MF_WindFront** in materials (example: **M_WindReactor**) | The gust is seen and heard as one event, computed on the GPU per pixel |

## Packaging a game

The plugin has C++ code, so a packaged game has to be compiled together with it. This takes Visual Studio 2022 with the C++ tools, even if you use the Prebuilt archive: its binaries are for the editor only.

- **C++ project:** nothing to do, the plugin is compiled along with the game.
- **Blueprint-only project:** add any C++ class first (**Tools → New C++ Class → None**), then package as usual. Without it, if nothing else in the project needs compiling, Unreal takes its ready-made game program. Your project's plugins are not in it, and the game closes at start with the message `Plugin 'WindField' failed to load because module 'WindField' could not be found`.

The assets chosen in **Project Settings → Plugins → Wind Field** (profile table, gust sound and attenuation, parameter collections) are added to the game by the plugin itself, since 2.4.3.

## Contract: the `Wind` interface (v1.0, v1.1)

Add it in a MetaSound: **Interfaces → Wind** (a new sound gets the latest version, 1.1). All inputs are Float. The
defaults reproduce a plain wind, so a sound with the interface but no listener sounds as it did before.

| Input | Default | Meaning |
|---|---|---|
| `Wind.Intensity` | 0.6 | wind strength **at the ears**: from the airflow at the head (wind minus the listener's motion) by the loudness law; 0.6 when standing in the 0.6 wind, up to 2 |
| `Wind.Speed` | 11.2 | wind speed **at the listener**, m/s: the mean, lower in the lee, indoors and in hollows, higher with height above ground and on hilltops |
| `Wind.Exposure` | 1 | 0 = enclosed, 1 = open. Openness toward where the wind comes from weighs 60 %, all around 40 %; a roof overhead lowers it |
| `Wind.Channel` | 0 | narrow passage (walls on two opposite sides, free across) |
| `Wind.Balance` | 0 | louder side, −1 left … +1 right: the open side (geometry) plus the ear facing the airflow |
| `Wind.EdgeAmount` | 0 | proximity of the nearest singing reactor (×`HiddenEdgeGain` behind a wall) |
| `Wind.EdgeDiameter` | 3 | its diameter, mm |
| `Wind.FrontGust` | 0 | gust front strength at the listener |
| `Wind.EdgeFront` | 0 | gust front strength at the singing reactor |
| `Wind.FrontStrength` | 0 | for the moving 3D gust layer (`FrontSound`) |

v1.1 adds seven inputs. The listener sends them only to sounds on 1.1: `Wind.Edge2*` and `Wind.Edge3*` carry the second
and third singing chorus voices, `Wind.GustEnvelope` carries the unified 0..1 gustiness envelope (when `wind.GustEnvelope`
is 1, otherwise −1 so the graph keeps its internal LFO), `Wind.Opening` carries the directional opening factor (`0..1`
indoors, `0` outdoors), and `Wind.RoomResonance` carries the Helmholtz cavity frequency (Hz, `0` = none).

| Input (v1.1) | Default | Meaning |
|---|---|---|
| `Wind.Edge2Amount`, `Wind.Edge3Amount` | 0 | second and third singing reactor |
| `Wind.Edge2Diameter`, `Wind.Edge3Diameter` | 3 | their effective diameter, mm |
| `Wind.GustEnvelope` | −1 | gustiness envelope from the plugin; −1 = not sent, the graph uses its own gusts |
| `Wind.Opening` | 0 | how much wind enters the room through its openings, 0..1 |
| `Wind.RoomResonance` | 0 | room resonance, Hz; 0 = none |

Smoothing belongs in the graph, not in the plugin: the plugin only measures. Probe values arrive at 5 Hz,
front values at 20 Hz. Recommended smoothing: InterpTo 0.5 s for probe values, 0.15 s for front values.

### Interface versions

A MetaSound stores the exact interface version it declared. A declared version is a contract, so new inputs go
into a new minor version and never into an existing one. Both versions are registered side by side, and a v1.0
sound keeps receiving its ten inputs.

What the engine does with versions (UE 5.5):

- **Interfaces → Wind** and the builder's `add_interface("Wind")` take the **highest** registered version.
  `remove_interface("Wind")` also targets the highest version, so on a v1.0 sound it does nothing.
- **Do not press the X next to Wind on a v1.0 sound.** It also targets 1.1. It leaves the 1.0 declaration in
  place but deletes the ten `Wind.*` inputs and their wires. If it has
  happened, use Undo, or restore the asset from `Saved/Backups`.
- On load the editor tries to upgrade every interface to its highest version. Interfaces registered by plugins
  have no upgrade step, so a sound still on v1.0 logs a handled ensure,
  `Target interface 'Wind v1.1' was out-of-date but interface failed to be updated`, and stays on v1.0. It still
  plays.

Every MetaSound shipped with this release already declares 1.1, so there is nothing to migrate.

### MetaSound patch `MSP_WindGeometry`

`/WindField/MetaSounds/MSP_WindGeometry` does the whole geometry and front part, smoothing included.

- **In:** `Exposure`, `Channel`, `Balance`, `EdgeAmount`, `EdgeDiameter`, `Speed`, `FrontGust`, `EdgeFront` (wire them
  from `Wind.*`), plus `Edge2Amount`, `Edge2Diameter`, `Edge3Amount`, `Edge3Diameter`, `Opening`, `RoomResonance`
  (from Wind 1.1; defaults `0` / `3` / `0` / `0` are safe to leave unwired on 1.0); `Gust` (0..1) and `Intensity` from your bed; `EdgeLevel`.
- **Out:** `Shelter` (body and whistle gain, lifted by `Opening`), `Draft` (gust rate), `Tone` (body cutoff, lifted by `Opening`),
  `GainL` / `GainR` (body channels), `EdgeSig` × `EdgeGain` (the normalized 3-voice singing chorus, into your mixer),
  `FG` (level boost `1 + k·FG`), `U`, `EdgeFreq`, `Edge2Freq`, `Edge3Freq`, `BuffetGain` (Helmholtz `< 30 Hz` modulation),
  `RoomHumSig` × `RoomHumGain` (Helmholtz `>= 30 Hz` bandpass hum).
- The patch declares no interface, so it needs no migration and works in a host on 1.0 or 1.1. The three singing
  voices share a mono mixer normalized by `1 / max(1, EdgeAmount + Edge2Amount + Edge3Amount)` so three voices together
  never exceed one at peak; `MS_Amb_Wind` wires the same room stage directly.

## How the numbers are made

**Shelter (per probe, 5 Hz).** 8 horizontal rays at ear height: each is open by distance `O = clamp((hit distance − 2 m) / 13 m)`.
- `OmniOpen` = the mean of the 8; `UpwindOpen` = the mean weighted by `cos²` of the angle to where the wind comes from.
- **Lee of an obstacle.** On the heaviest upwind rays (up to 3, reaching 60 m) the openness follows the obstacle the
  ray meets. A trace straight down just past its face, from 30 m above the listener's floor, finds its top: height H
  above that floor, distance x. Open = `clamp(x / (LeeLengthFactor × H × (1 − Porosity)))`: an 8 m wall still
  shelters 15 m behind it, a 1 m fence no longer does. `Porosity` comes from **Wind Obstacle User Data** on the mesh
  or on one component (none = 0, solid; a slatted fence or a hedge ~0.4).
- Only a face across the wind casts its lee toward the listener: the lee is blended with the distance openness by
  how much the face points downwind, so a wall along the wind (a canyon side) shelters as before. Over the last 20 %
  of the 60 m the lee fades out, so walking away from a tall wall never jumps to open.
- **Low fences.** When an upwind ray at ear height is open, a ray 0.5 m above the floor looks for a fence below the
  ears (a steep face; a slope of the ground does not count).
- At most 18 traces per probe: 8 rays, 3 low rays, 3 obstacle tops, roof, floor, up to 2 terrain. `wind.Lee.Height 0`
  switches back to the lee by distance and the height above the surface below (A/B).
- One ray up: a ceiling within 3 m gives `Sky = 0`, none within `RoofHeight_cm` gives 1.
- **Exposure and speed factor:**
  `Exposure = Ground × lerp(lerp(0.35, 1, Ground), 1, Sky)` with `Ground = 0.4 OmniOpen + 0.6 UpwindOpen`.
- Local speed factor = `lerp(LeeSpeedFactor, 1, UpwindOpen) × lerp(LeeSpeedFactor, 1, max(Sky, Ground))`; `Wind.Speed`
  = mean speed × this, so reactors in the lee sing lower (f = 0.2·U/d with the local U).
- `Balance` = openness on the right minus on the left (sine-weighted), −1…+1.

**Rooms, openings, narrow slits and Helmholtz resonance (1 Hz refinement).**
- **Enclosure:** when `Sky < RoomSkyThreshold` (`0.3`) and `OmniOpen < RoomOpenThreshold` (`0.4`), the listener is
  indoors (`bInRoom = true`); outdoors `Wind.Opening = 0` and `Wind.RoomResonance = 0` with zero extra traces.
- **Openings and 1 Hz refinement:** contiguous open horizontal rays (`O > OpeningRayThreshold`, default `0.6`) among
  closed walls mark openings (plus re-verification of cached openings and 1 Hz world-cardinal fallback for narrow slits).
  At 1 Hz (or when openings change), each opening is bracketed and bisected (`±2°..±45°`, up to 8 bisection steps for
  slits `<= 3°`) to measure width, vertical traces find height, and an inward edge trace finds wall thickness.
- **Directional admission (`Wind.Opening`):** each opening is weighted toward where the wind comes from by the same
  `cos²` law as `UpwindOpen`, `w = lerp(DownwindOpeningShare, 1, cos²(angle))` (`DownwindOpeningShare = 0.2` for leeward
  wake suction). In `MS_Amb_Wind` / `MSP_WindGeometry`, `Wind.Opening` lifts body `Shelter` (`+0.55`) and `Tone` (`+0.45`)
  so a windward window sounds louder and brighter while a closed room stays quiet and dark; Simple mode scales opening
  strength from `WallShelter`.
- **Closed glass (`AcousticTransmission`):** glass still does not count as an open aperture (`Wind.Opening` gets `0.30 × AcousticTransmission × WindWeight`, with no slit whistle or Helmholtz resonance), but the head airflow admits its share `max(TransmissionScale / 0.30 × 1.5 × (0.6 + 0.4 × WindWeight))`: `0.35` facing upwind gives `0.525` (below an open window's `0.6`), while leeward/crosswind glass keeps `0.357`, so a room behind closed glass softly breathes muffled low wind from any direction. In the car this keeps wind audible inside while standing or driving on any heading without any car-speed contribution (`MovementAirflowScale = 0`).
- **Slit whistles:** openings narrower than `SlitMaxWidth_m` (`0.10 m`) sing by Strouhal (`f = 0.2·U/w`) using slit width
  as diameter and enter the Stage B 3-voice chorus as virtual candidates (no reactor glow).
- **Helmholtz resonance (`Wind.RoomResonance`):** room volume `V` comes from the radial polygon area of closed ray
  distances times ceiling height; combined conductivity `Σ A_k / L_eff_k` with `L_eff = wall + 1.7·√(A/π)` gives
  `f = (343 / 2π) · √(Σ(A/L_eff) / V)`. Typical rooms (`f ≈ 5–20 Hz`) sit below pitch and drive amplitude buffeting in
  the graph (`f < 30 Hz`); small cavities (`f >= 30 Hz`) cross over into a resonant bandpass hum. `wind.Rooms 0` turns it off for A/B.

**Air at the head (every send, 20 Hz).**
- The listener's velocity is taken from the motion of the probe point (pawn, camera, vehicle or cinematic alike). A teleport
  resets it: a step at 120 m/s or faster, or a step over 5 m that the previous frame's motion does not explain, so a slow frame
  in a fast car does not interrupt the wind.
- Airflow = wind × height factor × terrain factor − velocity × `MovementAirflow`; indoors both terms are multiplied by the
  smooth `IndoorAirFactor = max(IndoorShelter, Opening × 0.6, GlassAirflow)` (0.4 s), where `GlassAirflow` is the closed-glass
  share; outdoors it is 1. Running into the wind makes it louder, running with it quieter, falling or riding in calm makes its own wind.
- `Wind.Intensity = 0.6 × (airflow / speed at intensity 0.6) ^ LoudnessExponent`: exponent 2 is physical (pressure
  ∝ speed², +12 dB per doubling), 0 sends the game's intensity unchanged.
- `Wind.Balance = geometry balance + WindSideBalance × side the airflow comes from × airflow strength`.
- Height above the terrain: Landscape collision or anything tagged `WindGround`, found with `TerrainTraceChannel`
  (up to 8 roofs or floors in between are skipped). No terrain under the listener: the surface below (or `ReferenceHeight_m` over void), so
  a level without a landscape behaves as it did. On a roof the wind is the wind that high up.
- Height factor `= ln(z_e / z0) / ln(z_e(ReferenceHeight_m) / z0)`, z0 = `RoughnessLength_m`. `z_e` is a smooth max of
  `z − d` and `max(0.5 m, 2 z0)` over a blend width d, with d = `DisplacementHeight_m` (~0.7 × the height of the trees
  or houses). d = 0 is the plain `ln(z / z0)`. The factor is 1 at the ears, grows steadily through the tops without a
  kink and stops at ×3: on a 20 m roof ×2.4 among houses (d 5 m), ×1.8 in a forest (d 10), ×1.5 in a city (d 15);
  `×3` is reached at about 45, 75 and 95 m.
- **Terrain relief (1 Hz).** An 8-point ring at radius `TerrainSampleRadius_m` (default 60 m) traces down along
  `TerrainTraceChannel` with the same ground rules (Landscape or `WindGround`, skipping up to 2 roofs/floors). From it:
  relative elevation `Δh = terrain under listener − ring mean` and `cos²`-weighted `UpwindSlope = (upwind mean − terrain under listener) / R`.
  Speed multiplier = `clamp((1 + TerrainSpeedUp × Δh / R) × leeSlopeShadow, 0.5, 1.8)` (default `TerrainSpeedUp = 1.6`,
  Jackson–Hunt crest speed-up; smooth lee-slope shelter behind an upwind ridge). It enters both `Wind.Speed` and head
  airflow (`Wind.Intensity`), without double-counting `HeightFactor` (which measures height above local ground).
  No terrain hits → multiplier stays 1. `wind.Terrain 0` turns it off for A/B.

**Reactor orientation, resonance and chorus.** `Wind Reactor User Data` configures how each thin mesh sings:
- **Orientation (`Axis`):** Auto = longest side of the bounds, X / Y / Z, Omni. The singing amount is multiplied by
  the share of the wind across its axis, `sqrt(1 − (axis · wind)²)`: a power line along the wind is silent, across it
  sings; vertical rods sing in any wind.
- **Vortex lock-in resonance (`NaturalFrequency_Hz`, `LockInWidth`, `Harmonics`):** vortex shedding frequency is
  `f_v = 0.2 · U_local / d` (with `U_local` including the passing `EdgeFront` ×1.5 boost). When `NaturalFrequency_Hz`
  f1 > 0, the nearest harmonic `n · f1` (`1 ≤ n ≤ Harmonics`, up to 8) modulates the singing strength with a Gaussian in
  log-frequency of half-width `σ = ln(1 + LockInWidth)` (default `0.15`, ±15 %), fading down to a quiet aerodynamic floor
  (`0.25`, ≈ −12 dB) between harmonics. Inside the ±`LockInWidth` band the pitch locks to `n · f1` and the listener
  sends an effective diameter `d_eff = 0.2 · U_graph / f_locked`, compensating the MetaSound's 2 s `Speed` smoothing,
  canyon `Draft`, and 0.15 s `EdgeFront` ×1.5 ramp so the locked note never drifts. `NaturalFrequency_Hz = 0` keeps pure
  Strouhal singing at any wind speed. Demo settings: power line `SM_WindPowerSpan` (`d = 14 mm`, `f1 = 75 Hz`,
  `Harmonics = 4`, `LockInWidth = 0.15`) swells and fades 3 times across Default wind 4–16 m/s (at 5.25, 10.5 and
  15.75 m/s, with h4 at 21 m/s on gusts).
- **Per-instance thickness jitter (`DiameterJitter`, 0..0.3):** deterministic hash of the instance index spreads
  `Diameter_mm` within `±DiameterJitter` so a field of identical instanced rods (`SM_WindRod`, jitter `0.15`) sings as
  a chord instead of unison.
- **3-voice chorus and glow:** the listener selects up to 3 loudest singing reactors (`proximity × cross-flow × resonance × hidden`)
  with a 1 s minimum hold and +25 % replacement threshold so dense fields never chatter between slots. Voice 1 goes to
  `Wind.EdgeAmount` / `EdgeDiameter` (and `EdgeFront`); voices 2 and 3 go to `Wind.Edge2*` / `Wind.Edge3*` (Wind 1.1).
  All three active singers glow simultaneously (`SetSingingReactors` drives MIDs on plain meshes and
  `PerInstanceCustomData[GlowCustomDataIndex]` on ISM / HISM).

**Gusts (`DrawGust`, per gust index and seed).** With `TurbulenceIntensity` Iu > 0:
- pause before the gust: exponential (a Poisson process) with mean `(IntervalMin_s + IntervalMax_s) / 2`, clamped
  to `[0.3 × Min, 2.5 × Max]`, then ×1.6 in calm … ×0.7 in strong wind;
- strength: peak factor g ~ N(3, 0.6) × Iu / 0.6, so 1.0 on average at Iu 0.2 (open country), ~1.5 at Iu 0.3 (town);
- direction offset: N(0, σ) with σ = atan(0.75 Iu), 8.5° at Iu 0.2, clamped to ±`YawJitter_deg`;
- front length: U × `GustDuration_s` (25 % rising edge, 75 % tail), so stronger wind brings longer gusts;
- **finite lateral width:** across the wind the profile is a Gaussian of total 1/e width `FrontWidthFactor × length`
  (default `1.5`, ~50 m in `Default` wind; `0` = infinite plane; Simple mode sets `lerp(2.2, 0.8, Gustiness)`), centered
  at a deterministic lateral offset `N(0, 0.5)` clamped to `±0.45 × Span_cm`. A zone 60 m to the side stays calm when a
  centered gust passes, and the 3D `FrontSound` layer shifts and attenuates with the band.

Iu = 0 keeps the old uniform draws. The tests `WindField.Gusts.Statistics` and `WindField.Front.LateralWidth` check
all of this.

**Unified gust envelope (`SampleTurbulence_ms`, `ComputeGustEnvelope`, 20 Hz).** Instead of an unrelated LFO in the
MetaSound bed, the subsystem synthesizes a deterministic time series at the listener as a pure function of `(Seed, Time)`:
- integral length scale per EN 1991-1-4: `L_u(z) = 300 × (max(z, 1) / 200)^α`, `α = 0.67 + 0.05 × ln(z0)`, integral
  time scale `T = L_u / U`;
- background turbulence `u'(t)`: spectral sum of 32 log-spaced sinusoids across reduced frequencies `n = f·T` (capped at
  8 Hz for 20 Hz sampling) with von Kármán PSD weights `4·T / (1 + 70.8·n²)^(5/6)` normalized to exact variance
  `σ² = (Iu · U)²` and deterministic phases from `(Seed, k)`;
- unified envelope: `clamp(0.35 + 0.5 · u'/U + 0.65 · FrontGustAtListener, 0, 1)`. Background fluctuation scales with
  `Iu`, while passing fronts rise directly on top of it as the large peaks. Sent as `Wind.GustEnvelope` (Wind 1.1 only;
  `wind.GustEnvelope 0` sends `−1` for legacy LFO A/B), exposed via `GetGustEnvelope()`, and written to `MPC_Wind`.

## Tuning for sound designers

You do not need the physics above to tune the wind. Pick a preset, turn a few knobs and listen while the game is running.

### Where to tune

- **Wind Designer**: `Tools → Wind Designer`. It shows:
  - a preset list;
  - the knobs;
  - a 2-minute picture of the gust envelope (background turbulence + passing fronts);
  - a plain-words summary ("about 2.4 big gusts a minute, a gust lasts about 3 s, about 55 m wide...").

  Buttons:
  - **Copy as new preset** makes your own row;
  - **Use this preset in the game** writes it to the project settings;
  - **Hear it now (in Play)** switches the running game to it;
  - **Save table** saves `DT_WindProfile`.
- **The table itself**: the one set in `ProfileTable` (by default the plugin's `/WindField/Profiles/DT_WindProfile`; duplicate it into your project before editing it). The same knobs are at the top of each row; everything else is folded under *Advanced*.
- **Live**: change a knob while Play is running and the wind changes at once, with no restart. The log prints `Profile 'Default' reloaded from the table (live edit)`. To switch presets from the console, type `wind.Profile Storm`.

### Presets

| Preset | What it is |
|---|---|
| `Default` | Open field, average wind. The demo sounds like this. |
| `Calm` | Quiet day: a light breeze, rare soft gusts. |
| `Coast` | Seaside: steady strong wind, few sharp gusts. |
| `Desert` | Sand or snow plain: wide open, even wind. |
| `Forest` | Inside a forest: weak and broken near the ground, much stronger above the trees. |
| `Town` | Village with low houses: gusty, often sheltered. |
| `City` | Between tall buildings: ragged, punchy, changing direction. |
| `Ridge` | Mountain ridge: strong, gusty, nothing to hide behind. |
| `Storm` | Very strong and very gusty, about 6 gusts a minute. |
| `Capture` | For filming: gusts come more often and cross the level slower, so the camera can follow them. |

### The knobs

| Knob | What you hear |
|---|---|
| **Terrain** | What the wind blows over, from *Sea or lake* to *City, tall buildings*. Rougher ground gives a weaker wind at your feet and a much stronger one on roofs and towers. |
| **Gustiness** 0..1 | 0 is a smooth, steady wind, like over the sea. 1 is ragged and punchy and changes direction, like between houses. Higher values give stronger, shorter, narrower gusts (`FrontWidthFactor` 2.2 → 0.8). |
| **Gusts per minute** | How many big gusts sweep through in an average minute. They come irregularly: sometimes two in a row, sometimes after a long lull. If you ask for more than the wind can carry, the summary tells you what you really get. |
| **Wind at intensity 0 / 1, m/s** | How strong the wind is when the game says "calm" and when it says "strongest". As a guide: 2 light air, 5 breeze, 10 fresh, 15 strong, 25 storm. |
| **Shelter of walls** 0..1 | How much walls, rocks and rooms quiet the wind behind them, and how far. 0 barely; 1 almost silent in their shadow. A tall wall shelters much further than a low fence (at 0.7 the quiet reaches about 8 of its heights). The same knob hides a singing wire behind a wall. |
| **Hear the player's movement** 0..1 | Running into the wind gets louder, running with it gets quieter, and falling makes its own wind. 0 ignores the player's movement. |
| **Loudness follows the wind** | *Natural* behaves like a real ear: twice the wind is about 12 dB louder. *Gentle* is half as steep. *Fixed* leaves loudness to the game's intensity alone, so running and height change nothing. |
| **Ear facing the wind** 0..1 | How much louder the ear facing the wind is. 0 keeps both ears the same, so only walls make one side louder. |
| **Gust wave speed** | 1 means a gust crosses the level at the wind's speed, like in life. 0.5 is twice slower and easier to film. |
| **Random seed** | The same number gives the same gusts. Keep it to repeat a good take; change it for another sequence. |
| **Wind direction without a wind arrow** | Used only when the level has no *Wind Directional Source*. |

The *Mode* switch at the top of a row:
- **Simple** (the default): the knobs above set everything.
- **Advanced**: every physics number is typed by hand and the knobs are ignored. Use it only when a knob is not enough.

### Recipes

| I want... | Turn |
|---|---|
| a calmer, steadier wind | Gustiness ↓, Gusts per minute ↓ |
| sharp, nervous gusts | Gustiness ↑ (0.8–1) |
| more gusts to show in a video | Gusts per minute ↑, or the `Capture` preset; Gust wave speed 0.5–0.7 so the eye can follow |
| an interior that feels truly sheltered | Shelter of walls ↑ (0.85–1) |
| a corridor where the wind still gets in | Shelter of walls ↓ (0.3–0.5) |
| running not to change the wind | Hear the player's movement 0, or Loudness follows the wind = *Fixed* |
| a rooftop that roars and a street that is quiet | Terrain = *Town* or *City* |
| the stereo image to stay centred | Ear facing the wind 0 |
| the same gusts every take | Keep Random seed |
| a stronger wind overall | Raise both Wind at intensity 0 and 1 |

## Settings (Project Settings → Plugins → Wind Field)

| Setting | Default / empty means |
|---|---|
| `ProfileTable` + `ProfileRow` | default: `/WindField/Profiles/DT_WindProfile`, row `Default`. Empty table: built-in defaults (`FWindProfileRow`) for every profile, so Wind Zones change nothing; a named profile then logs a warning once. CSV template: `Config/DT_WindProfile.csv` in the plugin folder |
| `FrontSound` + `FrontAttenuation` | default: `/WindField/MetaSounds/MS_Amb_GustFront` + `/WindField/Audio/ATT_GustFront`. Empty: no moving 3D layer. Your own: a mono MetaSound with the Wind interface and an attenuation with **Non-Spatialized Radius**, so the front never becomes a point flying through the head |
| `ParameterCollection` | default: `/WindField/Materials/MPC_Wind`. Empty: nothing is published for materials |
| `NiagaraParameterCollection` | nothing is published for VFX. Needs Vector4 parameters `WindDirSpeed`, `WindFront`, `WindFrontShape`, `WindFrontLateral` and Scalar `WindGustEnvelope` |
| `ProbeTraceChannel` | Visibility |
| `TerrainTraceChannel` | Visibility. Ground = Landscape or the `WindGround` tag; a custom channel only the ground blocks costs one trace |
| `ReactorCullDistance_cm` | 6000: reactors further away are not updated |
| `bAutoRegisterMeshReactors` | on: marked meshes (and their instances) register on BeginPlay and on level streaming |
| `WindSourceUsage` | `DirectionOnly`: direction from `AWindDirectionalSource`, intensity from the game |

## Runtime API (Blueprint and C++)

`UWindFieldSubsystem`, one per game world, nothing to place:
- `SampleWind(Location)` → direction, speed, intensity, front strength at that point. This is the one call for
  every consumer.
- `SetIntensity`, `SetProvider`, `SetProfileRow`, `TriggerGust`, `SetSeed`, `SetBypassGeometry`, `SetBypassFronts`.
- `RegisterMeshReactors(Component)` for components created after BeginPlay (runtime PCG); `UnregisterReactor`.
- `GetActiveZone`, `GetProfileRowName`, `GetSeed`, `GetGustEnvelope`, `GetNextGust`, `GetReactorCount`; `DrawGust(Seed, Index)`, `IntegralLengthScale_m`, `SampleTurbulence_ms`, `ComputeGustEnvelope` (C++ pure).
- Events: `OnGustStarted` and `OnGustEnded` (gust index).

Actors and components:
- **Wind Listener**: on the wind bed actor. `Probe Origin` is `Audio Listener` (default: where the game hears,
  honouring Audio Listener Override), `Player Camera`, or `Owner` (a camera rig, a drone, a cinematic). Fronts,
  reactor range and the 3D layer use the same point.
- **Wind Reactor**: per-actor overrides and `OnWindReactorUpdated(SingAmount, FrontGust)` for your own visuals.
- **Wind Zone**: a box with `ProfileRow`, `bOverrideIntensity` / `Intensity` and `Priority`.
- **Wind Field QA Controls**: drop-in QA keys and panel (see below).

## MPC layout (tier 3)

| Parameter | Type | X / Value | Y | Z | W |
|---|---|---|---|---|---|
| `WindDirSpeed` | Vector | dir X | dir Y | speed m/s | intensity |
| `WindFront` | Vector | origin X | origin Y | front position along the wind, cm | amplitude |
| `WindFrontShape` | Vector | front dir X | front dir Y | lead width, cm | tail width, cm |
| `WindFrontLateral` | Vector | lateral offset, cm | lateral half-width, cm (`0` = inf) | `GustEnvelope` (0..1) | `0` |
| `WindGustEnvelope` | Scalar | unified gust envelope (0..1) | — | — | — |

`MF_WindFront` computes `Rel = WorldPos.xy − Origin`, `D = dot(Rel, FrontDir) − Position`, `Along = exp(−(D / W)²)`
(`W` = lead width when `D > 0`, tail width otherwise) and `Lat = exp(−((dot(Rel, Right) − LatOffset) / HalfWidth)²)`
when `HalfWidth > 0` (`Right = (−FrontDir.y, FrontDir.x)`), returning `Gust = A · Along · Lat`. It also outputs
`Direction`, `Speed`, `Intensity` and `GustEnvelope`. `M_WindReactor` uses it: emissive
`Color × max(Glow, PerInstanceCustomData[0]) + FrontColor × FrontGlow × Gust`, plus a sway along the wind
(`SwayAmount_cm`, `SwayHeight_cm`) driven by `(0.15 + 0.35 · GustEnvelope) · Intensity + Gust` through World Position Offset.

## Debug and QA

| Command | Does |
|---|---|
| `wind.Debug 1` / `2` | on-screen state (with envelope, band width & offset) / plus rays, terrain ring, finite front band footprint, 3D layer position |
| `wind.Bypass.Geometry 1` | listener sends open-space defaults (A/B) |
| `wind.Bypass.Fronts 1` | no fronts (A/B) |
| `wind.GustEnvelope 0` / `1` | send `−1` (legacy LFO in MetaSound) / send unified 0..1 gust envelope (A/B) |
| `wind.TriggerGust` | start the next gust now |
| `wind.Seed <n>` | restart the sequence; same seed = same gusts |
| `wind.Profile <Row>` | switch the profile row |
| `wind.Intensity <0..1>` | set the game wind intensity |
| `wind.Lee.Height 0` / `1` | lee by distance and height above the surface below (the model before) / by obstacle height, porosity and terrain (A/B) |
| `wind.Terrain 0` / `1` | terrain relief ring off (x1.00) / 1 Hz crest & hollow speed factor on (A/B) |
| `wind.Rooms 0` / `1` | room openings, slit whistles and Helmholtz resonance off / on (A/B) |
| `wind.Probe.Bench <n>` | run the listener's probe n times where it stands; logs the mean cost per probe, the rays, singing-element search and amortized terrain ring separately |
| `stat WindField` | subsystem and listener time, reactors registered / in range |

- **Gameplay Debugger:** category **WindField** (apostrophe in game, then its number) shows wind, envelope, zone,
  front (with width and lateral offset), profile, reactors, listener values, terrain relief (`Δh`, upwind slope, factor),
  room state (indoors/outdoors, `Opening`, volume, Helmholtz `f_H` buffeting/hum, per-opening direction/size/wall/slit),
  and the 3 singing voices (name, Hz, lock-in, strength).
- **Wind Field QA Controls** (actor): `G` / `F` A/B, `T` gust, `R` replay seed, `N` next seed, `P` profile toggle,
  `V` debug draw (including the terrain ring and room opening rectangles), `K` stat, `Z` / `X` intensity, `1`-`9` jump points (`Stops`, each with a hint), `I` hides the
  panel (shows envelope, active front width/offset, terrain relief, room/openings state and all 3 singing voices). Keys are properties.
- **Automation tests** (`WindField.*`, 48 tests): front profile (clamped `0..1`, 2 overlapping fronts), window opening pan, finite lateral front width, unified gust envelope (determinism,
  EN 1991-1-4 length scale, σ from Iu, −5/3 von Kármán spectrum slope, front peak coincidence), gust determinism, gust statistics (Poisson intervals, yaw
  sigma, gust factor), airflow physics (log profile, loudness law, cross flow), interface contract, reactor grid with
  instances, the warm-up of reactor queries, resonance (lock-in curve, `d_eff` compensation, `f1=0` regression, 3-voice chorus + hysteresis, multi-reactor
  glow, deterministic diameter jitter), shelter (lee by obstacle height and porosity, the profile with displacement height,
  the Simple knobs behind them), terrain relief (flat/no-ring fallback, crest speed-up, hollow shelter, 0.5..1.8 clamps,
  lee vs windward slope, no double-counting with height), rooms (enclosure threshold, Helmholtz formula vs hand calculation,
  upwind vs downwind opening weights, slit Strouhal whistle & chorus entry, Simple/Advanced config). Run them with `UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests WindField; Quit" -unattended -nullrhi`.
- **Validators** (on save and with *Validate Assets*):
  - a reactor mesh without simple collision, or with a diameter outside 0.5–100 mm;
  - profile rows: `RayCount` must be a multiple of 4, every Min ≤ Max, widths > 0, `FrontWidthFactor` ≥ 0, `LeeSpeedFactor` within 0..1,
    `TerrainSampleRadius_m` ≥ 0, `TerrainSpeedUp` ≥ 0, room thresholds & `DownwindOpeningShare` within 0..1, `SlitMaxWidth_m` ≥ 0, `RoomOpeningGain` ≥ 0, `IntervalMin_s` > 0 for physical gusts;
  - `FrontSound` without the Wind interface;
  - an MPC missing one of the four vectors (`WindDirSpeed`, `WindFront`, `WindFrontShape`, `WindFrontLateral`) or scalar `WindGustEnvelope`.

## Budget

- **Per probe:** `RayCount` line traces, up to 3 low rays and 3 obstacle tops, roof, floor, up to 2 terrain traces
  (≤ 18 at 8 rays), plus 8 terrain ring points once per second (1 Hz, 1–3 traces each when skipping roofs/floors),
  room opening refinement only indoors at 1 Hz (0 traces outdoors), up to 6 hidden tests (+ held voices), and a closest-point query per reactor in range.
- **First query of a run:** Windows reads the engine's distance code from the disk when it is first called, and the game thread
  waits (8-190 ms measured on a hard drive). So each different reactor mesh is asked once when the level starts and when
  the set of reactors changes: the wait falls into loading, not onto the first cable the player walks up to.
- **Per front step (20 Hz):** the reactors in range come from a uniform grid (20 m cells) around the listener, so
  the cost follows how many are near, not how many exist. Each costs one dot product and one exp, plus about ten
  parameter sets in total. Instanced reactors glow through custom data, written only when the value changes.
- **Sounds:** one extra voice (the 3D layer) while a front is active. **Memory:** the registry.

Measure with `stat WindField` or `wind.Probe.Bench 500` on your hardware (in the demo map `L_WindField`: `0.015–0.024 ms` per probe, well under the `0.1 ms` budget).
The `CPU` line of the QA panel (`I`) shows the average per frame over the last second and turns orange above that budget. The last tick and the last probe stand beside it: they do not run every frame.

## Plugin content

| Asset | What |
|---|---|
| `/WindField/Materials/MPC_Wind` | the four vectors (including `ListenerExposure` in `WindFrontLateral.W`) and `WindGustEnvelope` scalar the plugin writes |
| `/WindField/Materials/MF_WindFront` | gust front at a world position, wind direction, speed, intensity |
| `/WindField/Materials/M_WindReactor` | example material for reactor meshes: glow, front wave, sway |
| `/WindField/MetaSounds/MSP_WindGeometry` | the "geometry", 3-voice stereo chorus (`EdgeSigL`/`EdgeSigR` + legacy `EdgeSig`) and "front" blocks as one patch |
| `/WindField/MetaSounds/MS_WindBed_Sample` | portable sample-based wind bed template (`Wind 1.1` + `MSP_WindGeometry`, 0 `/Game/` refs) |
| `/WindField/MetaSounds/MS_Amb_GustFront` | portable 3D mono gust front layer (`Wind.FrontStrength`) |
| `/WindField/Audio/SW_WindBed_Example` | custom 16 s 48 kHz stereo seamless wind loop bundled with the plugin |
| `/WindField/Audio/ATT_GustFront` | 3D gust front attenuation (`Non-Spatialized Radius 8→2 m`) |
| `/WindField/MetaSounds/MS_Amb_Wind` | ready procedural wind bed (pink-noise body, 3-voice singing chorus, room resonance; knobs `Brightness_Hz`, `GustDepth`, `Whistle`, `EdgeLevel`, `FrontBoost`, `Gain_dB`). No Sound Class assigned: set your own |
| `/WindField/MetaSounds/MS_Amb_Wind_Sample` | ready preset of `MS_WindBed_Sample` with the bundled loop. No Sound Class assigned: set your own |
| `Wind Niagara Driver` (component, C++) | the VFX pair of `Wind Audio Driver`: samples the wind with shelter at its Niagara emitter and writes `User.WindVelocity` (cm/s), `WindDrive`, `WindGust`, `WindExposure`, `WindTurbulence`, `WindSpawnRate`. Pure `Evaluate()` for your own use |
| `Audio Debug Monitor` (actor, C++) | live graphs of every `Wind.*` input and the graph's `Dbg_*` outputs, RMS/Peak, 24-band L/R spectrum, WAV capture of the bed (`M` toggles). Development only: in a Shipping build it stays on the map but draws nothing, binds no key and does not tick |
| `Config/DT_WindProfile.csv` | profile table template (10 rows: `Default`, `Calm`, `Coast`, `Desert`, `Forest`, `Town`, `City`, `Ridge`, `Storm`, `Capture`); import it as a Data Table of `WindProfileRow`. The separator is a comma: if a spreadsheet saves it with `;`, re-save it as comma-separated CSV |
| `/WindField/Profiles/DT_WindProfile` | the same 10 profiles as a ready Data Table; the default `ProfileTable` |
| `/WindField/Demo/` | 7 demo maps (`Maps/`), the meshes, materials and sounds they use, and the showcase car (`WindShowcaseVehicle`, C++). Foliage kit: bush `SM_WindBush` with `M_WindFoliage` (lean, branch sway, leaf flutter), rustle `MS_WindFoliage` (input `WindDrive`), flying leaves `NS_WindLeaves` with `M_WindLeafSprite`, their procedural sound `MS_WindLeavesSwirl` |

## Demo maps

Open any map in `/WindField/Demo/Maps` and press Play. The maps set no GameMode of their own: in a project made from the Third Person template you walk with its character, in an empty project you fly the default camera. `WindFieldQAControls` (`I` panel, `1`-`9` jumps) and `Audio Debug Monitor` (`M`) are already placed. In the car (`7`, `E`) the pawn's own controls are suspended: the default camera pawn sits in the driver's seat, `WASD` drives the car, and control returns on exit.

| Map | What it shows |
|---|---|
| `L_WindField` | main showcase: about 170 singing reactors, 7 zones, walkable 20 m rooftop |
| `L_Wind_UrbanRooms` | plaza, 1 m fence vs 8 m wall, slatted fence, urban canyon with cables, 4 rooms (upwind, downwind, closed, 2.5 cm slit) |
| `L_Wind_TerrainStorm` | windward slope, +20 m crest with power line, lee slope, −18 m hollow, `Storm` zone |
| `L_Wind_ChaosStress` | 11 stress cases: pillar cluster, porous cage, doorway, sealed hallway, porch, overlapping zones, 160+ reactor canyon |
| `L_Wind_Empty` | almost empty world without `WindDirectionalSource` / `WindGround`: baseline and void fallback |
| `L_Wind_ComplexBuilding` | 4-storey building: multi-window hall, coupled rooms, closed glass, balcony, skylight, basement |
| `L_Wind_GameplayShowcase` | gameplay cases: foliage with an audio driver, open vs closed window, weather blend, Venturi alley, car with windows and roof, Niagara leaves |

The demo uses its own simple materials (`/WindField/Demo/Materials`), no Starter Content. Its Wind Zones switch rows of the default `DT_WindProfile` (`Storm`, `City`, `Calm`, `Capture`), and the 3D gust layer and `MPC_Wind` are on by default: if your project points the Wind Field settings elsewhere, the demo uses yours.

## What it does not do

Wind Field is a perceptual model: a few rays, a few physical laws, and numbers a sound designer can hear. It does
not simulate the air. This section lists what is left out on purpose, what is simplified today, and what is planned,
so you know where the edges are before you rely on it.

### Not doing, on purpose

| What | Why not |
|---|---|
| **Airflow simulation (CFD)** | Solving the flow around buildings needs a 3D grid and the Navier–Stokes equations: milliseconds or more per frame. The plugin's budget is 0.1 ms. Rays plus physical laws (lee, draught, speed-up, Strouhal, log profile) give what is heard almost for free. |
| **Foliage and vegetation sound** | Rustling leaves and grass are sound content (emitters, Soundscape), not the wind field. The field is already available to them through `SampleWind`, the MPC and the Niagara collection; driving them from it is the project's job. The demo map `L_Wind_GameplayShowcase` shows the pattern: `MS_WindFoliage` and `MS_WindLeavesSwirl` driven by `Wind Audio Driver`, leaves by `Wind Niagara Driver`. |
| **Rain, snow, temperature, air density** | Air density changes about 10 % between winter and summer, under 1 dB. Rain and snow are a separate weather system. |
| **Doppler and air absorption for reactor tones** | Reactors do not move, and they are heard within ~15 m. Air absorption at 1 kHz over 15 m is about 0.07 dB, which nobody hears. |
| **Split-screen (several local listeners)** | The subsystem keeps one listener point. Per-player state and per-player parameter sends would be an architectural change with no use case in the projects this was built for. |
| **Replication** | Fronts are cosmetic, client-local, and fully determined by the seed and the gust index. Two clients with the same seed already hear the same gusts. |

### Simplified today

These work, but more coarsely than the real thing.

| Area | How it works now | What the real wind does |
|---|---|---|
| Lee behind an obstacle | up to 3 upwind obstacles, their top and porosity; the shelter fades out in a straight line over `LeeLengthFactor` heights, whatever the listener's own height | The wake has a recirculation bubble right behind the obstacle and recovers faster above its top; a gap or an end of the wall lets the wind round it. |
| Roof | one ray straight up | A skylight or a hole changes it; a small canopy is not a room. |
| Terrain | 8-point ring (`60 m` default, 1 Hz) estimates `Δh` and upwind slope: crest speed-up up to 1.8×, hollow / lee slope down to 0.5× | Full 3D flow separation, thermal slope winds and ridge vortex shedding. |
| Rooms | 1 Hz opening detection & bisection (up to 4 openings), `cos²` windward admission + 0.2 leeward suction, `< 10 cm` Strouhal slit whistles, radial-polygon room volume & Helmholtz resonance (`< 30 Hz` buffeting, `>= 30 Hz` hum) | Full multi-zone diffraction, coupled rooms and interior reverberation tails. |
| Wind Zones | crossfade over `ZoneBlendTime_s` (1.5 s) without resetting `Seed` | Spatial gradient falloff volumes. |
| Instanced reactors | registered once per component | Instances added later need another `RegisterMeshReactors` call. |

### Planned

All stages of `plans/wind-physics-2.md` (0, A, B, C, D, E) are implemented:

1. ~~**`Wind` interface 1.1 next to 1.0**~~ — done: side-by-side registration; sounds on 1.0 keep working.
2. ~~**Obstacle height and lee length**~~ — done: the lee follows obstacle height and porosity, a low ray sees
   fences, the height counts from the terrain, and the displacement height shapes the profile among trees and houses.
3. ~~**Singing realism**~~ — done: natural frequency and vortex lock-in per mesh (`d_eff` keeps the locked note stable
   through graph smoothing and gust fronts), deterministic per-instance diameter jitter, and a 3-voice chorus with
   hysteresis and simultaneous glow.
4. ~~**Gust shape**~~ — done: finite lateral band (`FrontWidthFactor`, deterministic offset, `WindFrontLateral` / `MF_WindFront`) and one deterministic von Kármán gust envelope (`Wind.GustEnvelope`, `GetGustEnvelope()`, `MPC_Wind`) shared by the wind bed and passing fronts.
5. ~~**Terrain**~~ — done: 1 Hz 8-point ring (`TerrainSampleRadius_m`, `TerrainSpeedUp`) around the listener for Jackson–Hunt crest speed-up (`0.5..1.8×`), hollow slowdown and smooth lee-slope shelter.
6. ~~**Rooms and openings**~~ — done: windward-weighted `Wind.Opening`, 1 Hz bracket+bisect opening measurement, narrow-slit Strouhal whistles in the 3-voice chorus, and Helmholtz `Wind.RoomResonance` (`< 30 Hz` buffeting, `>= 30 Hz` resonant hum).
7. ~~**v2.0 Product Readiness**~~ — done: Window Panning (`OpeningSide → Wind.Balance`), optional 3-voice stereo chorus pan (`Wind.EdgePan` / `Edge2Pan` / `Edge3Pan`), `GetSuggestedReverbSend()`, mix ducking stack (`PushWindDuck` / `PopWindDuck` / `GetMixAttenuation`), gameplay delegates (`OnShelterStateChanged`, `OnGustHitListener`), `ListenerExposure` in `WindFrontLateral.W` (`MPC_Wind` + Niagara), underwater silencing (`APhysicsVolume::bWaterVolume`), slow-mo wall-clock smoothers, 2 overlapping fronts (`Fronts[2]`), `#if !UE_BUILD_SHIPPING` guards + Win64 Shipping build verified, color-coded `AWindZone` with `BaseYaw_deg` arrow, and one-click **Tools → Wind Field → Setup Wind in Current Level**.
8. ~~**v2.1 Complex Interiors & Spatial**~~ — done: 5-ray upward sky cone (`SkyConeAngle_deg = 25°`), 1-bounce coupled rooms (`SecondaryOpeningScale = 0.35`), closed-glass `AcousticTransmission` in `UWindObstacleUserData`, `+25°` high-window / clerestory probe, `bSubterranean` detection, stereo 3-voice chorus (`EdgeSigL` / `EdgeSigR`) in `MSP_WindGeometry`, `MS_Amb_Wind` & `MS_WindBed_Sample`, TPS `EWindProbeOrigin::CharacterPositionCameraRotation`, and longitudinal Venturi speed-up (`ChannelVenturiMax = 1.20×`).
9. ~~**v2.2 Standalone & World Integration**~~ — done: smooth `SetProfileRow(Row, BlendTime_s)` weather blending, `SampleWindWithShelter(Location)` for sheltered gameplay/VFX emitters, `UWindAudioDriverComponent` for secondary world audio (foliage, flags, debris), `OnActorSpawned` World Partition / PCG auto-registration, enclosed-vehicle `MovementAirflowScale`, auto-filled portable plugin defaults (`MS_Amb_GustFront`, `ATT_GustFront`, `MPC_Wind`) in `SetupWindInCurrentLevel`, strict `ShadowVariableWarningLevel = Error`, **40/40** automation tests PASS, and standalone `RunUAT BuildPlugin` verified.
10. ~~**v2.4 Foliage & Leaves**~~ — done: `UWindNiagaraDriverComponent` (local wind with shelter → Niagara `User.*` parameters, pure `Evaluate()`), demo bush `SM_WindBush` with a three-layer `M_WindFoliage` (lean, per-branch sway, leaf flutter), `MS_WindFoliage` (rustle density, brightness and flutter follow `WindDrive`), wind-driven `NS_WindLeaves` and sample-free `MS_WindLeavesSwirl`, **42/42** automation tests PASS.
