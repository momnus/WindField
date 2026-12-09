#include "WindFieldValidators.h"

#include "Engine/DataTable.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/DataValidation.h"
#include "PhysicsEngine/BodySetup.h"
#include "Sound/SoundBase.h"
#include "WindFieldInterface.h"
#include "WindFieldSettings.h"
#include "WindFieldTypes.h"
#include "WindReactorUserData.h"

#define LOCTEXT_NAMESPACE "WindFieldValidators"

// ============================================================================ reactor mesh

bool UWindFieldValidator_ReactorMesh::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	const UStaticMesh* Mesh = Cast<UStaticMesh>(InAsset);
	return Mesh && const_cast<UStaticMesh*>(Mesh)->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()) != nullptr;
}

EDataValidationResult UWindFieldValidator_ReactorMesh::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	UStaticMesh* Mesh = CastChecked<UStaticMesh>(InAsset);
	const UWindReactorUserData* Data = Cast<UWindReactorUserData>(Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()));
	bool bFailed = false;

	if (Data->Diameter_mm < 0.5f || Data->Diameter_mm > 100.f)
	{
		AssetFails(Mesh, FText::Format(LOCTEXT("Diameter", "Wind reactor diameter {0} mm is outside 0.5-100 mm: Strouhal pitch would be inaudible or absurd."),
			FText::AsNumber(Data->Diameter_mm)));
		bFailed = true;
	}

	const UBodySetup* Body = Mesh->GetBodySetup();
	const bool bHasSimple = Body && Body->AggGeom.GetElementCount() > 0;
	const bool bComplexAsSimple = Body && Body->GetCollisionTraceFlag() == CTF_UseComplexAsSimple;
	if (!bHasSimple && !bComplexAsSimple)
	{
		AssetWarning(Mesh, LOCTEXT("NoCollision", "Wind reactor mesh has no simple collision: the listener measures distance to the pivot instead of the cables."));
	}

	if (!Data->GlowParameter.IsNone() && Data->GlowMaterialSlot >= Mesh->GetStaticMaterials().Num())
	{
		AssetWarning(Mesh, FText::Format(LOCTEXT("GlowSlot", "Wind reactor glow slot {0} does not exist on this mesh ({1} slots): no visual reaction."),
			FText::AsNumber(Data->GlowMaterialSlot), FText::AsNumber(Mesh->GetStaticMaterials().Num())));
	}

	if (!bFailed)
	{
		AssetPasses(Mesh);
	}
	return bFailed ? EDataValidationResult::Invalid : EDataValidationResult::Valid;
}

// ============================================================================ profile table

bool UWindFieldValidator_Profile::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	const UDataTable* Table = Cast<UDataTable>(InAsset);
	return Table && Table->GetRowStruct() == FWindProfileRow::StaticStruct();
}

