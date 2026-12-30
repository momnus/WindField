#include "WindFieldQAControls.h"

#include "CanvasItem.h"
#include "Components/BillboardComponent.h"
#include "Components/InputComponent.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "RHI.h"
#include "WindFieldConsole.h"
#include "WindFieldLog.h"
#include "WindFieldSubsystem.h"
#include "WindListenerComponent.h"
#include "WindZone.h"

namespace WindQAPrivate
{
	const FColor Cyan(80, 230, 255);
	const FColor Text(225, 230, 235);
	const FColor Dim(140, 150, 160);
	const FColor On(110, 230, 120);
	const FColor Off(255, 150, 60);

	const FKey NumberKeys[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five,
		EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine };

	const TCHAR* ProviderName(EWindProviderKind Kind)
	{
		switch (Kind)
		{
		case EWindProviderKind::WindDirectionalSource: return TEXT("WindDirectionalSource");
		case EWindProviderKind::Custom: return TEXT("custom provider");
		default: return TEXT("profile default");
		}
	}

	const TCHAR* CompassDirection(const FVector2D& Dir)
	{
		if (Dir.IsNearlyZero())
		{
			return TEXT("?");
		}
		float Deg = FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X));
		if (Deg < 0.f)
		{
			Deg += 360.f;
		}
		static const TCHAR* Names[8] = { TEXT("+X"), TEXT("+X+Y"), TEXT("+Y"), TEXT("-X+Y"), TEXT("-X"), TEXT("-X-Y"), TEXT("-Y"), TEXT("+X-Y") };
		return Names[FMath::RoundToInt(Deg / 45.f) % 8];
	}
}

AWindFieldQAControls::AWindFieldQAControls()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.25f;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
#if WITH_EDITORONLY_DATA
	if (UBillboardComponent* Sprite = CreateEditorOnlyDefaultSubobject<UBillboardComponent>(TEXT("Sprite")))
	{
		Sprite->SetupAttachment(RootComponent);
		Sprite->bIsScreenSizeScaled = true;
	}
#endif
}

void AWindFieldQAControls::BeginPlay()
{
	Super::BeginPlay();

#if UE_BUILD_SHIPPING
	SetActorTickEnabled(false);
	return;
#else
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		StartProfileRow = Wind->GetProfileRowName();
		Intensity = Wind->GetIntensity();
	}
	DrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateUObject(this, &AWindFieldQAControls::DrawPanel));
	TryBindInput();
#endif
}

void AWindFieldQAControls::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
#if !UE_BUILD_SHIPPING
	UDebugDrawService::Unregister(DrawHandle);
#endif
	Super::EndPlay(EndPlayReason);
}

void AWindFieldQAControls::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bInputBound)
	{
		TryBindInput();
	}
}

bool AWindFieldQAControls::TryBindInput()
{
	APlayerController* PC = (GetWorld() && GEngine) ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr;
	if (!PC || !PC->IsLocalController())
	{
		return false;
	}
	EnableInput(PC);
	if (!InputComponent)
	{
		return false;
	}
	InputComponent->BindKey(GeometryKey, IE_Pressed, this, &AWindFieldQAControls::ToggleGeometry);
	InputComponent->BindKey(FrontsKey, IE_Pressed, this, &AWindFieldQAControls::ToggleFronts);
	InputComponent->BindKey(GustKey, IE_Pressed, this, &AWindFieldQAControls::TriggerGust);
	InputComponent->BindKey(ReplayKey, IE_Pressed, this, &AWindFieldQAControls::ReplaySeed);
	InputComponent->BindKey(NextSeedKey, IE_Pressed, this, &AWindFieldQAControls::NextSeed);
	InputComponent->BindKey(ProfileKey, IE_Pressed, this, &AWindFieldQAControls::ToggleProfile);
	InputComponent->BindKey(DebugKey, IE_Pressed, this, &AWindFieldQAControls::CycleDebug);
	InputComponent->BindKey(StatKey, IE_Pressed, this, &AWindFieldQAControls::ToggleStat);
	InputComponent->BindKey(IntensityDownKey, IE_Pressed, this, &AWindFieldQAControls::IntensityDown);
	InputComponent->BindKey(IntensityUpKey, IE_Pressed, this, &AWindFieldQAControls::IntensityUp);
	InputComponent->BindKey(PanelKey, IE_Pressed, this, &AWindFieldQAControls::TogglePanel);
	for (int32 i = 0; i < Stops.Num() && i < static_cast<int32>(UE_ARRAY_COUNT(WindQAPrivate::NumberKeys)); ++i)
	{
		InputComponent->BindKey(WindQAPrivate::NumberKeys[i], IE_Pressed, this, &AWindFieldQAControls::JumpToStop);
	}
	bInputBound = true;
	SetActorTickEnabled(false);
	return true;
}

