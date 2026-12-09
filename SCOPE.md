# Wind Field — what it does not do, and why

[Русская версия](SCOPE.ru.md) · [README](README.md)

Wind Field is a perceptual model: a few rays, a few physical laws, and numbers a sound designer can hear. It does
not simulate the air. This page lists what is left out on purpose, what is simplified today, and what is planned,
so you know where the edges are before you rely on it.

## Not doing, on purpose

| What | Why not |
|---|---|
| **Airflow simulation (CFD)** | Solving the flow around buildings needs a 3D grid and the Navier–Stokes equations: milliseconds or more per frame. The plugin's budget is 0.1 ms. Rays plus physical laws (lee, draught, speed-up, Strouhal, log profile) give what is heard almost for free. |
| **Foliage and vegetation sound** | Rustling leaves and grass are sound content (emitters, Soundscape), not the wind field. The field is already available to them through `SampleWind`, the MPC and the Niagara collection; driving their loudness from it is the project's job. |
| **Rain, snow, temperature, air density** | Air density changes about 10 % between winter and summer, under 1 dB. Rain and snow are a separate weather system. |
| **Doppler and air absorption for reactor tones** | Reactors do not move, and they are heard within ~15 m. Air absorption at 1 kHz over 15 m is about 0.07 dB, which nobody hears. |
| **Split-screen (several local listeners)** | The subsystem keeps one listener point. Per-player state and per-player parameter sends would be an architectural change with no use case in the projects this was built for. |
| **Replication** | Fronts are cosmetic, client-local, and fully determined by the seed and the gust index. Two clients with the same seed already hear the same gusts. |

## Simplified today

These work, but more coarsely than the real thing.

| Area | How it works now | What the real wind does |
|---|---|---|
| Lee behind an obstacle | up to 3 upwind obstacles, their top and porosity; the shelter fades out in a straight line over `LeeLengthFactor` heights, whatever the listener's own height | The wake has a recirculation bubble right behind the obstacle and recovers faster above its top; a gap or an end of the wall lets the wind round it. |
| Roof | one ray straight up | A skylight or a hole changes it; a small canopy is not a room. |
| Terrain | 8-point ring (`60 m` default, 1 Hz) estimates `Δh` and upwind slope: crest speed-up up to 1.8×, hollow / lee slope down to 0.5× | Full 3D flow separation, thermal slope winds and ridge vortex shedding. |
| Rooms | 1 Hz opening detection & bisection (up to 4 openings, 2-stage porch vs interior-hallway sky check, instant recheck on dynamic doors), `cos²` windward admission + 0.2 leeward suction, `< 10 cm` Strouhal slit whistles, radial-polygon room volume & Helmholtz resonance (`< 30 Hz` buffeting, `>= 30 Hz` hum) | Full multi-zone diffraction, coupled rooms and interior reverberation tails. |
| Wind Zones | crossfade continuous profile & intensity parameters over `ZoneBlendTime_s` (1.5 s default) without resetting `Seed` / `GustEnvelope` | Spatial gradient falloff volumes. |
| Instanced reactors | registered once per component | Instances added later need another `RegisterMeshReactors` call. |

## Planned

All stages of `plans/wind-physics-2.md` (0, A, B, C, D, E) are implemented:

1. ~~**`Wind` interface 1.1 next to 1.0**~~ — done: side-by-side registration with `migrate_wind_interface.py` keeping every wire; sounds on 1.0 keep working.
2. ~~**Obstacle height and lee length**~~ — done: the lee follows obstacle height and porosity, a low ray sees
   fences, the height counts from the terrain, and the displacement height shapes the profile among trees and houses.
3. ~~**Singing realism**~~ — done: natural frequency and vortex lock-in per mesh (`d_eff` keeps the locked note stable
   through graph smoothing and gust fronts), deterministic per-instance diameter jitter, and a 3-voice chorus with
   hysteresis and simultaneous glow.
4. ~~**Gust shape**~~ — done: finite lateral band (`FrontWidthFactor`, deterministic offset, `WindFrontLateral` / `MF_WindFront`) and one deterministic von Kármán gust envelope (`Wind.GustEnvelope`, `GetGustEnvelope()`, `MPC_Wind`) shared by the wind bed and passing fronts.
5. ~~**Terrain**~~ — done: 1 Hz 8-point ring (`TerrainSampleRadius_m`, `TerrainSpeedUp`) around the listener for Jackson–Hunt crest speed-up (`0.5..1.8×`), hollow slowdown and smooth lee-slope shelter.
6. ~~**Rooms and openings**~~ — done: windward-weighted `Wind.Opening`, 1 Hz bracket+bisect opening measurement, narrow-slit Strouhal whistles in the 3-voice chorus, and Helmholtz `Wind.RoomResonance` (`< 30 Hz` buffeting, `>= 30 Hz` resonant hum).
