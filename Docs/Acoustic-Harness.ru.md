# WindField — акустический харнес, тестовые сцены и калибровка громкости

[English version](Acoustic-Harness.md) · [README плагина](../README.ru.md) · [Объяснение с графиками](WindField-Explained.html)

Воспроизводимый пайплайн объективной и слуховой проверки плагина **Wind Field** в реальном движении (PIE): бот проходит пешие маршруты, записывает битово чистые WAV-файлы и синхронную телеметрию 20 Гц, а офлайн-анализатор проверяет громкость (ITU-R BS.1770-4), True Peak (4×), резкость спектра, щелчки переходов и акустические контрасты.

---

## 1. Почему ветер в играх должен оставаться фоном и что исправлено

Физический закон давления потока на мембрану микрофона ($p \propto \rho U^2$, +12 дБ на удвоение скорости) в игровом миксе приводит к перегрузке: фоновый ветер заглушает шаги, музыку (−20…−22 LUFS) и диалоги (−18…−20 LUFS). Ощущение сильного порыва в играх создаётся **тембром, высотой тона проводов и пространственным проходом 3D-слоя**, а не взрывом широкополосной громкости на +20 дБ.

### Причины перегрузки, вскрытые базовым прогоном («до»)
1. **Двойной учёт фронта:** единая огибающая `Wind.GustEnvelope` (этап C) уже включает проходящий фронт, и одновременно `Wind.FrontGust` (до `1.64`) повторно разгонял `Level` в блоке 7 через `FrontBoost = 1.0`.
2. **Квадратичный `HeadIntensity` (`LoudnessFollowsWind = Natural`, `LoudnessExponent = 2`):** при беге против ветра, на 20 м крыше или гребне холма `Wind.Intensity` регулярно упирался в потолок `2.0` (+12.8 дБ к спокойному полю).
3. **Неограниченный `MapRange` на срезе LPF тела (`MS_Amb_Wind`):** при `Level > 1` срез открывался до 6–9 кГц (3 лишние октавы Pink Noise в области 1–4 кГц).
4. **Линейный подъём панорамы (`1.5 / 0.3`)** и отсутствие потолка на `Level` → сырой выход `MS_Amb_Wind` уходил в цифровой клиппинг (`+0.22 dBTP`, 5 клипов).
5. **3D-слой `MS_Amb_GustFront` (`Gain_dB = -3`, `S` без clamp):** на сильных порывах `Rustle × S²` добавлял до `+3.6 LU` поверх 2D-основы.

### Применённая калибровка (воспроизводится скриптами)
- **`ready-to-import/v2/DT_WindProfile.csv`** (`reimport_wind_profile.py`): `LoudnessFollowsWind = Gentle` (`LoudnessExponent = 1`, +6 дБ на удвоение вместо +12 дБ; режим `Natural` остаётся доступен в *Wind Designer*).
- **`MS_Amb_Wind`** (`Scripts/calibrate_wind_mix.py`) и **`MSP_WindGeometry`** (`Scripts/make_wind_patch.py`): `FrontBoost = 0.30`, `Gain_dB = 9.0`, `Brightness_Hz = 950`, `Clamped = True` на LPF тела (`0.70…1.75`), constant-power баланс `1.18…0.50`, мягкий потолок `Level` (`Clamp 0…0.85`) и потолок 3-голосного хора (`EdgeLevel = 0.16`, `EdgeGain Clamp 0…0.35`).
- **`MS_Amb_GustFront`** (`Scripts/make_wind_gust_front.py`): `Gain_dB = -10.0`, `Flutter = 0.25`, `Clamp(S, 0…1)`.

---

## 2. Результаты «до / после» (PIE, 48 kHz, BS.1770-4)

Запись двух потоков одновременно:
- **`mix_ambience.wav`** — сабмикс `SMX_Ambience` (`MS_Amb_Wind` + 3D `MS_Amb_GustFront`);
- **`bed_wind.wav`** — прямой 32-bit float дамп `MS_Amb_Wind` из `AAudioDebugMonitor::StartWavCapture`.