UWindFieldSubsystem* AWindFieldQAControls::GetWind() const
{
	return UWindFieldSubsystem::Get(this);
}

UWindListenerComponent* AWindFieldQAControls::FindListener()
{
	if (!Listener.IsValid() && GetWorld())
	{
		for (TActorIterator<AActor> It(GetWorld()); It; ++It)
		{
			if (UWindListenerComponent* Found = It->FindComponentByClass<UWindListenerComponent>())
			{
				Listener = Found;
				break;
			}
		}
	}
	return Listener.Get();
}

int32 AWindFieldQAControls::NearestStop() const
{
	// Measure from where the wind listener measured, so the zone matches what is heard.
	const UWindListenerComponent* L = Listener.Get();
	if (!L || !L->bHasMeasured)
	{
		return INDEX_NONE;
	}
	const FVector P = L->ListenerLocation;
	int32 Best = INDEX_NONE;
	float BestDistSq = TNumericLimits<float>::Max();
	for (int32 i = 0; i < Stops.Num(); ++i)
	{
		const float DistSq = FVector::DistSquared2D(P, Stops[i].Location);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			Best = i;
		}
	}
	return Best;
}

void AWindFieldQAControls::Notify(const FString& Message) const
{
	UE_LOG(LogWindField, Display, TEXT("QA: %s"), *Message);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(static_cast<uint64>(0x57514141), 2.5f, WindQAPrivate::Cyan, Message);
	}
}

// ============================================================================ actions

void AWindFieldQAControls::ToggleGeometry()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		const bool bBypass = !Wind->IsGeometryBypassed();
		Wind->SetBypassGeometry(bBypass);
		if (!bBypass)
		{
			WindFieldCVars::BypassGeometry = 0;
		}
		Notify(bBypass ? TEXT("Geometry OFF: open-field wind (A/B)") : TEXT("Geometry ON"));
	}
}

void AWindFieldQAControls::ToggleFronts()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		const bool bBypass = !Wind->AreFrontsBypassed();
		Wind->SetBypassFronts(bBypass);
		if (!bBypass)
		{
			WindFieldCVars::BypassFronts = 0;
		}
		Notify(bBypass ? TEXT("Gust fronts OFF (A/B)") : TEXT("Gust fronts ON"));
	}
}

void AWindFieldQAControls::TriggerGust()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		if (Wind->AreFrontsBypassed())
		{
			Notify(TEXT("Fronts are off: press F first"));
		}
		else if (Wind->IsGustActive())
		{
			Notify(TEXT("A gust is already passing"));
		}
		else
		{
			float Seconds = 0.f;
			const int32 Index = Wind->GetNextGust(Seconds);
			Wind->TriggerGust();
			Notify(FString::Printf(TEXT("Gust #%d now"), Index));
		}
	}
}

void AWindFieldQAControls::ReplaySeed()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		Wind->SetSeed(Wind->GetSeed());
		Wind->TriggerGust();
		Notify(FString::Printf(TEXT("Seed %d replayed: gust #0 again"), Wind->GetSeed()));
	}
}

void AWindFieldQAControls::NextSeed()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		Wind->SetSeed(Wind->GetSeed() + 1);
		Notify(FString::Printf(TEXT("Seed %d: a new gust sequence"), Wind->GetSeed()));
	}
}

