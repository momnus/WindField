# WindField v2.4 — Примеры интеграции: геймплей, транспорт, TPS, вторичные звуки и микс

[README плагина](../README.ru.md) · [Интерактивное объяснение](WindField-Explained.html) · [Акустический харнес](Acoustic-Harness.ru.md)

Готовые рецепты для Blueprint и C++ по всем 6 сценариям интеграции, плюс интерактивная демо-карта **`/WindField/Demo/Maps/L_Wind_GameplayShowcase`**.

---

## 1. Вторичные звуки мира: листва, флаги, песок, скрипы (`UWindAudioDriverComponent`)

**Задача:** дерево, куст, флаг или старая вывеска должны шуметь пропорционально локальному ветру и порывам — и затихать, если стоят за стеной или внутри дома.

### Вариант A — без кода (Details в редакторе)
1. Выбери актор дерева/флага, у которого есть `AudioComponent` (с лупом листвы или MetaSound).
2. Нажми **+ Add → Wind Audio Driver** (`UWindAudioDriverComponent`).
3. Настрой поля:
   - `TargetAudio` — оставь пустым (автоматически найдёт первый `AudioComponent` на акторе).
   - `bDriveVolume = true`, `MinVolume = 0.05`, `MaxVolume = 1.0`.
   - `GustBoost = 0.45` (насколько сильно порыв поднимает громкость).
   - `bCheckShelter = true` (проверяет стену и крышу, игнорируя коллизию самого дерева).
   - `FloatParameterName = "WindDrive"` *(опционально — если хочешь вести фильтр/тембр внутри MetaSound)*.

### Вариант B — из C++
```cpp
UWindAudioDriverComponent* Driver = NewObject<UWindAudioDriverComponent>(TreeActor);
Driver->TargetAudio = FoliageAudioComp;
Driver->FloatParameterName = TEXT("WindDrive"); // опционально
Driver->MinVolume = 0.05f;
Driver->MaxVolume = 1.0f;
Driver->GustBoost = 0.45f;
Driver->bCheckShelter = true;
Driver->RegisterComponent();
```

### Вариант C — готовый шелест из демо (`MS_WindFoliage`)
`/WindField/Demo/Audio/MS_WindFoliage` - MetaSound, который меняет с ветром не только громкость, но и тембр. Вход `WindDrive` (0..1) подаёт драйвер, если `FloatParameterName = "WindDrive"`.
- Два проигрывателя одного лупа (`FoliageLoop`) со случайным стартом, второй ниже на 2 полутона и громче с ветром: шорох густеет.
- Низ-середина добавлены обратно (луп в основном шипит), срез фильтра идёт от 2,2 кГц в штиль до 11 кГц в порыв.
- Амплитудная дрожь с частотой 3 + 9·`WindDrive` Гц - та же формула, что дрожь листьев в `M_WindFoliage`, поэтому шорох и картинка совпадают.
- Уровень от -18 дБ в штиль до 0 дБ в порыв, плюс ручка `Gain_dB`. На драйвере громкость - узкий диапазон (`MinVolume = 0.7`, `MaxVolume = 1.0`), основную работу делает граф.

Свой луп листвы - в инпут `FoliageLoop` пресета или копии ассета.

### Листья и частицы Niagara (`UWindNiagaraDriverComponent`)
Пара к аудиодрайверу для VFX. Компонент на акторе с `NiagaraComponent` берёт ветер в точке эмиттера с учётом укрытия и 20 раз в секунду пишет пользовательские параметры системы:

| Параметр | Тип | Что значит |
|---|---|---|
| `User.WindVelocity` | Vector | ветер в см/с; за стеной ослаблен до 20 %, в порыв растёт на `GustBoost` |
| `User.WindDrive` | Float | 0..1, тот же расчёт, что у `UWindAudioDriverComponent` |
| `User.WindGust` | Float | 0..1, фронт порыва в точке |
| `User.WindExposure` | Float | 0 (за стеной) .. 1 (на ветру) |
| `User.WindTurbulence` | Float | `TurbulenceMin..Max` от `WindDrive` - сила curl noise |
| `User.WindSpawnRate` | Float | `MinSpawnRate..MaxSpawnRate`: в штиль листья почти не летят, в порыв срываются пачкой |

