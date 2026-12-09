#pragma once

#include "CoreMinimal.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"
#include "WindFieldEditorLibrary.h"
#include "WindReactorUserData.h"

class ITableRow;
class STableViewBase;

/**
 * Wind Reactor Setup (Tools -> Wind Reactor Setup): find thin meshes (cables, wires, rods, fences) in either
 * the open level or the whole project and batch-configure singing pitch, resonance lock-in, instance jitter and glow.
 */
class SWindReactorSetup : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWindReactorSetup) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	struct FCandidateRow
	{
		FWindReactorCandidate Candidate;
		TWeakObjectPtr<UStaticMesh> Mesh;
		FString Name;
		FString Path;
		bool bChecked = false;
	};

private:
	enum class EScanScope : uint8
	{
		Scene,
		Project
	};

	void Scan();
	void RebuildVisibleRows();
	void LoadFromRow(const FCandidateRow& Row);
	void RefreshRowStatus(FCandidateRow& Row) const;
	int32 CountChecked() const;

	TSharedRef<ITableRow> GenerateRow(TSharedPtr<FCandidateRow> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnRowSelectionChanged(TSharedPtr<FCandidateRow> Item, ESelectInfo::Type SelectInfo);
	void OnRowDoubleClicked(TSharedPtr<FCandidateRow> Item);

	void ApplyPreset(float InDiameter_mm, float InRadius_cm, EWindReactorAxis InAxis,
		float InNatFreq_Hz, float InLockInWidth, int32 InHarmonics, float InJitter, bool bInUseMeasuredDiameter,
		const FString& PresetLabel);
	FReply OnApplyChecked();
	FReply OnClearChecked();
	FReply OnSaveDirty();
	void SetCheckedForAll(int32 Mode); // 0 = none, 1 = all, 2 = unmarked, 3 = marked

	FText GetHearingSummary() const;
	FText GetStatus() const { return Status; }

	// Scan controls
	EScanScope Scope = EScanScope::Scene;
	FString ProjectPath = TEXT("/Game");
	float FilterMaxDiameter_mm = 40.f;
	float FilterMinAspect = 10.f;
	bool bIncludeMarked = true;
	FString SearchFilter;

	// Candidates list
	TArray<TSharedPtr<FCandidateRow>> AllRows;
	TArray<TSharedPtr<FCandidateRow>> VisibleRows;
	TSharedPtr<SListView<TSharedPtr<FCandidateRow>>> ListView;
	TSet<TWeakObjectPtr<UStaticMesh>> ModifiedMeshes;

	// Batch settings form (never mutates assets until Apply)
	bool bSyncingUI = false;
	bool bUseMeasuredDiameter = true;
	float Diameter_mm = 3.f;
	float Radius_cm = 900.f;
	EWindReactorAxis Axis = EWindReactorAxis::Auto;
	float NaturalFrequency_Hz = 0.f;
	float LockInWidth = 0.15f;
	int32 Harmonics = 4;
	float DiameterJitter = 0.f;
	FString GlowParameter = TEXT("Glow");
	int32 GlowMaterialSlot = 0;
	int32 GlowCustomDataIndex = 0;

	TArray<TSharedPtr<EWindReactorAxis>> AxisOptions;
	TSharedPtr<SComboBox<TSharedPtr<EWindReactorAxis>>> AxisCombo;
	FText Status;
};
