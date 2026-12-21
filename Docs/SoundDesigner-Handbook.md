# Wind Field — Step-by-Step Sound Designer Handbook (UE 5.5)

[Русская версия](SoundDesigner-Handbook.ru.md) · [Plugin README](../README.md) · [Acoustic Harness](Acoustic-Harness.md)

Practical guide to using **Wind Field** without touching C++: from dropping your own stereo wind WAV into **`MS_WindBed_Sample`** in 5 minutes to tuning biomes, singing reactors, rooms, terrain, 3D gust fronts, and running objective BS.1770-4 walkthrough QA.

---

## 1. Quick Start: Your Own Stereo Wind WAV in 5 Minutes (`MS_WindBed_Sample`)

The plugin ships with a portable sample-based MetaSound template: **`/WindField/MetaSounds/MS_WindBed_Sample`** (zero `/Game/` references, `Wind 1.1` interface, single `MSP_WindGeometry` patch node inside).

1. **Prepare a seamless stereo looping WAV** (20–60 s, normalized around **−26…−24 LUFS**, steady bed without mic-clipping hits).
2. Enable **Content Browser → Settings → Show Plugin Content**, open `Plugins/WindField Content/MetaSounds/`.
3. Right-click **`MS_WindBed_Sample` → Create MetaSound Source Preset**, move it to your project (e.g. `MS_Wind_Forest`, `MS_Wind_Desert`, `MS_Wind_City`).
   *(The template ships pre-wired with a custom seamless stereo wind example at `/WindField/Audio/SW_WindBed_Example` (16 s, 48 kHz, -18 LUFS, looping) so it plays out of the box; a ready-to-play preset `/WindField/MetaSounds/MS_Amb_Wind_Sample` ships too, with no Sound Class assigned.)*
4. Open the preset → **Members → Inputs → `WindLoop`** → check **Override Inherited Default** → assign your WAV. Assign your ambience **Sound Class** (leave Attenuation empty for 2D bed).
5. Tune the 6 designer inputs:
   - `Brightness_Hz` (`1400` default) — base LPF cutoff (opens on gusts, darkens in shelter).
   - `GustDepth` (`0.45`) — breathing depth driven by `Wind.GustEnvelope`.
   - `FrontBoost` (`0.30`) — extra punch on passing gust fronts (keep `0.2–0.35` for background mix headroom).
   - `EdgeLevel` (`0.45`) — loudness of singing wires, antennas & door slits.
   - `RumbleMix` (`0.20`) — low-passed (< 140 Hz) wind bleed through solid walls.
   - `Gain_dB` (`0.0`) — master trim (target **−32…−28 LUFS** in calm open field; `Level` is internally clamped at `0.90` with clamped LPF cutoff).
6. Drag the preset into your level (`AmbientSound`) → **Details → + Add → `Wind Listener`** → Play!

---

## 2. Authoring Workflow (Tiers 0–3)

- **Tier 0 (Geometry & Fronts):** Pick a `Profile Row` in *Project Settings → Plugins → Wind Field* (`Profile Table` defaults to the plugin's `DT_WindProfile`) and add **`Wind Listener`** to your wind `AmbientSound`.
- **Tier 1 (Singing Elements):** Open **`Tools → Wind Reactor Setup`**, scan *Current Scene* or *Whole Project*, batch-set `Diameter_mm`, `Axis`, `NaturalFrequency_Hz` (lock-in for power lines), `DiameterJitter` (for HISM/Foliage reeds), and `GlowParameter`.
- **Tier 2 (Direction & Biomes):** Place a **`Wind Directional Source`** for shared direction with foliage, and **`Wind Zone`** boxes to switch profiles (`Forest`, `City`, `Ridge`, `Storm`) per region.
- **Tier 3 (GPU Visuals):** `/WindField/Materials/MPC_Wind` is the default `Parameter Collection`; use **`MF_WindFront`** in foliage/cloth shaders.
- **Foliage rustle:** add **`Wind Audio Driver`** to an actor with an `AudioComponent` and set `FloatParameterName = WindDrive`. The demo's `/WindField/Demo/Audio/MS_WindFoliage` changes density, brightness (cutoff 2.2 → 11 kHz) and flutter rate (3 → 12 Hz, the same rate as the leaves of `M_WindFoliage`) with the wind; keep the driver's volume range narrow (`0.7..1.0`). Put your own loop into the `FoliageLoop` input.
- **Flying leaves:** **`Wind Niagara Driver`** on an actor with Niagara writes `User.WindVelocity` (cm/s), `WindDrive`, `WindGust`, `WindExposure`, `WindTurbulence` and `WindSpawnRate`; link them in your system (example: `/WindField/Demo/VFX/NS_WindLeaves`). Their sample-free rustle is `MS_WindLeavesSwirl`, driven by `Wind Audio Driver`.

---

## 3. Tuning Character in `Wind Designer`

Open **`Tools → Wind Designer`** (live-edits while PIE is running!):
- Use **Simple** mode (10 plain-English knobs + 2-minute gust preview + 10 presets: `Default`, `Calm`, `Coast`, `Desert`, `Forest`, `Town`, `City`, `Ridge`, `Storm`, `Capture`).
- Keep **`Loudness follows wind = Gentle`** (+6 dB/doubling) for balanced game ambience; use `Natural` (+12 dB/doubling) only if you explicitly want strong microphone-style buffeting.
- Tag non-Landscape ground static meshes with **`WindGround`** so rooftop height, subterranean detection (`bSubterranean`), and terrain relief (crests/hollows) work accurately. Add **`Wind Obstacle User Data`** (`Porosity = 0.35..0.55`) to slatted fences/hedges, or **`AcousticTransmission = 0.35`** (`Porosity = 0`) to closed glass windows so rooms breathe muffled low-frequency wind from any direction and pan toward the glass.
- For 3rd-person games, set `Wind Listener` → **`Probe Origin = CharacterPositionCameraRotation`** (probing room/shelter at the character's head while stereo-panning from camera rotation).
- In `MS_Amb_Wind` / `MSP_WindGeometry` (v2.1), the 3-voice singing chorus is stereo-panned per voice (`EdgePan`, `Edge2Pan`, `Edge3Pan` → `EdgeSigL`/`EdgeSigR`), canopies/balconies use a 5-ray upward sky cone (`SkyConeAngle_deg`), adjacent windowed rooms bleed through doorways (`1-Bounce`, `SecondaryOpeningScale = 0.35`), and narrow canyons aligned with the wind apply longitudinal Venturi speed-up (`ChannelVenturiMax = 1.20`).
- 3D travelling gusts work out of the box: **`Front Sound`** (`MS_Amb_GustFront`) and **`Front Attenuation`** (`ATT_GustFront` with Non-Spatialized Radius `800 → 200 cm`) are the defaults in Project Settings. Replace them with your own or clear them to turn the layer off.

---

## 4. Verification & QA

- **In-editor:** `WindFieldQAControls` (`I`, `G/F`, `T`, `P`, `V`, `K`, `1–9`), `AudioDebugMonitor` (`M`), Gameplay Debugger (`WindField`), and **Validate Assets**.
- **Measured results:** see [Acoustic-Harness.md](Acoustic-Harness.md) for loudness, True Peak and artifact measurements across the demo maps in `/WindField/Demo/Maps`.