В своей системе: заведите эти User-параметры и свяжите `WindForce → Wind Speed` с `User.WindVelocity`, `SpawnRate` с `User.WindSpawnRate`, силу турбулентности с `User.WindTurbulence`. Пример - `/WindField/Demo/VFX/NS_WindLeaves` (эмиттер из шаблона `BlowingParticles`: гравитация, `WindForce`, аэродинамическое сопротивление, `CurlNoiseForce`, коллизия). Время жизни и размер листа вынесены в `User.LeafLifetimeMin/Max` и `User.LeafSizeMin/Max`.

Звук летящих листьев - `/WindField/Demo/Audio/MS_WindLeavesSwirl`: процедурный, без сэмплов. Розовый шум и короткие щелчки-«шуршания», их густота и уровень растут с `WindDrive`. На демо-карте его ведёт `UWindAudioDriverComponent` на том же акторе.

```cpp
UWindNiagaraDriverComponent* Leaves = NewObject<UWindNiagaraDriverComponent>(LeavesActor);
Leaves->MaxSpawnRate = 70.f;   // шторм
Leaves->RegisterComponent();    // TargetNiagara найдётся сам
```

---

## 2. Геймплей в укрытиях: костёр, факел, дым, баллистика (`SampleWindWithShelter`)

**Задача:** костёр на улице раздувается и гнёт дым по ветру (а в шторм гаснет), но тот же костёр внутри дома или за каменной стеной горит спокойно.

### Blueprint (в `BP_Campfire`, на `Event Tick` или таймере 5 Гц)
1. `Get Wind Field Subsystem` (`UWindFieldSubsystem::Get(Self)`).
2. `Sample Wind With Shelter`:
   - `Location` = `GetActorLocation()` (+ `(0, 0, 50)` на уровень пламени),
   - `bCheckRoof` = `true`,
   - `IgnoreActor` = `Self` *(чтобы лучи не ударились о коллизию самого костра!)*.
3. Из результата (`FWindSample` + `OutExposure`):
   - `NiagaraComponent → SetVectorParameter("WindVector", Sample.Direction * Sample.Speed_ms)`
   - Если `Sample.Speed_ms > 18.0 && OutExposure > 0.5` → потушить факел / переключить пламя в режим «сильный ветер».

### C++
```cpp
if (const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
{
    float LocalExposure = 1.f;
    const FVector FlamePos = GetActorLocation() + FVector(0.f, 0.f, 50.f);
    const FWindSample Sample = Wind->SampleWindWithShelter(FlamePos, LocalExposure, /*bCheckRoof=*/ true, /*IgnoreActor=*/ this);

    // Вектор ветра для дыма / искр / стрелы (уже ослаблен за стеной и под крышей)
    const FVector WindVel_ms = Sample.Direction * Sample.Speed_ms;

    // Например, задувание факела только на открытом шторме
    if (LocalExposure > 0.5f && (Sample.Speed_ms > 18.f || Sample.FrontGust > 0.8f))
    {
        ExtinguishTorch();
    }
}
```

---

## 3. Плавная смена погоды и Sequencer (`SetProfileRow` с `BlendTime_s`)

**Задача:** система погоды (например, Ultra Dynamic Sky) или катсцена в Sequencer плавно переводит спокойный день в шторм за 20 секунд без щелчков и сброса фаз порывов.

### Blueprint / Sequencer Event Track
1. `Get Wind Field Subsystem` → **`Set Profile Row`**:
   - `Row` = `Storm`
   - `BlendTime_s` = `20.0`
2. Вернуть ясную погоду за 10 секунд: `Set Profile Row("Calm", 10.0)`.

### C++
```cpp
if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
{
    // Плавный кроссфейд всех параметров профиля за 20 с (Seed и фазы фон Кармана не сбрасываются)
    Wind->SetProfileRow(TEXT("Storm"), 20.f);
}
```

---

## 4. Микс-дакинг: диалоги, катсцены, меню паузы (`PushWindDuck` / `PopWindDuck`)

