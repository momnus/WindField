#include "WindFieldEditorLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/AudioComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/DataTable.h"
#include "Engine/StaticMesh.h"
#include "Engine/WindDirectionalSource.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Docking/TabManager.h"
#include "Materials/MaterialParameterCollection.h"
#include "ScopedTransaction.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "WindFieldLog.h"
#include "WindFieldSettings.h"
#include "WindListenerComponent.h"
#include "Algo/Sort.h"
#include "PhysicsEngine/BodySetup.h"
#include "WindReactorUserData.h"
#include "WindObstacleUserData.h"

bool UWindFieldEditorLibrary::SetMeshReactorData(UStaticMesh* Mesh, float Diameter_mm, float Radius_cm, FName GlowParameter,
	int32 GlowMaterialSlot, int32 GlowCustomDataIndex, EWindReactorAxis Axis,
	float NaturalFrequency_Hz, float LockInWidth, int32 Harmonics, float DiameterJitter)
{
	if (!Mesh)
	{
		return false;
	}
	Mesh->Modify();

	UWindReactorUserData* Data = Cast<UWindReactorUserData>(Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()));
	if (!Data)
	{
		Data = NewObject<UWindReactorUserData>(Mesh, NAME_None, RF_Public | RF_Transactional);
		Mesh->AddAssetUserData(Data);
	}
	Data->Modify();
	Data->Diameter_mm = FMath::Clamp(Diameter_mm, 0.5f, 100.f);
	Data->Radius_cm = FMath::Max(50.f, Radius_cm);
	Data->GlowParameter = GlowParameter;
	Data->GlowMaterialSlot = FMath::Max(0, GlowMaterialSlot);
	Data->GlowCustomDataIndex = FMath::Clamp(GlowCustomDataIndex, -1, 15);
	Data->Axis = Axis;
	Data->NaturalFrequency_Hz = FMath::Clamp(NaturalFrequency_Hz, 0.f, 4000.f);
	Data->LockInWidth = FMath::Clamp(LockInWidth, 0.02f, 0.5f);
	Data->Harmonics = FMath::Clamp(Harmonics, 1, 8);
	Data->DiameterJitter = FMath::Clamp(DiameterJitter, 0.f, 0.3f);

	Mesh->MarkPackageDirty();
	return true;
}

bool UWindFieldEditorLibrary::ClearMeshReactorData(UStaticMesh* Mesh)
{
	if (!Mesh || !Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()))
	{
		return false;
	}
	Mesh->Modify();
	Mesh->RemoveUserDataOfClass(UWindReactorUserData::StaticClass());
	Mesh->MarkPackageDirty();
	return true;
}

bool UWindFieldEditorLibrary::SetMeshObstacleData(UStaticMesh* Mesh, float Porosity)
{
	if (!Mesh)
	{
		return false;
	}
	Mesh->Modify();
	UWindObstacleUserData* Data = Cast<UWindObstacleUserData>(Mesh->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
	if (!Data)
	{
		Data = NewObject<UWindObstacleUserData>(Mesh, NAME_None, RF_Public | RF_Transactional);
		Mesh->AddAssetUserData(Data);
	}
	Data->Modify();
	Data->Porosity = FMath::Clamp(Porosity, 0.f, 1.f);
	Mesh->MarkPackageDirty();
	return true;
}

bool UWindFieldEditorLibrary::SetComponentObstacleData(UPrimitiveComponent* Component, float Porosity)
{
	if (!Component)
	{
		return false;
	}
	Component->Modify();
	UWindObstacleUserData* Data = Cast<UWindObstacleUserData>(Component->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()));
	if (!Data)
	{
		Data = NewObject<UWindObstacleUserData>(Component, NAME_None, RF_Transactional);
		Component->AddAssetUserData(Data);
	}
	Data->Modify();
	Data->Porosity = FMath::Clamp(Porosity, 0.f, 1.f);
	Component->MarkPackageDirty();
	return true;
}