void AWindFieldQAControls::ToggleProfile()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		const FName Target = Wind->GetProfileRowName() == AlternateProfileRow ? StartProfileRow : AlternateProfileRow;
		const bool bFound = Wind->SetProfileRow(Target);
		Notify(FString::Printf(TEXT("Profile %s%s"), *Target.ToString(), bFound ? TEXT("") : TEXT(" (missing: built-in defaults)")));
	}
}

void AWindFieldQAControls::CycleDebug()
{
	WindFieldCVars::Debug = (WindFieldCVars::Debug + 1) % 3;
	static const TCHAR* Names[] = { TEXT("off"), TEXT("text"), TEXT("text + rays + front + terrain + rooms") };
	Notify(FString::Printf(TEXT("wind.Debug %d: %s"), WindFieldCVars::Debug, Names[WindFieldCVars::Debug]));
}

void AWindFieldQAControls::ToggleStat()
{
	if (APlayerController* PC = (GetWorld() && GEngine) ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr)
	{
		PC->ConsoleCommand(TEXT("stat WindField"));
		bStatShown = !bStatShown;
	}
}

void AWindFieldQAControls::IntensityDown()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		Intensity = FMath::Clamp((Intensity < 0.f ? Wind->GetIntensity() : Intensity) - IntensityStep, 0.f, 1.f);
		Wind->SetIntensity(Intensity);
		Notify(FString::Printf(TEXT("Intensity %.2f"), Intensity));
	}
}

void AWindFieldQAControls::IntensityUp()
{
	if (UWindFieldSubsystem* Wind = GetWind())
	{
		Intensity = FMath::Clamp((Intensity < 0.f ? Wind->GetIntensity() : Intensity) + IntensityStep, 0.f, 1.f);
		Wind->SetIntensity(Intensity);
		Notify(FString::Printf(TEXT("Intensity %.2f"), Intensity));
	}
}

void AWindFieldQAControls::TogglePanel()
{
	bShowPanel = !bShowPanel;
}

void AWindFieldQAControls::JumpToStop(FKey Key)
{
	int32 Index = INDEX_NONE;
	for (int32 i = 0; i < static_cast<int32>(UE_ARRAY_COUNT(WindQAPrivate::NumberKeys)); ++i)
	{
		if (WindQAPrivate::NumberKeys[i] == Key)
		{
			Index = i;
		}
	}
	APlayerController* PC = (GetWorld() && GEngine) ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr;
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Stops.IsValidIndex(Index) || !Pawn)
	{
		return;
	}
	const FWindQAStop& Stop = Stops[Index];
	const FRotator Rotation(0.f, Stop.Yaw, 0.f);
	Pawn->TeleportTo(Stop.Location, Rotation);
	PC->SetControlRotation(Rotation);
	Notify(FString::Printf(TEXT("%d  %s"), Index + 1, *Stop.Name));
}

// ============================================================================ panel