**Задача:** во время диалога или паузы нужно прибрать ветер на −12 дБ, не ломая `SetIntensity()` от погоды и не трогая физику листвы/костров. Стек поддерживает несколько одновременных причин (берётся минимальный множитель).

### Blueprint
- **Старт диалога:** `WindFieldSubsystem → Push Wind Duck(Reason = "Dialogue", TargetScale = 0.25, FadeTime_s = 0.5)`
- **Конец диалога:** `WindFieldSubsystem → Pop Wind Duck(Reason = "Dialogue", FadeTime_s = 0.8)`
- **Открытие меню паузы:** `Push Wind Duck("PauseMenu", 0.10, 0.2)` / `Pop Wind Duck("PauseMenu", 0.3)`

### C++
```cpp
// В контроллере диалога
void UDialogueManager::OnDialogueStarted()
{
    if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
    {
        Wind->PushWindDuck(TEXT("Dialogue"), /*TargetScale=*/ 0.25f, /*FadeTime_s=*/ 0.5f);
    }
}

void UDialogueManager::OnDialogueEnded()
{
    if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
    {
        Wind->PopWindDuck(TEXT("Dialogue"), /*FadeTime_s=*/ 0.8f);
    }
}
```

---

## 5. Геймплейные делегаты и VFX-укрытие (`OnShelterStateChanged`, `OnGustHitListener`, `WindFrontLateral.W`)

**Задача:**
- при входе в укрытие — обновлять стелс-маскировку шагов и посыл реверберации;
- при ударе сильного порыва по игроку — запускать лёгкую тряску камеры или сбивать прицел;
- в материалах/Niagara — глушить ближний снег/пыль, когда игрок зашёл в помещение.

### C++ (подписка в `BeginPlay` персонажа / Audio Director)
```cpp
void AMyCharacter::BeginPlay()
{
    Super::BeginPlay();
    if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
    {
        Wind->OnShelterStateChanged.AddDynamic(this, &AMyCharacter::HandleWindShelterChanged);
        Wind->OnGustHitListener.AddDynamic(this, &AMyCharacter::HandleGustHit);
    }
}

void AMyCharacter::HandleWindShelterChanged(bool bInRoom, float Exposure)
{
    // Например, громкий ветер на улице маскирует шаги игрока для AI
    StealthNoiseMasking = bInRoom ? 0.f : Exposure;
}

void AMyCharacter::HandleGustHit(float Strength)
{
    // Лёгкая тряска камеры на сильном порыве (cooldown 2 с уже встроен в подсистему)
    if (APlayerController* PC = Cast<APlayerController>(GetController()))
    {
        if (WindCameraShakeClass)
        {
            PC->ClientStartCameraShake(WindCameraShakeClass, FMath::Clamp(Strength, 0.2f, 1.f));
        }
    }
}
```

### Материалы и Niagara (`MPC_Wind`)
- Канал **`WindFrontLateral.W`** (4-й компонент вектора `WindFrontLateral` в `/WindField/Materials/MPC_Wind` и `NiagaraParameterCollection`) содержит текущий **`ListenerExposure`** (`0` в помещении → `1` на улице).
- Умножай на него `SpawnRate` или `Opacity` ближних частиц снега/пыли вокруг камеры — при входе в дом снег у камеры плавно пропадёт.

---

## 6. TPS-камера (3rd-person) и закрытый транспорт / лифт

**Задача:**
1. В игре от 3-го лица камера висит в 3–4 м за спиной персонажа: когда герой заходит в комнату, камера может оставаться снаружи.
2. Когда герой садится в закрытую машину (120 км/ч) или скоростной лифт, скорость движения транспорта не должна создавать встречный ураган в ушах.

### Настройка TPS (в Details у `WindListenerComponent`)
- **`Probe Origin`** → **`CharacterPositionCameraRotation`**
  *(геометрия укрытий, комнат и проёмов меряется от глаз персонажа `GetPawnViewLocation()`, а стерео-панорама `Balance` / `Window Panning` / `EdgePan` — от поворота камеры!).*