bool UWindFieldEditorLibrary::ClearMeshObstacleData(UStaticMesh* Mesh)
{
	if (!Mesh || !Mesh->GetAssetUserDataOfClass(UWindObstacleUserData::StaticClass()))
	{
		return false;
	}
	Mesh->Modify();
	Mesh->RemoveUserDataOfClass(UWindObstacleUserData::StaticClass());
	Mesh->MarkPackageDirty();
	return true;
}

namespace WindFieldEditorPrivate
{
	/** Thickness and length of an element from its three full sizes (cm). */
	void Consider(FVector Size, float& BestThick, float& BestLength)
	{
		float Dims[3] = { (float)Size.X, (float)Size.Y, (float)Size.Z };
		Algo::Sort(Dims);
		// Thickness of a rod is its smaller cross dimension; length is the largest.
		if (Dims[0] > KINDA_SMALL_NUMBER && Dims[2] / Dims[0] > BestLength / FMath::Max(BestThick, KINDA_SMALL_NUMBER))
		{
			BestThick = Dims[0];
			BestLength = Dims[2];
		}
	}
}

FWindReactorCandidate UWindFieldEditorLibrary::MeasureMesh(UStaticMesh* Mesh)
{
	FWindReactorCandidate Result;
	Result.Mesh = Mesh;
	if (!Mesh)
	{
		return Result;
	}
	Result.bAlreadyMarked = Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()) != nullptr;

	float Thick = 0.f, Length = 0.f;
	if (const UBodySetup* Body = Mesh->GetBodySetup())
	{
		const FKAggregateGeom& Geom = Body->AggGeom;
		for (const FKSphylElem& Capsule : Geom.SphylElems)
		{
			WindFieldEditorPrivate::Consider(FVector(2.f * Capsule.Radius, 2.f * Capsule.Radius, Capsule.Length + 2.f * Capsule.Radius), Thick, Length);
		}
		for (const FKBoxElem& Box : Geom.BoxElems)
		{
			WindFieldEditorPrivate::Consider(FVector(Box.X, Box.Y, Box.Z), Thick, Length);
		}
		for (const FKConvexElem& Convex : Geom.ConvexElems)
		{
			WindFieldEditorPrivate::Consider(Convex.ElemBox.GetSize(), Thick, Length);
		}
		Result.bFromCollision = Length > 0.f;
	}
	if (!Result.bFromCollision)
	{
		WindFieldEditorPrivate::Consider(Mesh->GetBoundingBox().GetSize(), Thick, Length);
	}
	Result.Diameter_mm = Thick * 10.f;
	Result.Length_cm = Length;
	return Result;
}

TArray<FWindReactorCandidate> UWindFieldEditorLibrary::FindReactorCandidates(const FString& Path, float MaxDiameter_mm, float MinAspect,
	bool bIncludeMarked)
{
	FString CleanPath = Path.TrimStartAndEnd();
	while (CleanPath.EndsWith(TEXT("/")) && CleanPath.Len() > 1)
	{
		CleanPath.LeftChopInline(1);
	}
	if (!CleanPath.StartsWith(TEXT("/")))
	{
		CleanPath = TEXT("/") + CleanPath;
	}
	if (CleanPath == TEXT("/"))
	{
		CleanPath = TEXT("/Game");
	}

	TArray<FWindReactorCandidate> Found;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FARFilter Filter;
	Filter.PackagePaths.Add(FName(*CleanPath));
	Filter.bRecursivePaths = true;
	Filter.ClassPaths.Add(UStaticMesh::StaticClass()->GetClassPathName());
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);

	for (const FAssetData& Asset : Assets)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Asset.GetAsset());
		const FWindReactorCandidate Candidate = MeasureMesh(Mesh);
		if (!Mesh || (Candidate.bAlreadyMarked && !bIncludeMarked) || Candidate.Diameter_mm <= 0.f)
		{
			continue;
		}
		const float Aspect = Candidate.Length_cm / (Candidate.Diameter_mm / 10.f);
		if (Candidate.bAlreadyMarked || (Candidate.Diameter_mm <= MaxDiameter_mm && Aspect >= MinAspect))
		{
			Found.Add(Candidate);
		}
	}
	Found.Sort([](const FWindReactorCandidate& A, const FWindReactorCandidate& B) { return A.Diameter_mm < B.Diameter_mm; });
	return Found;
}

TArray<FWindReactorCandidate> UWindFieldEditorLibrary::FindSceneReactorCandidates(float MaxDiameter_mm, float MinAspect,
	bool bIncludeMarked)
{
	TArray<FWindReactorCandidate> Found;
	UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!EditorWorld)
	{
		return Found;
	}

	TMap<UStaticMesh*, int32> MeshInstances;
	for (TActorIterator<AActor> It(EditorWorld); It; ++It)
	{
		const AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
		for (const UStaticMeshComponent* SMC : Meshes)
		{
			UStaticMesh* Mesh = SMC ? SMC->GetStaticMesh() : nullptr;
			if (!Mesh)
			{
				continue;
			}
			int32 Count = 1;
			if (const UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(SMC))
			{
				Count = FMath::Max(ISM->GetInstanceCount(), 0);
			}
			MeshInstances.FindOrAdd(Mesh) += Count;
		}
	}

	for (const TPair<UStaticMesh*, int32>& Pair : MeshInstances)
	{
		FWindReactorCandidate Candidate = MeasureMesh(Pair.Key);
		Candidate.SceneInstanceCount = Pair.Value;
		if (Candidate.bAlreadyMarked)
		{
			if (bIncludeMarked)
			{
				Found.Add(Candidate);
			}
			continue;
		}
		if (Candidate.Diameter_mm <= 0.f)
		{
			continue;
		}
		const float Aspect = Candidate.Length_cm / (Candidate.Diameter_mm / 10.f);
		if (Candidate.Diameter_mm <= MaxDiameter_mm && Aspect >= MinAspect)
		{
			Found.Add(Candidate);
		}
	}
	Found.Sort([](const FWindReactorCandidate& A, const FWindReactorCandidate& B) { return A.Diameter_mm < B.Diameter_mm; });
	return Found;
}

void UWindFieldEditorLibrary::OpenWindDesigner()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TEXT("WindDesigner")));
}

void UWindFieldEditorLibrary::OpenWindReactorSetup()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TEXT("WindReactorSetup")));
}

