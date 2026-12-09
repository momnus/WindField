#pragma once

#include "CoreMinimal.h"
#include "EditorValidatorBase.h"
#include "WindFieldValidators.generated.h"

/** Static Mesh with Wind Reactor User Data: diameter in range, simple collision present. */
UCLASS()
class UWindFieldValidator_ReactorMesh : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) override;
};

/** Data Table of FWindProfileRow: every row physically and logically sane. */
UCLASS()
class UWindFieldValidator_Profile : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) override;
};

/** Assets referenced by the Wind Field settings: FrontSound implements Wind, MPC has the three vectors. */
UCLASS()
class UWindFieldValidator_SettingsAssets : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) override;
};