### Посадка в закрытую машину / выход (Blueprint или C++)
```cpp
void AMyVehicle::OnDriverEntered(APawn* Driver)
{
    if (UWindListenerComponent* Listener = FindWindListener(GetWorld()))
    {
        // Гасим встречный поток от скорости машины (0 = закрытая кабина, 0.35 = приоткрытое окно, 1.0 = кабриолет)
        Listener->SetMovementAirflowScale(bIsConvertible ? 1.0f : 0.0f);
    }
    if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
    {
        // Опционально слегка прибираем общий ветер в салоне
        Wind->PushWindDuck(TEXT("VehicleCabin"), 0.45f, 0.4f);
    }
}

void AMyVehicle::OnDriverExited(APawn* Driver)
{
    if (UWindListenerComponent* Listener = FindWindListener(GetWorld()))
    {
        Listener->SetMovementAirflowScale(1.0f);
    }
    if (UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this))
    {
        Wind->PopWindDuck(TEXT("VehicleCabin"), 0.5f);
    }
}
```

Закрытое стекло (`AcousticTransmission = 0.35`) не глушит салон полностью: оно пропускает мягкий приглушённый низкий ветер с любого направления (`0.357` с подветренной или боковой стороны, `0.525` навстречу ветру), а `MovementAirflowScale = 0` при этом убирает только вклад скорости машины, чтобы не было встречного урагана.

---

## 7. Живая демо-сцена `/WindField/Demo/Maps/L_Wind_GameplayShowcase`

Своего GameMode у карты нет: в проекте из шаблона Third Person ходишь его персонажем, в пустом проекте летаешь камерой по умолчанию. В машину (`7`, клавиша `E`) садится любая пешка, включая камеру по умолчанию: на месте водителя её управление приостанавливается, `WASD` ведёт машину, по выходе управление возвращается.

Открой карту `/WindField/Demo/Maps/L_Wind_GameplayShowcase` в UE5 и нажми **Play** (клавиши **`1`–`8`** для прыжков, **`I`** — дебаг-панель с `PERF CPU/GPU/RAM`, **`V`** — визуализация лучей и зон):

| Клавиша | Зона | Что демонстрирует |
|---|---|---|
| **`1`** | `1_Foliage_AudioDriver` | Кусты `SM_WindBush` с `M_WindFoliage` (наклон, раскачка веток и дрожь листьев от `MF_WindFront`) + `UWindAudioDriverComponent` с `MS_WindFoliage`: открытый куст vs куст за бетонной стеной |
| **`2`** | `2a_Open_Window_Room` | Комната с открытым наветренным окном |
| **`3`** | `2b_Closed_Glass_Room` | Такая же комната с закрытым стеклом (`AcousticTransmission = 0.35`, `Porosity = 0.0` — мягкий приглушённый направленный ветер без щелевого свиста) |
| **`4`** | `3_Calm_Zone` | `AWindZone` с профилем `Calm` — пройди на юг в `4_Storm_Zone` и послушай плавный кроссфейд `1.5 с` |
| **`5`** | `4_Storm_Zone` | `AWindZone` с профилем `Storm` (`Intensity = 0.90`) + Niagara-эмиттер бури + принудительный порыв по `T` |
| **`6`** | `5_Venturi_Alley_Stereo` | Узкий продольный переулок (эффект Вентури `×1.20`) с реакторами `SM_WindRod` для проверки TPS и стерео-хора |
| **`7`** | `7_Vehicle_Cabin` | Интерактивная машина `AWindShowcaseVehicle` на 150-метровой трассе: **`E`** сесть/выйти, **`WASD` + `Space`** разгон до 120 км/ч, **`U`** опустить/поднять стёкла (`MovementAirflowScale` `0.0 → 0.55`), **`O`** открыть/закрыть крышу-кабриолет (`1.0`). Лобовое и боковые стёкла имеют `WindObstacleUserData` (`AcousticTransmission = 0.35`): в закрытом салоне слышен мягкий приглушённый ветер на месте и в движении с любого курса, без урагана от скорости. |
| **`8`** | `8_Niagara_WindVFX` | Кейс Niagara VFX: `NiagaraActor` с `/WindField/Demo/VFX/NS_WindLeaves` и `UWindNiagaraDriverComponent` — листья летят по ветру, за бетонной стеной почти не летят, в `Storm`-зоне срываются пачкой. Шорох `MS_WindLeavesSwirl` на каждом эмиттере. |