FString UWindFieldEditorLibrary::DescribeProfile(const FWindProfileRow& InRow)
{
	// Plain words for a sound designer: what this preset sounds like, from the numbers the plugin will use.

	const FWindProfileRow R = InRow.Resolved();
	const float Iu = R.TurbulenceIntensity;
	const float PerMinute = R.GustsPerMinuteActual();
	const bool bCapped = InRow.Mode == EWindProfileMode::Simple && PerMinute < InRow.GustsPerMinute * 0.9f;
	const float Strength = 3.f * Iu / 0.6f;
	const float StrengthLo = FMath::Max(1.8f * Iu / 0.6f, 0.15f), StrengthHi = FMath::Min(4.2f * Iu / 0.6f, 1.6f);
	const float Sigma = FMath::RadiansToDegrees(FMath::Atan(0.75f * Iu));
	const float U = FMath::Lerp(R.WindMin_ms, R.WindMax_ms, 0.6f);
	const float D = R.DisplacementHeight_m;
	const float Tower = UWindListenerComponent::HeightSpeedFactor(20.f, R.RoughnessLength_m, R.ReferenceHeight_m, D);
	const float High = UWindListenerComponent::HeightSpeedFactor(50.f, R.RoughnessLength_m, R.ReferenceHeight_m, D);
	const float Ground = UWindListenerComponent::HeightSpeedFactor(0.5f, R.RoughnessLength_m, R.ReferenceHeight_m, D);
	const TCHAR* Among = InRow.Mode != EWindProfileMode::Simple ? TEXT("trees or buildings")
		: (InRow.Terrain == EWindTerrain::Forest ? TEXT("trees") : (InRow.Terrain == EWindTerrain::City ? TEXT("tall buildings") : TEXT("houses")));
	auto RunDb = [&](float Sign)
	{
		// Running faster than the wind turns the airflow around: what matters is its size.
		const float Air = FMath::Max(FMath::Abs(U + Sign * 5.f * R.MovementAirflow), 0.5f);
		return 20.f * R.LoudnessExponent * FMath::LogX(10.f, Air / FMath::Max(U, 0.1f));
	};

	TArray<FString> Lines;
	Lines.Add(R.TurbulenceIntensity > 0.f
		? FString::Printf(TEXT("- About %.1f big gusts a minute, irregular: sometimes two in a row, sometimes a long lull.%s"), PerMinute,
			bCapped ? *FString::Printf(TEXT(" (You asked for %.1f: in this wind a gust needs time to cross the level, so this is the most it can do. Raise the wind speed or the gust wave speed for more.)"), InRow.GustsPerMinute) : TEXT(""))
		: FString::Printf(TEXT("- A big gust every %.0f-%.0f s, evenly spaced."), R.IntervalMin_s, R.IntervalMax_s));
	const float FrontLength_m = R.GustDuration_s > 0.f
		? FMath::Max(U * R.SpeedScale * R.GustDuration_s, (R.LeadWidth_cm + R.TailWidth_cm) / 100.f)
		: (R.LeadWidth_cm + R.TailWidth_cm) / 100.f;
	const float FrontWidth_m = R.FrontWidthFactor * FrontLength_m;

	Lines.Add(FString::Printf(TEXT("- A gust lasts about %.1f s. Strength %.1f on average (from %.1f to %.1f), %s."), R.GustDuration_s, Strength,
		StrengthLo, StrengthHi, Iu < 0.12f ? TEXT("smooth like over the sea") : (Iu < 0.25f ? TEXT("like over an open field") : TEXT("ragged like among trees or houses"))));
	Lines.Add(R.FrontWidthFactor > 0.f
		? FString::Printf(TEXT("- A gust is about %.0f m wide: one side of the level can stay calm while the other gets it."), FrontWidth_m)
		: FString(TEXT("- Gust fronts cover the whole width of the level at once.")));
	Lines.Add(FString::Printf(TEXT("- Gusts come from within about %.0f degrees of the main wind."), Sigma * 2.f));
	Lines.Add(FString::Printf(TEXT("- Wind speed: %.0f m/s when the game says calm, %.0f m/s at the strongest."), R.WindMin_ms, R.WindMax_ms));
	Lines.Add(FString::Printf(TEXT("- Behind a wall the flow drops to %.0f %%; a singing wire behind a wall is heard at %.0f %%."), R.LeeSpeedFactor * 100.f, R.HiddenEdgeGain * 100.f));
	Lines.Add(D > 0.f
		? FString::Printf(TEXT("- Among %s the wind near the ground is sheltered; it grows toward their tops (~%.0f m) and more above them: on a 20 m roof %.1fx your ears, 50 m up %.1fx."),
			Among, D / 0.7f, Tower, High)
		: FString::Printf(TEXT("- On a 20 m tower the wind is %.1fx stronger than at your ears; lying on the ground %.1fx.%s"), Tower, Ground,
			Tower >= 2.99f ? TEXT(" (The plugin caps it at 3x.)") : TEXT("")));
	Lines.Add(FString::Printf(TEXT("- Shelter reaches about %.0f m behind a 3 m wall, %.0f m behind a 1 m fence; a slatted fence shelters a shorter stretch."),
		3.f * R.LeeLengthFactor, R.LeeLengthFactor));
	Lines.Add((R.TerrainSampleRadius_m > 0.f && R.TerrainSpeedUp > 0.f)
		? FString(TEXT("- On a hilltop the wind is up to 1.8x stronger, in a hollow down to half (lee slopes behind a ridge are sheltered too)."))
		: FString(TEXT("- Terrain relief (hilltops and hollows) is off.")));
	if (R.RoomOpeningGain > 0.01f)
	{
		const FString SlitPart = R.SlitMaxWidth_m > 0.002f
			? FString::Printf(TEXT("; narrow gaps under %.0f cm whistle"), R.SlitMaxWidth_m * 100.f)
			: TEXT("");
		Lines.Add(FString::Printf(TEXT("- Indoors: a window facing the wind lets it back in and makes the room thump or hum (a downwind window barely does)%s."), *SlitPart));
	}
	else
	{
		Lines.Add(TEXT("- Indoors: rooms stay uniformly quiet (openings and room thump are off)."));
	}
	// Below -18 dB the number means nothing to the ear: the player runs about as fast as the wind.
	const FString WithWind = RunDb(-1.f) < -18.f ? FString(TEXT("almost silent (you run about as fast as the wind)"))
		: FString::Printf(TEXT("%+.0f dB"), RunDb(-1.f));
	Lines.Add(R.LoudnessExponent > 0.f
		? FString::Printf(TEXT("- Running 5 m/s into the wind: %+.0f dB; with the wind: %s."), RunDb(1.f), *WithWind)
		: FString(TEXT("- Running and height do not change the loudness (Loudness follows the wind = Fixed).")));
	Lines.Add(FString::Printf(TEXT("- The ear facing the wind: %s."), R.WindSideBalance <= 0.01f ? TEXT("same as the other")
		: (R.WindSideBalance < 0.4f ? TEXT("a little louder") : TEXT("clearly louder"))));
	Lines.Add(FString::Printf(TEXT("- A gust crosses the level at %.0f m/s."), U * R.SpeedScale));
	if (InRow.Mode == EWindProfileMode::Advanced)
	{
		Lines.Insert(TEXT("Advanced mode: the knobs are ignored, the numbers come from the advanced fields."), 0);
	}
	return FString::Join(Lines, TEXT("\n"));
}

