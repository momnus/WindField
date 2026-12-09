#include "GameplayDebuggerCategory_WindField.h"

#if WITH_GAMEPLAY_DEBUGGER

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "WindFieldSubsystem.h"
#include "WindListenerComponent.h"
#include "WindZone.h"

FGameplayDebuggerCategory_WindField::FGameplayDebuggerCategory_WindField()
{
	bShowOnlyWithDebugActor = false;
	SetDataPackReplication<FRepData>(&DataPack);
}

TSharedRef<FGameplayDebuggerCategory> FGameplayDebuggerCategory_WindField::MakeInstance()
{
	return MakeShareable(new FGameplayDebuggerCategory_WindField());
}

void FGameplayDebuggerCategory_WindField::FRepData::Serialize(FArchive& Ar)
{
	Ar << Lines;
}

void FGameplayDebuggerCategory_WindField::CollectData(APlayerController* OwnerPC, AActor* DebugActor)
{
	DataPack.Lines.Reset();
	UWorld* World = OwnerPC ? OwnerPC->GetWorld() : nullptr;
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(World);
	if (!Wind)
	{
		DataPack.Lines.Add(TEXT("{red}No Wind Field in this world"));
		return;
	}
	static const TCHAR* Providers[] = { TEXT("profile default"), TEXT("WindDirectionalSource"), TEXT("custom provider") };
	const AWindZone* Zone = Wind->GetActiveZone();
	DataPack.Lines.Add(FString::Printf(TEXT("{white}Wind  I {yellow}%.2f{white}  U {yellow}%.1f m/s{white}  env {yellow}%.2f{white}  from {cyan}%s{white}  zone {cyan}%s"),
		Wind->GetIntensity(), Wind->GetSpeed(), Wind->GetGustEnvelope(),
		Providers[FMath::Clamp(static_cast<int32>(Wind->GetProviderKind()), 0, 2)],
		Zone ? *Zone->GetActorNameOrLabel() : TEXT("none")));

	float NextIn = 0.f;
	const int32 Next = Wind->GetNextGust(NextIn);
	if (Wind->IsGustActive())
	{
		const FWindFront Front = Wind->GetActiveFront();
		const FString WidthStr = Front.HalfWidth_cm > 0.f
			? FString::Printf(TEXT("%.0f m"), (2.f * Front.HalfWidth_cm) / 100.f)
			: FString(TEXT("inf"));
		DataPack.Lines.Add(FString::Printf(TEXT("{white}Front #%d  {yellow}%.0f m{white}  yaw %.0f  width {yellow}%s{white}  off {yellow}%+.0f m{white}  A {yellow}%.2f"),
			Front.Index, Front.Position_cm / 100.f, Front.Yaw_deg, *WidthStr, Front.LateralOffset_cm / 100.f, Front.Amplitude));
	}
	else
	{
		DataPack.Lines.Add(Wind->AreFrontsBypassed() ? FString(TEXT("{white}Front {red}off"))
			: FString::Printf(TEXT("{white}Front  next #%d in {yellow}%.1f s"), Next, NextIn));
	}
	const FName Row = Wind->GetProfileRowName();
	int32 InRange = 0;
	const int32 Registered = Wind->GetReactorCount(InRange);
	DataPack.Lines.Add(FString::Printf(TEXT("{white}Profile {cyan}%s{white}  seed %d  reactors %d, in range {yellow}%d{white}  bypass geometry %s, fronts %s"),
		Row.IsNone() ? TEXT("(built-in)") : *Row.ToString(), Wind->GetSeed(), Registered, InRange,
		Wind->IsGeometryBypassed() ? TEXT("{red}ON{white}") : TEXT("off"), Wind->AreFrontsBypassed() ? TEXT("{red}ON{white}") : TEXT("off")));

	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (const UWindListenerComponent* L = It->FindComponentByClass<UWindListenerComponent>())
		{
			DataPack.Lines.Add(FString::Printf(TEXT("{white}Listener on %s  exp {yellow}%.2f{white}  chan {yellow}%.2f{white}  bal {yellow}%+.2f{white}  edge {yellow}%.0f mm x %.2f{white}  front %.2f / %.2f  env %.2f"),
				*It->GetActorNameOrLabel(), L->Exposure, L->Channel, L->Balance, L->EdgeDiameter_mm, L->EdgeAmount, L->FrontGust, L->EdgeFront, L->GustEnvelope));
			DataPack.Lines.Add(FString::Printf(TEXT("{white}          open {yellow}%.2f{white}  to wind {yellow}%.2f{white}  sky {yellow}%.2f{white}  local U x{yellow}%.2f"),
				L->OmniOpen, L->UpwindOpen, L->Sky, L->LocalSpeedFactor));
			DataPack.Lines.Add(FString::Printf(TEXT("{white}          head air {yellow}%.1f m/s{white}  side {yellow}%+.2f{white}  height {yellow}%.1f m x%.2f{white}  sent I {yellow}%.2f{white} bal {yellow}%+.2f"),
				L->HeadAirflow_ms, L->WindSide, L->GroundHeight_m, L->HeightFactor, L->SentIntensity, L->SentBalance));
			DataPack.Lines.Add(L->UpwindObstacleHeight_m > 0.f
				? FString::Printf(TEXT("{white}          upwind obstacle {yellow}%.1f m{white} high, {yellow}%.1f m{white} away, porosity {yellow}%.2f{white}  to wind {yellow}%.2f{white}  %.1f m above %s  rays %d"),
					L->UpwindObstacleHeight_m, L->UpwindObstacleDistance_m, L->UpwindObstaclePorosity, L->UpwindOpen, L->GroundHeight_m,
					L->bHeightFromTerrain ? TEXT("{cyan}terrain{white}") : TEXT("floor"), L->ProbeTraceCount)
				: FString::Printf(TEXT("{white}          no upwind obstacle  to wind {yellow}%.2f{white}  %.1f m above %s  rays %d"),
					L->UpwindOpen, L->GroundHeight_m, L->bHeightFromTerrain ? TEXT("{cyan}terrain{white}") : TEXT("floor"), L->ProbeTraceCount));
			DataPack.Lines.Add(L->bTerrainRingValid
				? FString::Printf(TEXT("{white}          terrain dH {yellow}%+.1f m{white}  upwind slope {yellow}%+.2f{white}  speed {yellow}x%.2f{white} (%d/8)"),
					L->TerrainDeltaH_m, L->TerrainUpwindSlope, L->TerrainSpeedFactor, L->TerrainSampleCount)
				: FString(TEXT("{grey}          terrain  no ring (x1.00)")));
			if (L->bInRoom)
			{
				const TCHAR* ResKind = L->RoomResonance_Hz <= 0.f ? TEXT("none") : (L->RoomResonance_Hz < 30.f ? TEXT("buffet") : TEXT("hum"));
				DataPack.Lines.Add(FString::Printf(TEXT("{white}          room {green}YES{white}  opening {yellow}%.2f{white}  V {yellow}%.0f m3{white} (h %.1f m)  f_H {yellow}%.1f Hz{white} (%s)  traces %d"),
					L->Opening, L->RoomVolume_m3, L->RoomHeight_m, L->RoomResonance_Hz, ResKind, L->RoomTraceCount));
				if (L->RoomOpenings.IsEmpty())
				{
					DataPack.Lines.Add(TEXT("{grey}          openings  none (closed room)"));
				}
				else
				{
					for (int32 i = 0; i < L->RoomOpenings.Num(); ++i)
					{
						const FWindRoomOpening& Op = L->RoomOpenings[i];
						const TCHAR* DirName = TEXT("?");
						if (!Op.Direction.IsNearlyZero())
						{
							float Deg = FMath::RadiansToDegrees(FMath::Atan2(Op.Direction.Y, Op.Direction.X));
							if (Deg < 0.f)
							{
								Deg += 360.f;
							}
							static const TCHAR* Compass[8] = { TEXT("+X"), TEXT("+X+Y"), TEXT("+Y"), TEXT("-X+Y"), TEXT("-X"), TEXT("-X-Y"), TEXT("-Y"), TEXT("+X-Y") };
							DirName = Compass[FMath::RoundToInt(Deg / 45.f) % 8];
						}
						const TCHAR* WindFacing = Op.WindWeight >= 0.65f ? TEXT("{green}upwind{white}") : (Op.WindWeight <= 0.3f ? TEXT("{yellow}downwind{white}") : TEXT("side"));
						const FString SlitStr = Op.bIsSlit ? FString::Printf(TEXT("  {cyan}[SLIT %.0f Hz]{white}"), Op.SlitFreq_Hz) : TEXT("");
						DataPack.Lines.Add(FString::Printf(TEXT("{white}          open %d  %s (%s, w=%.2f)  %.2fm x %.2fm  wall %.2fm%s"),
							i + 1, DirName, WindFacing, Op.WindWeight, Op.Width_m, Op.Height_m, Op.WallThickness_m, *SlitStr));
					}
				}
			}
			else
			{
				DataPack.Lines.Add(TEXT("{grey}          room  no (outdoors)"));
			}
			for (int32 i = 0; i < L->SingingVoices.Num(); ++i)
			{
				const FWindSingingVoice& V = L->SingingVoices[i];
				if (V.ReactorId != 0 && V.Amount > 0.f)
				{
					DataPack.Lines.Add(FString::Printf(TEXT("{white}          sing %d  {cyan}%s{white}  {yellow}%.0f Hz{white}  lock %s  amount {yellow}%.2f{white} (d %.1f mm)"),
						i + 1, *V.Name, V.Frequency_Hz,
						V.bLocked ? *FString::Printf(TEXT("{green}YES (h%d){white}"), V.LockedHarmonic) : TEXT("no"),
						V.Amount, V.EffectiveDiameter_mm));
				}
				else
				{
					DataPack.Lines.Add(FString::Printf(TEXT("{grey}          sing %d  none"), i + 1));
				}
			}
			break;
		}
	}
}

void FGameplayDebuggerCategory_WindField::DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext)
{
	for (const FString& Line : DataPack.Lines)
	{
		CanvasContext.Print(Line);
	}
}

#endif // WITH_GAMEPLAY_DEBUGGER