void AWindFieldQAControls::DrawPanel(UCanvas* Canvas, APlayerController* PC)
{
	using namespace WindQAPrivate;

	// UDebugDrawService passes no player controller: find our world through the view being drawn,
	// so editor viewports and other PIE instances skip this panel.
	const FSceneViewFamily* Family = (Canvas && Canvas->SceneView) ? Canvas->SceneView->Family : nullptr;
	const UWorld* ViewWorld = (Family && Family->Scene) ? Family->Scene->GetWorld() : nullptr;
	if (!bShowPanel || !Canvas || !GEngine || ViewWorld != GetWorld())
	{
		return;
	}
	UWindFieldSubsystem* Wind = GetWind();
	UFont* Font = GEngine->GetSmallFont();
	const float S = PanelScale * FMath::Max(Canvas->ClipY / 1080.f, 0.75f);
	const float LineH = Font->GetMaxCharHeight() * S * 1.18f;

	struct FLine
	{
		FString Left;
		FString Mid;
		FString Right;
		FColor MidColor;
		bool bHeader = false;
	};
	TArray<FLine> Lines;
	auto Add = [&Lines](const FString& L, const FString& M = FString(), const FString& R = FString(), FColor C = Text)
	{
		Lines.Add({ L, M, R, C, false });
	};
	auto Header = [&Lines](const FString& L)
	{
		Lines.Add({ L, FString(), FString(), Cyan, true });
	};

	Header(FString::Printf(TEXT("%s      [%s] hide"), *Title, *PanelKey.GetDisplayName().ToString()));
	FindListener();
	const int32 Here = NearestStop();
	if (Stops.IsValidIndex(Here))
	{
		Add(FString::Printf(TEXT("Zone %d  %s"), Here + 1, *Stops[Here].Name));
		if (!Stops[Here].Hint.IsEmpty())
		{
			Add(FString::Printf(TEXT("  %s"), *Stops[Here].Hint), FString(), FString(), Dim);
			Lines.Last().MidColor = Dim;
		}
	}

	Header(TEXT("STATE"));
	if (!Wind)
	{
		Add(TEXT("No WindFieldSubsystem in this world"), FString(), FString(), Off);
	}
	else
	{
		Add(FString::Printf(TEXT("Wind  I %.2f   U %.1f m/s   env %.2f   from %s"), Wind->GetIntensity(), Wind->GetSpeed(),
			Wind->GetGustEnvelope(), ProviderName(Wind->GetProviderKind())));
		float NextIn = 0.f;
		const int32 Next = Wind->GetNextGust(NextIn);
		if (Wind->IsGustActive())
		{
			const FWindFront Front = Wind->GetActiveFront();
			const UWindListenerComponent* L = FindListener();
			const float AtYou = L ? L->FrontGust : 0.f;
			const FString WidthStr = Front.HalfWidth_cm > 0.f
				? FString::Printf(TEXT("w %.0f m  off %+.0f m"), (2.f * Front.HalfWidth_cm) / 100.f, Front.LateralOffset_cm / 100.f)
				: FString(TEXT("w inf"));
			Add(FString::Printf(TEXT("Front #%d passing   %.0f m   %s   A %.2f   at you %.2f"),
				Front.Index, Front.Position_cm / 100.f, *WidthStr, Front.Amplitude, AtYou));
		}
		else
		{
			Add(Wind->AreFrontsBypassed() ? FString(TEXT("Front  off"))
				: FString::Printf(TEXT("Front  next #%d in %.1f s"), Next, NextIn));
		}
		const FName Row = Wind->GetProfileRowName();
		const AWindZone* Zone = Wind->GetActiveZone();
		Add(FString::Printf(TEXT("Profile %s   seed %d   wind zone %s"), Row.IsNone() ? TEXT("(built-in)") : *Row.ToString(),
			Wind->GetSeed(), Zone ? *Zone->GetActorNameOrLabel() : TEXT("none")));
		const TArray<FWindGustRecord> Gusts = Wind->GetRecentGusts();
		if (Gusts.Num() > 0)
		{
			FString Recent;
			for (int32 i = FMath::Max(0, Gusts.Num() - 4); i < Gusts.Num(); ++i)
			{
				Recent += FString::Printf(TEXT("  #%d %.0fs %+.0f%s %.2f %.0fm"), Gusts[i].Index, Gusts[i].Interval_s,
					Gusts[i].YawOffset_deg, TEXT("deg"), Gusts[i].Strength, Gusts[i].Length_m);
			}
			Add(TEXT("Gusts") + Recent, FString(), FString(), Dim);
		}
		int32 InRange = 0;
		const int32 Registered = Wind->GetReactorCount(InRange);
		Add(FString::Printf(TEXT("Reactors %d registered, %d in range"), Registered, InRange));
	}

	// ---- PERF (CPU / GPU / RAM) ----
	Header(TEXT("PERF (CPU / GPU / RAM)"));
	{
		const UWindListenerComponent* L = FindListener();
		const float SubMs = Wind ? Wind->GetLastTickTime_ms() : 0.f;
		const float ProbeMs = L ? L->ProbeTime_ms : 0.f;
		// The budget is about a frame. The last tick and the last probe stand beside it: they do not run every frame, so their sum is not a frame's cost.
		const float WindCpuMs = (Wind ? Wind->GetAverageFrameTime_ms() : 0.f) + (L ? L->GetAverageFrameTime_ms() : 0.f);
		const float FrameMs = static_cast<float>(FApp::GetDeltaTime() * 1000.0);
		const float GpuFrameMs = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
		bool bHasMPC = false, bHasNiagara = false;
		if (Wind)
		{
			Wind->IsPublishingToGPU(bHasMPC, bHasNiagara);
		}
		const int64 PluginBytes = (Wind ? Wind->GetMemoryFootprintBytes() : 0)
			+ (L ? static_cast<int64>(sizeof(*L) + L->RoomOpenings.GetAllocatedSize() + L->SingingVoices.GetAllocatedSize()) : 0);
		const float PluginKB = static_cast<float>(PluginBytes) / 1024.f;
		const FPlatformMemoryStats MemStats = FPlatformMemory::GetStats();
		const float ProcMB = static_cast<float>(MemStats.UsedPhysical) / (1024.f * 1024.f);

		Add(FString::Printf(TEXT("CPU   Wind %.3f ms per frame (last tick %.3f, last probe %.3f)   Frame %.1f ms"), WindCpuMs, SubMs, ProbeMs, FrameMs),
			FString(), FString(), WindCpuMs < 0.1f ? On : Off);
		Add(FString::Printf(TEXT("GPU   Frame %.2f ms   MPC %s   Niagara %s"),
			GpuFrameMs, bHasMPC ? TEXT("ON") : TEXT("off"), bHasNiagara ? TEXT("ON") : TEXT("off")),
			FString(), FString(), Text);
		Add(FString::Printf(TEXT("RAM   Wind %.1f KB   Process %.0f MB"), PluginKB, ProcMB),
			FString(), FString(), Text);
	}
	if (const UWindListenerComponent* L = FindListener())
	{
		Add(FString::Printf(TEXT("Listener  exp %.2f  chan %.2f  bal %+.2f"), L->Exposure, L->Channel, L->Balance));
		Add(FString::Printf(TEXT("          open %.2f  to wind %.2f  sky %.2f  local U x%.2f"), L->OmniOpen, L->UpwindOpen, L->Sky,
			L->LocalSpeedFactor));
		Add(FString::Printf(TEXT("          head air %.1f m/s (you %.1f m/s)  from %s  height %.1f m x%.2f  sent I %.2f bal %+.2f"),
			L->HeadAirflow_ms, L->ListenerVelocity.Size() / 100.f,
			L->WindSide > 0.3f ? TEXT("right") : (L->WindSide < -0.3f ? TEXT("left") : TEXT("front/back")),
			L->GroundHeight_m, L->HeightFactor, L->SentIntensity, L->SentBalance));
		const FString Lee = L->UpwindObstacleHeight_m > 0.f
			? FString::Printf(TEXT("upwind obstacle %.1f m high, %.1f m away, porosity %.2f"), L->UpwindObstacleHeight_m,
				L->UpwindObstacleDistance_m, L->UpwindObstaclePorosity)
			: FString(TEXT("no upwind obstacle"));
		Add(FString::Printf(TEXT("          %s  to wind %.2f   %.1f m above %s  rays %d, %.3f ms"), *Lee, L->UpwindOpen,
			L->GroundHeight_m, L->bHeightFromTerrain ? TEXT("terrain") : TEXT("floor"), L->ProbeTraceCount, L->ProbeTime_ms));
		const FString TerrainLine = L->bTerrainRingValid
			? FString::Printf(TEXT("          terrain dH %+.1f m  upwind slope %+.2f  x%.2f (%d/8)"),
				L->TerrainDeltaH_m, L->TerrainUpwindSlope, L->TerrainSpeedFactor, L->TerrainSampleCount)
			: FString(TEXT("          terrain  no ring (x1.00)"));
		Add(TerrainLine, FString(), FString(), L->bTerrainRingValid ? Text : Dim);
		if (L->bInRoom)
		{
			const TCHAR* ResKind = L->RoomResonance_Hz <= 0.f ? TEXT("none") : (L->RoomResonance_Hz < 30.f ? TEXT("buffet") : TEXT("hum"));
			Add(FString::Printf(TEXT("          room YES  opening %.2f  V %.0f m3 (h %.1f m)  f_H %.1f Hz (%s)"),
				L->Opening, L->RoomVolume_m3, L->RoomHeight_m, L->RoomResonance_Hz, ResKind),
				FString(), FString(), L->Opening > 0.05f ? On : Text);
			if (L->RoomOpenings.IsEmpty())
			{
				Add(TEXT("          openings  none (closed room)"), FString(), FString(), Dim);
			}
			else
			{
				for (int32 i = 0; i < L->RoomOpenings.Num(); ++i)
				{
					const FWindRoomOpening& Op = L->RoomOpenings[i];
					const TCHAR* WindFacing = Op.WindWeight >= 0.65f ? TEXT("upwind") : (Op.WindWeight <= 0.3f ? TEXT("downwind") : TEXT("side"));
					const FString SlitTag = Op.bIsSlit ? FString::Printf(TEXT("  [SLIT %.0f Hz]"), Op.SlitFreq_Hz) : TEXT("");
					Add(FString::Printf(TEXT("          open %d  %s (%s, w=%.2f)  %.2fm x %.2fm  wall %.2fm%s"),
						i + 1, CompassDirection(Op.Direction), WindFacing, Op.WindWeight,
						Op.Width_m, Op.Height_m, Op.WallThickness_m, *SlitTag),
						FString(), FString(), Op.bIsSlit ? Cyan : (Op.WindWeight >= 0.65f ? On : Text));
				}
			}
		}
		else
		{
			Add(TEXT("          room no (outdoors)"), FString(), FString(), Dim);
		}
		Add(FString::Printf(TEXT("          front %.2f / %.2f   env %.2f"), L->FrontGust, L->EdgeFront, L->GustEnvelope));
		for (int32 i = 0; i < L->SingingVoices.Num(); ++i)
		{
			const FWindSingingVoice& V = L->SingingVoices[i];
			if (V.ReactorId != 0 && V.Amount > 0.f)
			{
				const FString LockStr = V.bLocked
					? FString::Printf(TEXT("LOCK h%d"), V.LockedHarmonic)
					: TEXT("free");
				Add(FString::Printf(TEXT("          sing %d  %s   %.0f Hz   %s   x%.2f (d=%.1f mm)"),
					i + 1, *V.Name, V.Frequency_Hz, *LockStr, V.Amount, V.EffectiveDiameter_mm),
					FString(), FString(), V.bLocked ? On : Text);
			}
			else
			{
				Add(FString::Printf(TEXT("          sing %d  -"), i + 1), FString(), FString(), Dim);
			}
		}
	}
	else
	{
		Add(TEXT("Listener  none: add Wind Listener to the wind bed actor"), FString(), FString(), Off);
	}

	Header(TEXT("KEYS"));
	auto Key = [](const FKey& K) { return FString::Printf(TEXT("[%s]"), *K.GetDisplayName().ToString()); };
	const bool bGeo = Wind && !Wind->IsGeometryBypassed();
	const bool bFronts = Wind && !Wind->AreFrontsBypassed();
	Add(Key(GeometryKey) + TEXT(" Geometry"), bGeo ? TEXT("ON") : TEXT("OFF"), TEXT("A/B: shelter, drafts, singing"), bGeo ? On : Off);
	Add(Key(FrontsKey) + TEXT(" Gust fronts"), bFronts ? TEXT("ON") : TEXT("OFF"), TEXT("A/B: travelling gusts"), bFronts ? On : Off);
	Add(Key(GustKey) + TEXT(" Gust now"), FString(), TEXT("next scheduled gust, no waiting"));
	Add(Key(ReplayKey) + TEXT(" Replay seed"), FString(), TEXT("same seed, gust #0 again"));
	Add(Key(NextSeedKey) + TEXT(" Next seed"), FString(), TEXT("another gust sequence"));
	const FName Row = Wind ? Wind->GetProfileRowName() : NAME_None;
	Add(Key(ProfileKey) + TEXT(" Profile"), Row.IsNone() ? TEXT("-") : Row.ToString(),
		FString::Printf(TEXT("<-> %s"), *(Row == AlternateProfileRow ? StartProfileRow : AlternateProfileRow).ToString()));
	Add(Key(DebugKey) + TEXT(" Debug draw"), FString::FromInt(WindFieldCVars::Debug), TEXT("0 off, 1 text, 2 rays + front + terrain + rooms"));
	Add(Key(StatKey) + TEXT(" stat WindField"), bStatShown ? TEXT("ON") : TEXT("OFF"), TEXT("CPU cost on screen"), bStatShown ? On : Dim);
	Add(Key(IntensityDownKey) + TEXT(" ") + Key(IntensityUpKey) + TEXT(" Intensity"),
		Wind ? FString::Printf(TEXT("%.2f"), Wind->GetIntensity()) : TEXT("-"), TEXT("weaker / stronger"));
	if (Stops.Num() > 0)
	{
		Header(TEXT("JUMP"));
		for (int32 i = 0; i < Stops.Num() && i < static_cast<int32>(UE_ARRAY_COUNT(NumberKeys)); ++i)
		{
			Add(FString::Printf(TEXT("[%d] %s"), i + 1, *Stops[i].Name), FString(), FString(), i == Here ? Cyan : Text);
			Lines.Last().MidColor = i == Here ? Cyan : Text;
		}
	}

	// Measure, then draw a translucent box with three columns.
	float LeftW = 0.f, MidW = 0.f, RightW = 0.f;
	for (const FLine& Line : Lines)
	{
		float W, H;
		Canvas->TextSize(Font, Line.Left, W, H, S, S);
		if (Line.Mid.IsEmpty() && Line.Right.IsEmpty())
		{
			continue;
		}
		LeftW = FMath::Max(LeftW, W);
		Canvas->TextSize(Font, Line.Mid, W, H, S, S);
		MidW = FMath::Max(MidW, W);
		Canvas->TextSize(Font, Line.Right, W, H, S, S);
		RightW = FMath::Max(RightW, W);
	}
	const float Gap = 14.f * S;
	float Width = LeftW + Gap + MidW + Gap + RightW;
	for (const FLine& Line : Lines)
	{
		if (Line.Mid.IsEmpty() && Line.Right.IsEmpty())
		{
			float W, H;
			Canvas->TextSize(Font, Line.Left, W, H, S, S);
			Width = FMath::Max(Width, W);
		}
	}
	const float Pad = 12.f * S;
	const float BoxW = Width + 2.f * Pad;
	const float BoxH = Lines.Num() * LineH + 2.f * Pad;
	const float X0 = Canvas->ClipX - BoxW - 24.f * S;
	// Position higher (16px from top) and clamp vertically so the panel stays above bottom/side debug overlays.
	const float Y0 = FMath::Max(12.f, FMath::Min(16.f * S, Canvas->ClipY - BoxH - 12.f));

	FCanvasTileItem Box(FVector2D(X0, Y0), FVector2D(BoxW, BoxH), FLinearColor(0.02f, 0.03f, 0.04f, 0.72f));
	Box.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Box);

	float Y = Y0 + Pad;
	for (const FLine& Line : Lines)
	{
		const float X = X0 + Pad;
		if (Line.bHeader && &Line != &Lines[0])
		{
			FCanvasTileItem Rule(FVector2D(X, Y + 2.f), FVector2D(Width, 1.f), FLinearColor(0.3f, 0.9f, 1.f, 0.35f));
			Rule.BlendMode = SE_BLEND_Translucent;
			Canvas->DrawItem(Rule);
		}
		Canvas->SetDrawColor(Line.bHeader ? Cyan : (Line.Mid.IsEmpty() && Line.Right.IsEmpty() ? Line.MidColor : Text));
		Canvas->DrawText(Font, Line.Left, X, Y + (Line.bHeader ? 4.f : 0.f), S, S);
		if (!Line.Mid.IsEmpty())
		{
			Canvas->SetDrawColor(Line.MidColor);
			Canvas->DrawText(Font, Line.Mid, X + LeftW + Gap, Y, S, S);
		}
		if (!Line.Right.IsEmpty())
		{
			Canvas->SetDrawColor(Dim);
			Canvas->DrawText(Font, Line.Right, X + LeftW + Gap + MidW + Gap, Y, S, S);
		}
		Y += LineH;
	}
}