FString UWindFieldEditorLibrary::DescribeProfileRow(UDataTable* Table, FName Row)
{
	const FWindProfileRow* Found = Table ? Table->FindRow<FWindProfileRow>(Row, TEXT("DescribeProfileRow"), false) : nullptr;
	return Found ? DescribeProfile(*Found) : FString::Printf(TEXT("No row '%s'"), *Row.ToString());
}

FString UWindFieldEditorLibrary::SetupWindInCurrentLevel(bool bUseSampleBed)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		return TEXT("No active editor world.");
	}

	FScopedTransaction Transaction(NSLOCTEXT("WindFieldEditor", "SetupWindLevel", "Setup Wind in Current Level"));
	TArray<FString> Notes;

	bool bHasWindSource = false;
	bool bHasWindListener = false;
	bool bHasGround = false;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!Actor)
		{
			continue;
		}
		if (Actor->IsA<AWindDirectionalSource>())
		{
			bHasWindSource = true;
		}
		if (Actor->FindComponentByClass<UWindListenerComponent>())
		{
			bHasWindListener = true;
		}
		if (Actor->ActorHasTag(TEXT("WindGround")) || Actor->GetClass()->GetName().Contains(TEXT("Landscape")))
		{
			bHasGround = true;
		}
	}

	if (!bHasWindSource)
	{
		FActorSpawnParameters SP;
		SP.Name = MakeUniqueObjectName(World->PersistentLevel, AWindDirectionalSource::StaticClass(), TEXT("WindDirection"));
		if (AWindDirectionalSource* Src = World->SpawnActor<AWindDirectionalSource>(FVector(0.f, 0.f, 300.f), FRotator(0.f, 90.f, 0.f), SP))
		{
			Src->SetActorLabel(TEXT("WindDirection"));
			Notes.Add(TEXT("Spawned WindDirection (AWindDirectionalSource, Yaw=90)"));
		}
	}
	else
	{
		Notes.Add(TEXT("WindDirectionalSource already present"));
	}

	if (!bHasWindListener)
	{
		FActorSpawnParameters SP;
		SP.Name = MakeUniqueObjectName(World->PersistentLevel, AAmbientSound::StaticClass(), TEXT("Amb_Wind"));
		if (AAmbientSound* Amb = World->SpawnActor<AAmbientSound>(FVector(0.f, 0.f, 250.f), FRotator::ZeroRotator, SP))
		{
			Amb->SetActorLabel(TEXT("Amb_Wind"));
			bool bAssignedSample = false;
			if (bUseSampleBed)
			{
				if (USoundBase* SampleBed = LoadObject<USoundBase>(nullptr, TEXT("/WindField/MetaSounds/MS_WindBed_Sample.MS_WindBed_Sample")))
				{
					if (UAudioComponent* AC = Amb->GetAudioComponent())
					{
						AC->SetSound(SampleBed);
						bAssignedSample = true;
					}
				}
			}
			UWindListenerComponent* Listener = NewObject<UWindListenerComponent>(Amb, TEXT("WindListener"));
			if (Listener)
			{
				Amb->AddInstanceComponent(Listener);
				Listener->RegisterComponent();
			}
			Notes.Add(bAssignedSample
				? TEXT("Spawned Amb_Wind with WindListenerComponent + MS_WindBed_Sample")
				: TEXT("Spawned Amb_Wind with WindListenerComponent (assign your wind MetaSound)"));
		}
	}
	else
	{
		Notes.Add(TEXT("WindListenerComponent already present"));
	}

	if (!bHasGround)
	{
		Notes.Add(TEXT("Note: no Landscape or 'WindGround'-tagged floor found (tag your ground mesh 'WindGround' for rooftop height profile and terrain relief)"));
	}

	// Auto-fill empty Project Settings -> Plugins -> Wind Field slots with portable plugin defaults so 3D fronts & MPC work in 1 click.
	if (UWindFieldSettings* Settings = GetMutableDefault<UWindFieldSettings>())
	{
		bool bFilledAny = false;
		static const TCHAR* DefaultFrontSound = TEXT("/WindField/MetaSounds/MS_Amb_GustFront.MS_Amb_GustFront");
		static const TCHAR* DefaultFrontAtt = TEXT("/WindField/Audio/ATT_GustFront.ATT_GustFront");
		static const TCHAR* DefaultMpc = TEXT("/WindField/Materials/MPC_Wind.MPC_Wind");
		if (Settings->FrontSound.IsNull() && LoadObject<USoundBase>(nullptr, DefaultFrontSound))
		{
			Settings->Modify();
			Settings->FrontSound = TSoftObjectPtr<USoundBase>(FSoftObjectPath(DefaultFrontSound));
			bFilledAny = true;
		}
		if (Settings->FrontAttenuation.IsNull() && LoadObject<USoundAttenuation>(nullptr, DefaultFrontAtt))
		{
			Settings->Modify();
			Settings->FrontAttenuation = TSoftObjectPtr<USoundAttenuation>(FSoftObjectPath(DefaultFrontAtt));
			bFilledAny = true;
		}
		if (Settings->ParameterCollection.IsNull() && LoadObject<UMaterialParameterCollection>(nullptr, DefaultMpc))
		{
			Settings->Modify();
			Settings->ParameterCollection = TSoftObjectPtr<UMaterialParameterCollection>(FSoftObjectPath(DefaultMpc));
			bFilledAny = true;
		}
		if (bFilledAny)
		{
			Settings->SaveConfig();
			Settings->TryUpdateDefaultConfigFile();
			Notes.Add(TEXT("Auto-filled empty Wind Field Project Settings with portable plugin defaults (MS_Amb_GustFront, ATT_GustFront, MPC_Wind)"));
		}
	}

	const FString Summary = FString::Join(Notes, TEXT("; "));
	UE_LOG(LogWindField, Display, TEXT("SetupWindInCurrentLevel: %s"), *Summary);
	return Summary;
}