| Сцена / сценарий | Прогон | Вердикт | Int LUFS (`mix`) | `M_max` (`mix`) | True Peak (`mix`) | True Peak (`bed`) | Клипы (`bed`) | Скачок `M_max` к открытому полю | Контрасты (укрытия / комнаты / рельеф) |
|---|---|---|---:|---:|---:|---:|---:|---:|---|
| **`L_WindField`** (`main_walk`, `Default` + `Zone_Storm` + спринт) | До | **FAIL** | −31.29 | **−15.44** | **−2.78 dBTP** | **+0.22 dBTP** | **5** | **+18.47 LU** | бункер смешан с подходом |
| **`L_WindField`** (`main_walk`) | После | **PASS** | −35.97 | **−22.90** | **−12.37 dBTP** | **−9.37 dBTP** | **0** | **+13.23 LU** (в `Zone_Storm`) | поле → бункер **+11.52 LU** |
| **`L_Wind_UrbanRooms`** (`urban_rooms`, `City`) | До | **FAIL** | −31.00 | **−14.29** | **−2.04 dBTP** | −4.90 dBTP | 0 | **+14.78 LU** | комнаты смешаны с подходом |
| **`L_Wind_UrbanRooms`** (`urban_rooms`) | После | **PASS** | −36.21 | **−26.00** | **−14.77 dBTP** | **−12.08 dBTP** | **0** | **+6.51 LU** | окно к ветру vs глухая **+24.74 LU**, vs по ветру **+13.74 LU**, забор 1 м vs стена 8 м **+6.98 LU** |
| **`L_Wind_TerrainStorm`** (`terrain_storm`, `Storm` + рельеф) | До | PASS | −30.64 | −19.37 | −9.51 dBTP | −6.50 dBTP | 0 | +14.56 LU | гребень vs низина +7.53 LU |
| **`L_Wind_TerrainStorm`** (`terrain_storm`) | После | **WARN (0 FAIL)** | −35.46 | **−22.08** | **−12.35 dBTP** | **−9.34 dBTP** | **0** | **+14.11 LU** | гребень vs низина **+5.41 LU** |
| **`L_Wind_ChaosStress`** (`chaos_stress`, 10 стресс-сценариев + шторм-каньон) | До (аудит) | **FAIL** | −31.15 | **−13.68** | **−6.59 dBTP** | **−3.58 dBTP** | 0 | **+22.58 LU** | каньон 39.7% 2–5 кГц; коридор −38.5 LUFS; 4–5 эт. обвал `hf` |
| **`L_Wind_ChaosStress`** (`chaos_stress`) | После (hardening) | **PASS** | −33.89 | **−24.44** | **−12.59 dBTP** | **−9.58 dBTP** | **0** | **+10.33 LU** | каньон **21.9%** 2–5 кГц; коридор **−56.5 LUFS**; 1–5 эт. `hf 1.27→1.63`; клетка `room=0` |
| **`L_Wind_Empty`** (`empty_baseline`, пустой мир + обрыв в пустоту) | До (аудит) | PASS | −35.95 | −29.72 | −16.06 dBTP | −13.07 dBTP | 0 | +6.29 LU | центроид 178 Гц, sub 50.3% |
| **`L_Wind_Empty`** (`empty_baseline`) | После (hardening) | **PASS** | −34.23 | **−29.50** | **−15.58 dBTP** | **−12.58 dBTP** | **0** | **+5.41 LU** | центроид **209 Гц**, sub **45.2%**, над пустотой **`hf=1.00`** |
| **`L_Wind_UrbanRooms`** (`urban_rooms_v2`, регрессия после v2.0) | После (v2.0) | **PASS (20/20)** | −35.02 | **−25.79** | **−14.96 dBTP** | **−13.19 dBTP** | **0** | **+5.72 LU** | окно vs глухая **+25.23 LU**, vs по ветру **+18.94 LU**, щель **1196 Гц**, speech `−45.5 dBFS`, small-speaker `−1.67 LU` |
| **`L_Wind_ChaosStress`** (`chaos_stress`, 11 стресс-сценариев + козырёк + 2 фронта) | После (polish) | **PASS (17/17)** | −33.96 | **−24.60** | **−12.24 dBTP** | **−9.50 dBTP** | **0** | **+10.39 LU** | каньон **17.9%** 2–5 кГц; козырёк **−42.1** vs коридор **−55.9 LUFS**; speech `−44.4 dBFS`, small-speaker `−1.46 LU` |
| **`L_Wind_UrbanRooms`** (`urban_rooms_v21_reg`, регрессия после v2.1) | После (v2.1) | **PASS (20/20)** | −34.93 | **−26.39** | **−16.00 dBTP** | **−13.71 dBTP** | **0** | **+5.08 LU** | окно vs глухая **+13.98 LU**, vs по ветру **+9.93 LU**, забор 1 м vs стена 8 м **+2.52 LU** |
| **`L_Wind_ChaosStress`** (`chaos_stress_v21_reg`, регрессия после v2.1) | После (v2.1) | **PASS (17/17)** | −33.85 | **−24.51** | **−10.83 dBTP** | **−7.82 dBTP** | **0** | **+10.12 LU** | макс. 2–5 кГц **7.9%**; глухой коридор **−56.0 LUFS** (`Opening = 0`), козырёк **−46.0 LUFS** |
| **`L_Wind_ComplexBuilding`** (`complex_building_v22_native`, 4 этажа + стёкла + балкон + подвал) | После (v2.2, родной) | **0 клипов / 0 артефактов** | −35.03 | **−24.17** | **−11.69 dBTP** | **−8.8 dBTP** | **0** | +14.6 LU (комнаты→крыша) | балкон **−38.4** vs комната **−42.9 LUFS** (**+4.5 LU** исправлено); стекло **−37.8 LUFS** (`Exp 0.092`); стерео `+0.040` |
| **`L_Wind_UrbanRooms`** (`urban_rooms_v22_sample`, кастомный `MS_Amb_Wind_Sample`) | После (v2.2, кастом) | **PASS** | −34.83 | **−25.75** | **−13.15 dBTP** | — | **0** | в пределах **0.02 LU** к родному | `MS_Amb_Wind_Sample` совпадает с родным `MS_Amb_Wind` в пределах **0.01–0.03 LU** на `main_walk`, `urban_rooms`, `complex_building` |

Во всех 9 прогонах v2.2 (6 родной + 3 кастомный сэмпл): **0 щелчков**, **0 резких скачков 50 мс**, DC `< 0.0003`, фазовая корреляция `L/R` в норме (`+0.014…+0.047`), **40/40 автотестов `WindField.*` зелёные**, автономная сборка **`RunUAT BuildPlugin`** (Win64 Editor + Game Dev + Game Shipping) подтверждена.

---

## 3. Пешие тестовые сцены

Пересобираются одной командой (`TechSD_UE5/Scripts/build_wind_test_scenes.py` без `-nullrhi`):
1. **`/Game/Maps/L_WindField`** — главная витрина (~173 реактора, 7 зон, этапы A–E + добавлен пеший пандус `A_Building_Ramp` на крышу 20 м здания).
2. **`/Game/Maps/L_Wind_UrbanRooms`** — компактный городской полигон: площадь → забор 1 м → стена 8 м → сквозной забор 3 м (пористость `0.4`) → городской каньон с проводами → 4 комнаты `5×5×3 м` (окно к ветру, окно по ветру, глухая, дверная щель `2.5 см`) → пеший пандус на крышу 20 м с антенной.
3. **`/Game/Maps/L_Wind_TerrainStorm`** — полигон рельефа и шторма: плоский `WindGround` → наветренный склон → гребень `+20 м` с ЛЭП (lock-in резонанс) → подветренный склон → низина `−18 м` с пешими спусками → поле штырей HISM (100 × 2 мм, хор 3 голосов) → `Zone_Storm` (`Storm`, `I = 0.90`) с эстакадами и мачтами.
4. **`/Game/Maps/L_Wind_ChaosStress`** (`build_wind_stress_scenes.py`) — 11 стресс-сценариев: поворот головы среди колонн, 85%-пористая клетка, порог двери, глухой 16 м внутренний коридор, уличная дверь под 2.8 м козырьком, комната с двумя щелями 2+3 см, 5-этажная башня с перекрытиями, равноприоритетные `City`/`Storm` зоны, штормовой каньон со 160+ реакторами и 2 перекрывающимися фронтами, 15 м телепорт бункер → +22 м гребень.
5. **`/Game/Maps/L_Wind_Empty`** (`build_wind_stress_scenes.py`) — почти пустой мир без `WindDirectionalSource` и `WindGround` с краем пола над пустотой (проверка спектрального баланса и void-фолбэка).
6. **`/Game/Maps/L_Wind_ComplexBuilding`** (`build_wind_building_scene.py`) — 4-этажное здание: зал с 6 окнами, 1-Bounce смежные комнаты, комната с закрытым панорамным стеклом (`AcousticTransmission = 0.35`), наветренный балкон под козырьком, щели на 1F/4F, световой люк на крыше и подвал с форточкой (`bSubterranean`).

---

## 4. Как запустить харнес и послушать записи

1. **Прогон в PIE** (записывает `mix_ambience.wav`, `bed_wind.wav` и `telemetry.jsonl` в `TechSD_UE5/Saved/WindHarness/<scenario>_<tag>/` на диске `U:`):
```powershell
& "<UE_5.5>\Engine\Binaries\Win64\UnrealEditor.exe" `
  "<ProjectRoot>\TechSD_UE5\TechSD_UE5.uproject" /Game/Maps/L_Wind_UrbanRooms `
  -ExecCmds="py <ProjectRoot>/TechSD_UE5/Scripts/run_wind_harness.py --scenario urban_rooms --tag test" `
  -ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0 -nosplash -nop4
```
Доступные сценарии: `main_walk` (`/Game/Maps/L_WindField`), `urban_rooms` (`/Game/Maps/L_Wind_UrbanRooms`), `terrain_storm` (`/Game/Maps/L_Wind_TerrainStorm`), `chaos_stress` (`/Game/Maps/L_Wind_ChaosStress`), `empty_baseline` (`/Game/Maps/L_Wind_Empty`), `complex_building` (`/Game/Maps/L_Wind_ComplexBuilding`).

2. **Офлайн-анализ записанного прогона** (формирует `report.md` и `report.json` с таймкодами пиков):
```powershell
py -3 <ProjectRoot>/tools/sound/analyze_wind_run.py <ProjectRoot>/TechSD_UE5/Saved/WindHarness/urban_rooms_test --profile City
```
Для проверки самого анализатора: `py -3 <ProjectRoot>/tools/sound/analyze_wind_run.py --self-test`.
