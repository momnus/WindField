#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Input/SComboBox.h"
#include "WindFieldTypes.h"

class IStructureDetailsView;
class FStructOnScope;
class UDataTable;
struct FPropertyAndParent;
struct FPropertyChangedEvent;

/** Two minutes of wind gustiness drawn from a resolved profile: background turbulence + passing fronts. */
class SWindGustPreview : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SWindGustPreview) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs) {}
	void SetProfile(const FWindProfileRow& InResolved);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(560.f, 150.f); }

private:
	struct FFrontBar
	{
		float Start_s = 0.f;
		float Duration_s = 1.f;
		float Peak = 0.f;
	};

	FWindProfileRow Profile;
	TArray<float> CachedBackground;
	TArray<float> CachedEnvelope;
	TArray<FFrontBar> CachedFrontBars;
	mutable TArray<FVector2f> BgPoints;
	mutable TArray<FVector2f> EnvPoints;
};

/**
 * Wind Designer (Tools -> Wind Designer): the wind profile for sound designers. Pick a preset, turn a few plain knobs,
 * read in plain words what they do, see the next two minutes of gusts. Every change goes straight into the profile
 * table, so a running Play session hears it at once.
 */
class SWindDesigner : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWindDesigner) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	UDataTable* GetTable() const;
	void RefreshRows(FName Select);
	void LoadRow(FName Row);
	void WriteBack();
	void OnFinishedChanging(const FPropertyChangedEvent& Event);
	bool IsPropertyVisible(const FPropertyAndParent& PropertyAndParent) const;
	const FWindProfileRow* Edited() const;
	FText GetSummary() const;
	FText GetStatus() const;

	FReply OnDuplicate();
	FReply OnSave();
	FReply OnUseInGame();
	FReply OnHearNow();

	TSharedPtr<FStructOnScope> EditedRow;
	TSharedPtr<IStructureDetailsView> Details;
	TSharedPtr<SWindGustPreview> Preview;
	TSharedPtr<SComboBox<TSharedPtr<FName>>> RowCombo;
	TArray<TSharedPtr<FName>> RowNames;
	FName SelectedRow;
	bool bShowAdvanced = false;
	FText Status;
};
