#include "SWindReactorSetup.h"

#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "FileHelpers.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"
#include "WindReactorUserData.h"

#define LOCTEXT_NAMESPACE "WindReactorSetup"

namespace WindReactorSetupPrivate
{
	const FLinearColor Cyan(0.31f, 0.9f, 1.f, 1.f);
	const FLinearColor Green(0.42f, 0.9f, 0.46f, 1.f);
	const FLinearColor Dim(0.55f, 0.6f, 0.63f, 1.f);

	const FName ColCheck(TEXT("Check"));
	const FName ColMesh(TEXT("Mesh"));
	const FName ColStatus(TEXT("Status"));
	const FName ColScene(TEXT("Scene"));
	const FName ColDiam(TEXT("Diameter"));
	const FName ColResonance(TEXT("Resonance"));

	FText AxisLabel(EWindReactorAxis Axis)
	{
		switch (Axis)
		{
		case EWindReactorAxis::Auto: return LOCTEXT("AxisAuto", "Auto (longest side of bounds)");
		case EWindReactorAxis::X:    return LOCTEXT("AxisX", "X axis");
		case EWindReactorAxis::Y:    return LOCTEXT("AxisY", "Y axis");
		case EWindReactorAxis::Z:    return LOCTEXT("AxisZ", "Z axis (vertical)");
		case EWindReactorAxis::Omni: return LOCTEXT("AxisOmni", "Omni (sings in any wind)");
		default:                     return LOCTEXT("AxisUnknown", "Auto");
		}
	}

	FString DescribeResonance(const UWindReactorUserData* Data)
	{
		if (!Data)
		{
			return TEXT("-");
		}
		TArray<FString> Parts;
		if (Data->NaturalFrequency_Hz > 0.f)
		{
			Parts.Add(FString::Printf(TEXT("%.0f Hz x%d (+-%.0f%%)"), Data->NaturalFrequency_Hz, Data->Harmonics, Data->LockInWidth * 100.f));
		}
		if (Data->DiameterJitter > 0.f)
		{
			Parts.Add(FString::Printf(TEXT("jitter +-%.0f%%"), Data->DiameterJitter * 100.f));
		}
		return Parts.Num() > 0 ? FString::Join(Parts, TEXT(", ")) : TEXT("pure Strouhal");
	}
}

class SWindReactorCandidateRow : public SMultiColumnTableRow<TSharedPtr<SWindReactorSetup::FCandidateRow>>
{
public:
	SLATE_BEGIN_ARGS(SWindReactorCandidateRow) {}
		SLATE_ARGUMENT(TSharedPtr<SWindReactorSetup::FCandidateRow>, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
	{
		Item = InArgs._Item;
		SMultiColumnTableRow<TSharedPtr<SWindReactorSetup::FCandidateRow>>::Construct(
			FSuperRowType::FArguments(), OwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		using namespace WindReactorSetupPrivate;
		if (!Item.IsValid())
		{
			return SNullWidget::NullWidget;
		}
		if (ColumnName == ColCheck)
		{
			return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(2.f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]() { return Item->bChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { Item->bChecked = (State == ECheckBoxState::Checked); })
				];
		}
		if (ColumnName == ColMesh)
		{
			return SNew(STextBlock)
				.Margin(FMargin(4.f, 2.f))
				.Text(FText::FromString(Item->Name))
				.ToolTipText(FText::FromString(Item->Path));
		}
		if (ColumnName == ColStatus)
		{
			return SNew(STextBlock)
				.Margin(FMargin(4.f, 2.f))
				.ColorAndOpacity_Lambda([this]()
				{
					return FSlateColor(Item->Candidate.bAlreadyMarked ? Green : Dim);
				})
				.Text_Lambda([this]()
				{
					return Item->Candidate.bAlreadyMarked ? LOCTEXT("RowMarked", "Marked") : LOCTEXT("RowNew", "Candidate");
				});
		}
		if (ColumnName == ColScene)
		{
			const int32 C = Item->Candidate.SceneInstanceCount;
			return SNew(STextBlock)
				.Margin(FMargin(4.f, 2.f))
				.ColorAndOpacity(FSlateColor(C > 0 ? FLinearColor::White : Dim))
				.Text(C > 0 ? FText::AsNumber(C) : LOCTEXT("RowDash", "-"));
		}
		if (ColumnName == ColDiam)
		{
			return SNew(STextBlock)
				.Margin(FMargin(4.f, 2.f))
				.Text_Lambda([this]()
				{
					const UStaticMesh* M = Item->Mesh.Get();
					const UWindReactorUserData* Data = M
						? Cast<UWindReactorUserData>(const_cast<UStaticMesh*>(M)->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()))
						: nullptr;
					const float D = Data ? Data->Diameter_mm : Item->Candidate.Diameter_mm;
					return FText::FromString(FString::Printf(TEXT("%.1f mm%s"), D, Data ? TEXT("") : TEXT(" (est)")));
				});
		}
		if (ColumnName == ColResonance)
		{
			return SNew(STextBlock)
				.Margin(FMargin(4.f, 2.f))
				.ColorAndOpacity(FSlateColor(Dim))
				.Text_Lambda([this]()
				{
					const UStaticMesh* M = Item->Mesh.Get();
					const UWindReactorUserData* Data = M
						? Cast<UWindReactorUserData>(const_cast<UStaticMesh*>(M)->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()))
						: nullptr;
					return FText::FromString(DescribeResonance(Data));
				});
		}
		return SNullWidget::NullWidget;
	}

private:
	TSharedPtr<SWindReactorSetup::FCandidateRow> Item;
};

void SWindReactorSetup::Construct(const FArguments& InArgs)
{
	using namespace WindReactorSetupPrivate;

	for (EWindReactorAxis A : { EWindReactorAxis::Auto, EWindReactorAxis::X, EWindReactorAxis::Y, EWindReactorAxis::Z, EWindReactorAxis::Omni })
	{
		AxisOptions.Add(MakeShared<EWindReactorAxis>(A));
	}

	auto SectionHeader = [](const FText& Text)
	{
		return SNew(STextBlock)
			.Font(FAppStyle::GetFontStyle("BoldFont"))
			.ColorAndOpacity(FSlateColor(Cyan))
			.Text(Text);
	};
	auto FieldHint = [](const FText& Text)
	{
		return SNew(STextBlock)
			.AutoWrapText(true)
			.Font(FAppStyle::GetFontStyle("SmallFont"))
			.ColorAndOpacity(FSlateColor(Dim))
			.Text(Text);
	};
	auto LabeledRow = [](const FText& Label, TSharedRef<SWidget> Control)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.45f).VAlign(VAlign_Center).Padding(0.f, 2.f, 8.f, 2.f)
			[
				SNew(STextBlock).Text(Label)
			]
			+ SHorizontalBox::Slot().FillWidth(0.55f).VAlign(VAlign_Center).Padding(0.f, 2.f)
			[
				Control
			];
	};

	ChildSlot
	[
		SNew(SVerticalBox)
		// ---- Top toolbar: Scope + Filters + Scan ----
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 8.f, 8.f, 4.f)
		[
			SNew(SBorder).Padding(8.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
				[
					SNew(STextBlock).AutoWrapText(true)
					.Text(LOCTEXT("Intro", "Find thin meshes (cables, guy wires, antennas, rods, fence bars) in the open level or across the whole project and configure singing, resonance lock-in, instance jitter and glow in one pass. Marking lives on the Static Mesh asset, so every placed actor and ISM/HISM/Foliage/PCG instance reacts automatically."))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("ScopeLabel", "Search in:"))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(SCheckBox)
						.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
						.IsChecked_Lambda([this]() { return Scope == EScanScope::Scene ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState S) { if (S == ECheckBoxState::Checked) { Scope = EScanScope::Scene; Scan(); } })
						[
							SNew(STextBlock).Margin(FMargin(8.f, 3.f)).Text(LOCTEXT("ScopeScene", "Current Scene"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SCheckBox)
						.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
						.IsChecked_Lambda([this]() { return Scope == EScanScope::Project ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState S) { if (S == ECheckBoxState::Checked) { Scope = EScanScope::Project; Scan(); } })
						[
							SNew(STextBlock).Margin(FMargin(8.f, 3.f)).Text(LOCTEXT("ScopeProject", "Whole Project"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("Folder", "Folder:"))
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SEditableTextBox)
						.IsEnabled_Lambda([this]() { return Scope == EScanScope::Project; })
						.Text_Lambda([this]() { return FText::FromString(ProjectPath); })
						.OnTextCommitted_Lambda([this](const FText& T, ETextCommit::Type)
						{
							FString Normalized = T.ToString().TrimStartAndEnd();
							while (Normalized.EndsWith(TEXT("/")) && Normalized.Len() > 1) { Normalized.LeftChopInline(1); }
							if (!Normalized.StartsWith(TEXT("/"))) { Normalized = TEXT("/") + Normalized; }
							ProjectPath = (Normalized == TEXT("/")) ? TEXT("/Game") : Normalized;
						})
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("MaxDiam", "Max thickness (mm):"))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SBox).WidthOverride(68.f)
						[
							SNew(SSpinBox<float>).MinValue(1.f).MaxValue(100.f).Delta(1.f)
							.Value_Lambda([this]() { return FilterMaxDiameter_mm; })
							.OnValueChanged_Lambda([this](float V) { FilterMaxDiameter_mm = V; })
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("MinAspect", "Min length/width:"))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SBox).WidthOverride(58.f)
						[
							SNew(SSpinBox<float>).MinValue(1.f).MaxValue(100.f).Delta(1.f)
							.Value_Lambda([this]() { return FilterMinAspect; })
							.OnValueChanged_Lambda([this](float V) { FilterMinAspect = V; })
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([this]() { return bIncludeMarked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState S) { bIncludeMarked = (S == ECheckBoxState::Checked); Scan(); })
						[
							SNew(STextBlock).Text(LOCTEXT("IncludeMarked", "Show marked"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SButton).Text(LOCTEXT("ScanBtn", "Scan")).OnClicked_Lambda([this]() { Scan(); return FReply::Handled(); })
					]
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(10.f, 0.f, 10.f, 4.f)
		[
			SNew(STextBlock).ColorAndOpacity(FSlateColor(Dim)).Text_Lambda([this]() { return GetStatus(); })
		]
		// ---- Main split: Left = Candidates list, Right = Batch settings + guide ----
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(8.f, 0.f, 8.f, 8.f)
		[
			SNew(SSplitter)
			+ SSplitter::Slot().Value(0.52f)
			[
				SNew(SBorder).Padding(6.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
						[
							SNew(SButton).Text(LOCTEXT("SelAll", "All")).OnClicked_Lambda([this]() { SetCheckedForAll(1); return FReply::Handled(); })
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
						[
							SNew(SButton).Text(LOCTEXT("SelNone", "None")).OnClicked_Lambda([this]() { SetCheckedForAll(0); return FReply::Handled(); })
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
						[
							SNew(SButton).Text(LOCTEXT("SelNew", "Unmarked")).OnClicked_Lambda([this]() { SetCheckedForAll(2); return FReply::Handled(); })
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
						[
							SNew(SButton).Text(LOCTEXT("SelMarked", "Marked")).OnClicked_Lambda([this]() { SetCheckedForAll(3); return FReply::Handled(); })
						]
						+ SHorizontalBox::Slot().FillWidth(1.f)
						[
							SNew(SSearchBox)
							.HintText(LOCTEXT("SearchHint", "Filter meshes by name..."))
							.OnTextChanged_Lambda([this](const FText& T) { SearchFilter = T.ToString().TrimStartAndEnd(); RebuildVisibleRows(); })
						]
					]
					+ SVerticalBox::Slot().FillHeight(1.f)
					[
						SAssignNew(ListView, SListView<TSharedPtr<FCandidateRow>>)
						.ListItemsSource(&VisibleRows)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SWindReactorSetup::GenerateRow)
						.OnSelectionChanged(this, &SWindReactorSetup::OnRowSelectionChanged)
						.OnMouseButtonDoubleClick(this, &SWindReactorSetup::OnRowDoubleClicked)
						.HeaderRow
						(
							SNew(SHeaderRow)
							+ SHeaderRow::Column(ColCheck).FixedWidth(28.f).DefaultLabel(LOCTEXT("ColCheck", ""))
							+ SHeaderRow::Column(ColMesh).FillWidth(0.34f).DefaultLabel(LOCTEXT("ColMesh", "Static Mesh (double-click to open)"))
							+ SHeaderRow::Column(ColStatus).FixedWidth(74.f).DefaultLabel(LOCTEXT("ColStatus", "Status"))
							+ SHeaderRow::Column(ColScene).FixedWidth(56.f).DefaultLabel(LOCTEXT("ColScene", "Scene"))
							+ SHeaderRow::Column(ColDiam).FixedWidth(86.f).DefaultLabel(LOCTEXT("ColDiam", "Diameter"))
							+ SHeaderRow::Column(ColResonance).FillWidth(0.30f).DefaultLabel(LOCTEXT("ColRes", "Resonance / Jitter"))
						)
					]
				]
			]
			+ SSplitter::Slot().Value(0.48f)
			[
				SNew(SBorder).Padding(8.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().FillHeight(1.f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							SNew(SVerticalBox)
							// Quick presets
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								SectionHeader(LOCTEXT("PresetsHdr", "Quick presets (fill the form below)"))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
								[
									SNew(SButton).Text(LOCTEXT("PresetPower", "Power line (howl)"))
									.ToolTipText(LOCTEXT("PresetPowerTip", "14 mm, 15 m range, f1=75 Hz x4 (+-15% lock-in)"))
									.OnClicked_Lambda([this]() { ApplyPreset(14.f, 1500.f, EWindReactorAxis::Auto, 75.f, 0.15f, 4, 0.f, false, TEXT("Power line")); return FReply::Handled(); })
								]
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
								[
									SNew(SButton).Text(LOCTEXT("PresetReeds", "Reed field (chord)"))
									.ToolTipText(LOCTEXT("PresetReedsTip", "Measured d (or 2 mm), 2.5 m range, +-15% instance jitter"))
									.OnClicked_Lambda([this]() { ApplyPreset(2.f, 250.f, EWindReactorAxis::Z, 0.f, 0.15f, 4, 0.15f, true, TEXT("Reed field")); return FReply::Handled(); })
								]
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
								[
									SNew(SButton).Text(LOCTEXT("PresetMast", "Mast / Antenna"))
									.ToolTipText(LOCTEXT("PresetMastTip", "Measured d, 9 m range, Omni axis, pure Strouhal"))
									.OnClicked_Lambda([this]() { ApplyPreset(3.f, 900.f, EWindReactorAxis::Omni, 0.f, 0.15f, 4, 0.f, true, TEXT("Mast / Antenna")); return FReply::Handled(); })
								]
								+ SHorizontalBox::Slot().AutoWidth()
								[
									SNew(SButton).Text(LOCTEXT("PresetFence", "Fence bars"))
									.ToolTipText(LOCTEXT("PresetFenceTip", "Measured d, 6 m range, Z axis (vertical bars)"))
									.OnClicked_Lambda([this]() { ApplyPreset(12.f, 600.f, EWindReactorAxis::Z, 0.f, 0.15f, 4, 0.f, true, TEXT("Fence bars")); return FReply::Handled(); })
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[ SNew(SSeparator) ]

							// 1. Pitch & geometry
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 2.f)
							[
								SectionHeader(LOCTEXT("SoundHdr", "1. Pitch & Audible Range"))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
							[
								SNew(SCheckBox)
								.IsChecked_Lambda([this]() { return bUseMeasuredDiameter ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
								.OnCheckStateChanged_Lambda([this](ECheckBoxState S) { if (!bSyncingUI) { bUseMeasuredDiameter = (S == ECheckBoxState::Checked); } })
								[
									SNew(STextBlock).Text(LOCTEXT("UseMeasured", "Use each mesh's measured diameter (best for mixed batches)"))
								]
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("DiamLbl", "Acoustic diameter (mm)"),
									SNew(SSpinBox<float>).MinValue(0.5f).MaxValue(100.f).Delta(0.5f)
									.IsEnabled_Lambda([this]() { return !bUseMeasuredDiameter; })
									.Value_Lambda([this]() { return Diameter_mm; })
									.OnValueChanged_Lambda([this](float V) { if (!bSyncingUI) { Diameter_mm = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								FieldHint(LOCTEXT("DiamHint", "Sets the Strouhal pitch f = 0.2 x wind_speed / diameter. Thinner = higher whistle (2 mm ~ 1.1 kHz, 14 mm ~ 160 Hz at 11 m/s)."))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("RadiusLbl", "Audible radius (cm)"),
									SNew(SSpinBox<float>).MinValue(50.f).MaxValue(5000.f).Delta(50.f)
									.Value_Lambda([this]() { return Radius_cm; })
									.OnValueChanged_Lambda([this](float V) { if (!bSyncingUI) { Radius_cm = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								FieldHint(LOCTEXT("RadiusHint", "How close to the mesh collision the listener starts hearing it (250 cm for small grass/rods, 900-1500 cm for masts and power lines)."))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("AxisLbl", "Long axis"),
									SAssignNew(AxisCombo, SComboBox<TSharedPtr<EWindReactorAxis>>)
									.OptionsSource(&AxisOptions)
									.OnGenerateWidget_Lambda([](TSharedPtr<EWindReactorAxis> Item) { return SNew(STextBlock).Text(Item.IsValid() ? AxisLabel(*Item) : FText::GetEmpty()); })
									.OnSelectionChanged_Lambda([this](TSharedPtr<EWindReactorAxis> Item, ESelectInfo::Type) { if (!bSyncingUI && Item.IsValid()) { Axis = *Item; } })
									[
										SNew(STextBlock).Text_Lambda([this]() { return AxisLabel(Axis); })
									])
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								FieldHint(LOCTEXT("AxisHint", "Only wind blowing across this axis makes it sing. Use Auto for cables/poles, Z for vertical fence bars inside a horizontal fence mesh, Omni for guyed masts."))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)[ SNew(SSeparator) ]

							// 2. Resonance & Chorus
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 2.f)
							[
								SectionHeader(LOCTEXT("ResHdr", "2. Resonance (Lock-In) & Instance Chorus"))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("NatFreqLbl", "Own musical note f1 (Hz)"),
									SNew(SSpinBox<float>).MinValue(0.f).MaxValue(4000.f).Delta(5.f)
									.Value_Lambda([this]() { return NaturalFrequency_Hz; })
									.OnValueChanged_Lambda([this](float V) { if (!bSyncingUI) { NaturalFrequency_Hz = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								FieldHint(LOCTEXT("NatFreqHint", "0 = no resonance (sings steadily at any wind speed). > 0 = swells loudly and holds its note when wind hits f1 or its harmonics (e.g. 75 Hz on a 14 mm power line)."))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("WidthLbl", "Lock-in band width"),
									SNew(SSpinBox<float>).MinValue(0.02f).MaxValue(0.5f).Delta(0.01f)
									.IsEnabled_Lambda([this]() { return NaturalFrequency_Hz > 0.f; })
									.Value_Lambda([this]() { return LockInWidth; })
									.OnValueChanged_Lambda([this](float V) { if (!bSyncingUI) { LockInWidth = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("HarmLbl", "Harmonics (1..8)"),
									SNew(SSpinBox<int32>).MinValue(1).MaxValue(8).Delta(1)
									.IsEnabled_Lambda([this]() { return NaturalFrequency_Hz > 0.f; })
									.Value_Lambda([this]() { return Harmonics; })
									.OnValueChanged_Lambda([this](int32 V) { if (!bSyncingUI) { Harmonics = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								FieldHint(LOCTEXT("LockInHint", "0.15 = +-15% speed window around each harmonic where the tone locks and swells; outside those bands it fades to a quiet -12 dB hum."))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("JitterLbl", "Instance thickness jitter"),
									SNew(SSpinBox<float>).MinValue(0.f).MaxValue(0.3f).Delta(0.01f)
									.Value_Lambda([this]() { return DiameterJitter; })
									.OnValueChanged_Lambda([this](float V) { if (!bSyncingUI) { DiameterJitter = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								FieldHint(LOCTEXT("JitterHint", "Spreads thickness across instances of the same mesh (0.15 = +-15%, deterministic per instance). Turns a uniform ISM/HISM/Foliage field into a 3-voice chord instead of unison."))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)[ SNew(SSeparator) ]

							// 3. Visual Glow
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 2.f)
							[
								SectionHeader(LOCTEXT("GlowHdr", "3. Visual Glow (optional)"))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("GlowParamLbl", "Material scalar parameter"),
									SNew(SEditableTextBox)
									.HintText(LOCTEXT("GlowParamHint", "None = no visual reaction"))
									.Text_Lambda([this]() { return FText::FromString(GlowParameter); })
									.OnTextCommitted_Lambda([this](const FText& T, ETextCommit::Type) { if (!bSyncingUI) { GlowParameter = T.ToString().TrimStartAndEnd(); } }))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("GlowSlotLbl", "Material slot"),
									SNew(SSpinBox<int32>).MinValue(0).MaxValue(15).Delta(1)
									.Value_Lambda([this]() { return GlowMaterialSlot; })
									.OnValueChanged_Lambda([this](int32 V) { if (!bSyncingUI) { GlowMaterialSlot = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								LabeledRow(LOCTEXT("GlowCustLbl", "ISM Custom Data slot (-1 = off)"),
									SNew(SSpinBox<int32>).MinValue(-1).MaxValue(15).Delta(1)
									.Value_Lambda([this]() { return GlowCustomDataIndex; })
									.OnValueChanged_Lambda([this](int32 V) { if (!bSyncingUI) { GlowCustomDataIndex = V; } }))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
							[
								FieldHint(LOCTEXT("GlowHint", "Plain meshes use a Dynamic Material Instance; ISM/HISM/Foliage write per-instance custom data so only the 3 singing instances light up."))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)[ SNew(SSeparator) ]

							// Live summary
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 2.f)
							[
								SectionHeader(LOCTEXT("HearHdr", "What you will hear (at Default wind 4-16 m/s)"))
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
							[
								SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]() { return GetHearingSummary(); })
							]
						]
					]
					// ---- Bottom action bar ----
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "FlatButton.Success")
							.OnClicked(this, &SWindReactorSetup::OnApplyChecked)
							[
								SNew(STextBlock).Margin(FMargin(8.f, 3.f)).Text_Lambda([this]()
								{
									return FText::Format(LOCTEXT("ApplyBtn", "Apply to Checked ({0})"), FText::AsNumber(CountChecked()));
								})
							]
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
						[
							SNew(SButton)
							.OnClicked(this, &SWindReactorSetup::OnClearChecked)
							[
								SNew(STextBlock).Margin(FMargin(6.f, 3.f)).Text_Lambda([this]()
								{
									return FText::Format(LOCTEXT("ClearBtn", "Clear Checked ({0})"), FText::AsNumber(CountChecked()));
								})
							]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Right)
						[
							SNew(SButton)
							.OnClicked(this, &SWindReactorSetup::OnSaveDirty)
							[
								SNew(STextBlock).Margin(FMargin(8.f, 3.f)).Text_Lambda([this]()
								{
									return ModifiedMeshes.Num() > 0
										? FText::Format(LOCTEXT("SaveDirtyBtn", "Save Modified ({0})"), FText::AsNumber(ModifiedMeshes.Num()))
										: LOCTEXT("SaveBtn", "Save Modified");
								})
							]
						]
					]
				]
			]
		]
	];

	Scan();
}

void SWindReactorSetup::Scan()
{
	TSet<TWeakObjectPtr<UStaticMesh>> PreviouslyChecked;
	for (const TSharedPtr<FCandidateRow>& R : AllRows)
	{
		if (R.IsValid() && R->bChecked && R->Mesh.IsValid())
		{
			PreviouslyChecked.Add(R->Mesh);
		}
	}

	const TArray<FWindReactorCandidate> Found = Scope == EScanScope::Scene
		? UWindFieldEditorLibrary::FindSceneReactorCandidates(FilterMaxDiameter_mm, FilterMinAspect, bIncludeMarked)
		: UWindFieldEditorLibrary::FindReactorCandidates(ProjectPath, FilterMaxDiameter_mm, FilterMinAspect, bIncludeMarked);

	AllRows.Reset(Found.Num());
	int32 MarkedCount = 0;
	for (const FWindReactorCandidate& Cand : Found)
	{
		if (!Cand.Mesh)
		{
			continue;
		}
		TSharedPtr<FCandidateRow> Row = MakeShared<FCandidateRow>();
		Row->Candidate = Cand;
		Row->Mesh = Cand.Mesh;
		Row->Name = Cand.Mesh->GetName();
		Row->Path = Cand.Mesh->GetPathName();
		Row->bChecked = PreviouslyChecked.Contains(Cand.Mesh);
		if (Cand.bAlreadyMarked)
		{
			++MarkedCount;
		}
		AllRows.Add(Row);
	}

	RebuildVisibleRows();
	Status = FText::Format(
		LOCTEXT("ScanDone", "Found {0} mesh(es) in {1} ({2} already marked, {3} new candidates). Click a row to inspect; check boxes for batch apply."),
		FText::AsNumber(AllRows.Num()),
		Scope == EScanScope::Scene ? LOCTEXT("InScene", "current scene") : FText::FromString(ProjectPath),
		FText::AsNumber(MarkedCount),
		FText::AsNumber(AllRows.Num() - MarkedCount));

	if (VisibleRows.Num() > 0 && ListView.IsValid())
	{
		ListView->SetSelection(VisibleRows[0]);
	}
}

void SWindReactorSetup::RebuildVisibleRows()
{
	VisibleRows.Reset();
	for (const TSharedPtr<FCandidateRow>& Row : AllRows)
	{
		if (!Row.IsValid())
		{
			continue;
		}
		if (SearchFilter.IsEmpty() || Row->Name.Contains(SearchFilter, ESearchCase::IgnoreCase) || Row->Path.Contains(SearchFilter, ESearchCase::IgnoreCase))
		{
			VisibleRows.Add(Row);
		}
	}
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SWindReactorSetup::GenerateRow(TSharedPtr<FCandidateRow> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SWindReactorCandidateRow, OwnerTable).Item(Item);
}

void SWindReactorSetup::LoadFromRow(const FCandidateRow& Row)
{
	bSyncingUI = true;
	UStaticMesh* Mesh = Row.Mesh.Get();
	const UWindReactorUserData* Data = Mesh
		? Cast<UWindReactorUserData>(Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()))
		: nullptr;
	if (Data)
	{
		Diameter_mm = Data->Diameter_mm;
		Radius_cm = Data->Radius_cm;
		Axis = Data->Axis;
		NaturalFrequency_Hz = Data->NaturalFrequency_Hz;
		LockInWidth = Data->LockInWidth;
		Harmonics = Data->Harmonics;
		DiameterJitter = Data->DiameterJitter;
		GlowParameter = Data->GlowParameter.IsNone() ? FString() : Data->GlowParameter.ToString();
		GlowMaterialSlot = Data->GlowMaterialSlot;
		GlowCustomDataIndex = Data->GlowCustomDataIndex;
	}
	else if (Row.Candidate.Diameter_mm > 0.f)
	{
		Diameter_mm = FMath::Clamp(Row.Candidate.Diameter_mm, 0.5f, 100.f);
	}
	if (AxisCombo.IsValid())
	{
		if (const TSharedPtr<EWindReactorAxis>* Match = AxisOptions.FindByPredicate([this](const TSharedPtr<EWindReactorAxis>& Opt) { return Opt.IsValid() && *Opt == Axis; }))
		{
			AxisCombo->SetSelectedItem(*Match);
		}
	}
	bSyncingUI = false;
}

void SWindReactorSetup::OnRowSelectionChanged(TSharedPtr<FCandidateRow> Item, ESelectInfo::Type SelectInfo)
{
	if (Item.IsValid())
	{
		LoadFromRow(*Item);
	}
}

void SWindReactorSetup::OnRowDoubleClicked(TSharedPtr<FCandidateRow> Item)
{
	if (Item.IsValid() && Item->Mesh.IsValid() && GEditor)
	{
		if (UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			AssetEditors->OpenEditorForAsset(Item->Mesh.Get());
		}
	}
}

void SWindReactorSetup::RefreshRowStatus(FCandidateRow& Row) const
{
	UStaticMesh* Mesh = Row.Mesh.Get();
	Row.Candidate.bAlreadyMarked = Mesh && Mesh->GetAssetUserDataOfClass(UWindReactorUserData::StaticClass()) != nullptr;
}

int32 SWindReactorSetup::CountChecked() const
{
	int32 Count = 0;
	for (const TSharedPtr<FCandidateRow>& R : AllRows)
	{
		if (R.IsValid() && R->bChecked)
		{
			++Count;
		}
	}
	return Count;
}

void SWindReactorSetup::SetCheckedForAll(int32 Mode)
{
	for (const TSharedPtr<FCandidateRow>& R : VisibleRows)
	{
		if (!R.IsValid())
		{
			continue;
		}
		if (Mode == 0) { R->bChecked = false; }
		else if (Mode == 1) { R->bChecked = true; }
		else if (Mode == 2) { R->bChecked = !R->Candidate.bAlreadyMarked; }
		else if (Mode == 3) { R->bChecked = R->Candidate.bAlreadyMarked; }
	}
}

void SWindReactorSetup::ApplyPreset(float InDiameter_mm, float InRadius_cm, EWindReactorAxis InAxis,
	float InNatFreq_Hz, float InLockInWidth, int32 InHarmonics, float InJitter, bool bInUseMeasuredDiameter,
	const FString& PresetLabel)
{
	bSyncingUI = true;
	bUseMeasuredDiameter = bInUseMeasuredDiameter;
	Diameter_mm = InDiameter_mm;
	Radius_cm = InRadius_cm;
	Axis = InAxis;
	NaturalFrequency_Hz = InNatFreq_Hz;
	LockInWidth = InLockInWidth;
	Harmonics = InHarmonics;
	DiameterJitter = InJitter;
	if (AxisCombo.IsValid())
	{
		if (const TSharedPtr<EWindReactorAxis>* Match = AxisOptions.FindByPredicate([this](const TSharedPtr<EWindReactorAxis>& Opt) { return Opt.IsValid() && *Opt == Axis; }))
		{
			AxisCombo->SetSelectedItem(*Match);
		}
	}
	bSyncingUI = false;
	Status = FText::Format(LOCTEXT("PresetLoaded", "Preset '{0}' loaded into form (not applied yet: press Apply to Checked)."),
		FText::FromString(PresetLabel));
}

FReply SWindReactorSetup::OnApplyChecked()
{
	const FName GlowName = (GlowParameter.IsEmpty() || GlowParameter.Equals(TEXT("None"), ESearchCase::IgnoreCase))
		? NAME_None
		: FName(*GlowParameter);

	int32 Applied = 0;
	for (const TSharedPtr<FCandidateRow>& R : AllRows)
	{
		if (!R.IsValid() || !R->bChecked || !R->Mesh.IsValid())
		{
			continue;
		}
		UStaticMesh* Mesh = R->Mesh.Get();
		const float D = (bUseMeasuredDiameter && R->Candidate.Diameter_mm > 0.f)
			? FMath::Clamp(R->Candidate.Diameter_mm, 0.5f, 100.f)
			: Diameter_mm;
		if (UWindFieldEditorLibrary::SetMeshReactorData(
			Mesh, D, Radius_cm, GlowName, GlowMaterialSlot, GlowCustomDataIndex, Axis,
			NaturalFrequency_Hz, LockInWidth, Harmonics, DiameterJitter))
		{
			RefreshRowStatus(*R);
			ModifiedMeshes.Add(Mesh);
			++Applied;
		}
	}
	if (Applied == 0)
	{
		Status = LOCTEXT("ApplyNone", "No meshes checked. Tick checkboxes on the left first.");
	}
	else
	{
		Status = FText::Format(
			LOCTEXT("ApplyDone", "Applied Wind Reactor User Data to {0} mesh(es). Press 'Save Modified' to write .uasset files to disk."),
			FText::AsNumber(Applied));
	}
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
	return FReply::Handled();
}

FReply SWindReactorSetup::OnClearChecked()
{
	int32 Cleared = 0;
	for (const TSharedPtr<FCandidateRow>& R : AllRows)
	{
		if (!R.IsValid() || !R->bChecked || !R->Mesh.IsValid())
		{
			continue;
		}
		UStaticMesh* Mesh = R->Mesh.Get();
		if (UWindFieldEditorLibrary::ClearMeshReactorData(Mesh))
		{
			RefreshRowStatus(*R);
			ModifiedMeshes.Add(Mesh);
			++Cleared;
		}
	}
	Status = Cleared > 0
		? FText::Format(LOCTEXT("ClearDone", "Removed Wind Reactor User Data from {0} mesh(es). Press 'Save Modified' to save."), FText::AsNumber(Cleared))
		: LOCTEXT("ClearNone", "No marked checked meshes to clear.");
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
	return FReply::Handled();
}

FReply SWindReactorSetup::OnSaveDirty()
{
	TArray<UPackage*> Packages;
	for (const TWeakObjectPtr<UStaticMesh>& Ptr : ModifiedMeshes)
	{
		if (UStaticMesh* Mesh = Ptr.Get())
		{
			if (UPackage* Pkg = Mesh->GetPackage(); Pkg && Pkg->IsDirty())
			{
				Packages.AddUnique(Pkg);
			}
		}
	}
	if (Packages.IsEmpty())
	{
		Status = LOCTEXT("NothingToSave", "No unsaved modified reactor meshes.");
		return FReply::Handled();
	}
	const bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(Packages, false);
	if (bSaved)
	{
		ModifiedMeshes.Reset();
		Status = FText::Format(LOCTEXT("SavedMeshes", "Saved {0} mesh package(s)."), FText::AsNumber(Packages.Num()));
	}
	else
	{
		Status = LOCTEXT("SaveFailed", "Some packages could not be saved (check Output Log / read-only files).");
	}
	return FReply::Handled();
}

FText SWindReactorSetup::GetHearingSummary() const
{
	const float D = FMath::Clamp(Diameter_mm, 0.5f, 100.f);
	const float FMin = 200.f * 4.f / D;
	const float FDef = 200.f * 11.2f / D;
	const float FMax = 200.f * 16.f / D;

	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("- Base pitch at %.1f mm: %.0f-%.0f Hz in 4-16 m/s wind (%.0f Hz at default 11.2 m/s)."),
		D, FMin, FMax, FDef));
	if (NaturalFrequency_Hz > 0.f)
	{
		TArray<FString> Peaks;
		for (int32 n = 1; n <= FMath::Clamp(Harmonics, 1, 8); ++n)
		{
			const float Fn = n * NaturalFrequency_Hz;
			const float Un = Fn * D / 200.f;
			if (Un >= 3.f && Un <= 18.f)
			{
				Peaks.Add(FString::Printf(TEXT("h%d=%.0f Hz @ %.1f m/s"), n, Fn, Un));
			}
		}
		Lines.Add(Peaks.Num() > 0
			? FString::Printf(TEXT("- Lock-in swells (+-%.0f%% width, -12 dB between bands): %s."),
				LockInWidth * 100.f, *FString::Join(Peaks, TEXT(", ")))
			: FString::Printf(TEXT("- Note f1=%.0f Hz x1..%d falls outside 3-18 m/s for d=%.1f mm (adjust f1 or Harmonics)."),
				NaturalFrequency_Hz, Harmonics, D));
	}
	else
	{
		Lines.Add(TEXT("- Resonance off (f1 = 0): smooth Strouhal pitch glide at any wind speed."));
	}
	if (DiameterJitter > 0.f)
	{
		Lines.Add(FString::Printf(TEXT("- Instance jitter +-%.0f%%: thickness spans %.2f-%.2f mm across instances (chord in ISM/HISM/Foliage)."),
			DiameterJitter * 100.f, D * (1.f - DiameterJitter), D * (1.f + DiameterJitter)));
	}
	return FText::FromString(FString::Join(Lines, TEXT("\n")));
}

#undef LOCTEXT_NAMESPACE