EDataValidationResult UWindFieldValidator_Profile::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	UDataTable* Table = CastChecked<UDataTable>(InAsset);
	bool bFailed = false;

	auto Fail = [&](FName Row, const FText& Why)
	{
		AssetFails(Table, FText::Format(LOCTEXT("RowFail", "Row '{0}': {1}"), FText::FromName(Row), Why));
		bFailed = true;
	};

	for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
	{
		const FWindProfileRow& RawRow = *reinterpret_cast<const FWindProfileRow*>(Pair.Value);
		const FWindProfileRow R = RawRow.Resolved();
		const FName Row = Pair.Key;

		if (R.RayCount < 4 || R.RayCount % 4 != 0)
		{
			Fail(Row, LOCTEXT("Rays", "RayCount must be a multiple of 4 (>= 4): the passage test pairs opposite rays."));
		}
		if (R.NearDist_cm >= R.RayLength_cm)
		{
			Fail(Row, LOCTEXT("Near", "NearDist_cm must be below RayLength_cm."));
		}
		if (R.WindMin_ms > R.WindMax_ms)
		{
			Fail(Row, LOCTEXT("Wind", "WindMin_ms is above WindMax_ms."));
		}
		if (R.IntervalMin_s > R.IntervalMax_s)
		{
			Fail(Row, LOCTEXT("Interval", "IntervalMin_s is above IntervalMax_s."));
		}
		if (R.TurbulenceIntensity > 0.f && R.IntervalMin_s <= 0.f)
		{
			Fail(Row, LOCTEXT("PoissonMin", "Physical gusts (TurbulenceIntensity > 0) need IntervalMin_s above 0."));
		}
		if (R.LeeSpeedFactor < 0.f || R.LeeSpeedFactor > 1.f)
		{
			Fail(Row, LOCTEXT("Lee", "LeeSpeedFactor must be within 0..1."));
		}
		if (R.LeadWidth_cm <= 0.f || R.TailWidth_cm <= 0.f || R.FadeDist_cm <= 0.f)
		{
			Fail(Row, LOCTEXT("Widths", "LeadWidth_cm, TailWidth_cm and FadeDist_cm must be above 0."));
		}
		if (R.FadeDist_cm > R.Span_cm)
		{
			Fail(Row, LOCTEXT("Fade", "FadeDist_cm is longer than Span_cm (half the path): the front never reaches full strength."));
		}
		if (R.ProbeInterval_s <= 0.f || R.FrontInterval_s <= 0.f)
		{
			Fail(Row, LOCTEXT("Rates", "ProbeInterval_s and FrontInterval_s must be above 0."));
		}
		if (R.FrontWidthFactor < 0.f)
		{
			Fail(Row, LOCTEXT("FrontWidthFactor", "FrontWidthFactor must be >= 0 (0 = infinite plane)."));
		}
		if (R.TerrainSampleRadius_m < 0.f || R.TerrainSpeedUp < 0.f)
		{
			Fail(Row, LOCTEXT("TerrainRelief", "TerrainSampleRadius_m and TerrainSpeedUp must be >= 0."));
		}
		if (R.RoomSkyThreshold < 0.f || R.RoomSkyThreshold > 1.f
			|| R.RoomOpenThreshold < 0.f || R.RoomOpenThreshold > 1.f
			|| R.OpeningRayThreshold < 0.f || R.OpeningRayThreshold > 1.f
			|| R.DownwindOpeningShare < 0.f || R.DownwindOpeningShare > 1.f)
		{
			Fail(Row, LOCTEXT("RoomThresholds", "RoomSkyThreshold, RoomOpenThreshold, OpeningRayThreshold and DownwindOpeningShare must be within 0..1."));
		}
		if (R.SlitMaxWidth_m < 0.f || R.RoomOpeningGain < 0.f)
		{
			Fail(Row, LOCTEXT("RoomGains", "SlitMaxWidth_m and RoomOpeningGain must be >= 0."));
		}
	}

	if (!bFailed)
	{
		AssetPasses(Table);
	}
	return bFailed ? EDataValidationResult::Invalid : EDataValidationResult::Valid;
}

// ============================================================================ settings assets

bool UWindFieldValidator_SettingsAssets::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	const UWindFieldSettings* Settings = GetDefault<UWindFieldSettings>();
	const FSoftObjectPath Path(InAsset);
	return (InAsset && InAsset->IsA<USoundBase>() && Path == Settings->FrontSound.ToSoftObjectPath())
		|| (InAsset && InAsset->IsA<UMaterialParameterCollection>() && Path == Settings->ParameterCollection.ToSoftObjectPath());
}

EDataValidationResult UWindFieldValidator_SettingsAssets::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	bool bFailed = false;

	if (const USoundBase* Sound = Cast<USoundBase>(InAsset))
	{
		if (!WindFieldInterface::IsImplementedBy(Sound))
		{
			AssetFails(Sound, LOCTEXT("FrontInterface", "This sound is the Wind Field FrontSound but does not implement the Wind interface: Wind.FrontStrength never reaches it (MetaSound -> Interfaces -> Wind)."));
			bFailed = true;
		}
	}
	else if (const UMaterialParameterCollection* MPC = Cast<UMaterialParameterCollection>(InAsset))
	{
		for (const TCHAR* Name : { TEXT("WindDirSpeed"), TEXT("WindFront"), TEXT("WindFrontShape"), TEXT("WindFrontLateral") })
		{
			if (!MPC->GetVectorParameterByName(FName(Name)))
			{
				AssetFails(MPC, FText::Format(LOCTEXT("MPC", "This MPC is the Wind Field ParameterCollection but has no vector parameter {0}."), FText::FromString(Name)));
				bFailed = true;
			}
		}
		if (!MPC->GetScalarParameterByName(FName(TEXT("WindGustEnvelope"))))
		{
			AssetFails(MPC, LOCTEXT("MPCEnv", "This MPC is the Wind Field ParameterCollection but has no scalar parameter WindGustEnvelope."));
			bFailed = true;
		}
	}

	if (!bFailed)
	{
		AssetPasses(InAsset);
	}
	return bFailed ? EDataValidationResult::Invalid : EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE
