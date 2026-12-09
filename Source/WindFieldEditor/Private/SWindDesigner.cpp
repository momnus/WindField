#include "SWindDesigner.h"

#include "Editor.h"
#include "Engine/DataTable.h"
#include "FileHelpers.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorDelegates.h"
#include "PropertyEditorModule.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "WindFieldEditorLibrary.h"
#include "WindFieldSettings.h"
#include "WindFieldSubsystem.h"
#include "WindListenerComponent.h"

#define LOCTEXT_NAMESPACE "WindDesigner"

namespace WindDesignerPrivate
{
	const FLinearColor Cyan(0.31f, 0.9f, 1.f, 1.f);
	const FLinearColor Dim(0.55f, 0.6f, 0.63f, 1.f);
	const FLinearColor BgLine(0.65f, 0.72f, 0.78f, 0.55f);
	constexpr float PreviewSeconds = 120.f;
	constexpr float PreviewStep_s = 0.25f;
	constexpr float PreviewIntensity = 0.6f;   // the pause scaling of a typical wind
}

// ============================================================================ gust preview

void SWindGustPreview::SetProfile(const FWindProfileRow& InResolved)
{
	using namespace WindDesignerPrivate;
	Profile = InResolved;
	CachedFrontBars.Reset();

	const float PauseScale = FMath::Lerp(1.6f, 0.7f, PreviewIntensity);
	const float MeanSpeed = FMath::Max(FMath::Lerp(Profile.WindMin_ms, Profile.WindMax_ms, PreviewIntensity), 0.5f);
	const float WaveSpeed = FMath::Max(MeanSpeed * Profile.SpeedScale, 0.5f);
	const float WaveSpeed_cms = WaveSpeed * 100.f;
	const float Crossing = 2.f * Profile.Span_cm / 100.f / WaveSpeed;
	const float Duration = FMath::Max(Profile.GustDuration_s, 0.5f);

	struct FSimFront
	{
		float Start_s = 0.f;
		float End_s = 0.f;
		FWindFront Front;
	};
	TArray<FSimFront> Fronts;
	float T = 0.f;
	for (int32 i = 0; i < 200; ++i)
	{
		const FWindGustDraw Draw = UWindFieldSubsystem::DrawGust(Profile.Seed, i, Profile);
		T += Draw.Pause_s * PauseScale;
		if (T > PreviewSeconds)
		{
			break;
		}
		FSimFront Sim;
		Sim.Start_s = T;
		Sim.End_s = T + Crossing;
		Sim.Front.bActive = true;
		Sim.Front.Index = i;
		Sim.Front.Origin = FVector::ZeroVector;
		Sim.Front.Direction = FVector::ForwardVector;
		Sim.Front.Strength = Draw.Strength * FMath::Lerp(0.4f, 1.2f, PreviewIntensity);
		Sim.Front.Speed_cms = WaveSpeed_cms;
		Sim.Front.LeadWidth_cm = Profile.LeadWidth_cm;
		Sim.Front.TailWidth_cm = Profile.TailWidth_cm;
		if (Profile.GustDuration_s > 0.f)
		{
			const float Len_cm = WaveSpeed_cms * Profile.GustDuration_s;
			Sim.Front.LeadWidth_cm = FMath::Max(Profile.LeadWidth_cm, 0.25f * Len_cm);
			Sim.Front.TailWidth_cm = FMath::Max(Profile.TailWidth_cm, 0.75f * Len_cm);
		}
		const float TotalLen_cm = Sim.Front.LeadWidth_cm + Sim.Front.TailWidth_cm;
		if (Profile.FrontWidthFactor > 0.f)
		{
			Sim.Front.HalfWidth_cm = FMath::Max(100.f, 0.5f * Profile.FrontWidthFactor * TotalLen_cm);
			Sim.Front.LateralOffset_cm = Draw.LateralOffsetNorm * 0.45f * Profile.Span_cm;
		}
		Fronts.Add(Sim);

		// Listener is at Origin (Along = 0, Cross = 0); front arrives halfway through the crossing.
		const float Arrive_s = T + 0.5f * Crossing;
		if (Arrive_s <= PreviewSeconds)
		{
			Sim.Front.Position_cm = 0.f;
			Sim.Front.Amplitude = Sim.Front.Strength;
			const float Peak = Sim.Front.ProfileAt(0.f, 0.f);
			CachedFrontBars.Add({ FMath::Max(0.f, Arrive_s - 0.5f * Duration), Duration, Peak });
		}
		T += Crossing;
	}

	const int32 SampleCount = FMath::RoundToInt(PreviewSeconds / PreviewStep_s) + 1;
	CachedBackground.SetNumUninitialized(SampleCount);
	CachedEnvelope.SetNumUninitialized(SampleCount);
	BgPoints.SetNumUninitialized(SampleCount);
	EnvPoints.SetNumUninitialized(SampleCount);

	int32 ActiveIdx = 0;
	for (int32 k = 0; k < SampleCount; ++k)
	{
		const float Time_s = k * PreviewStep_s;
		while (ActiveIdx < Fronts.Num() && Fronts[ActiveIdx].End_s < Time_s)
		{
			++ActiveIdx;
		}
		float FrontAtListener = 0.f;
		if (ActiveIdx < Fronts.Num() && Time_s >= Fronts[ActiveIdx].Start_s && Time_s <= Fronts[ActiveIdx].End_s)
		{
			FWindFront F = Fronts[ActiveIdx].Front;
			F.Position_cm = -Profile.Span_cm + WaveSpeed_cms * (Time_s - Fronts[ActiveIdx].Start_s);
			const float Ramp = FMath::Clamp(FMath::Min(F.Position_cm + Profile.Span_cm, Profile.Span_cm - F.Position_cm) / FMath::Max(Profile.FadeDist_cm, 1.f), 0.f, 1.f);
			F.Amplitude = F.Strength * Ramp;
			FrontAtListener = F.ProfileAt(0.f, 0.f);
		}
		CachedBackground[k] = UWindFieldSubsystem::ComputeGustEnvelope(Profile.Seed, Time_s, Profile, MeanSpeed, 0.f);
		CachedEnvelope[k] = UWindFieldSubsystem::ComputeGustEnvelope(Profile.Seed, Time_s, Profile, MeanSpeed, FrontAtListener);
	}
}

int32 SWindGustPreview::OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull,
	FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bParentEnabled) const
{
	using namespace WindDesignerPrivate;
	const FVector2D Size = Geo.GetLocalSize();
	const float Left = 34.f, Right = 8.f, Top = 8.f, Bottom = 22.f;
	const float W = FMath::Max(1.f, (float)Size.X - Left - Right), H = FMath::Max(1.f, (float)Size.Y - Top - Bottom);
	const FSlateBrush* White = FAppStyle::GetBrush("WhiteBrush");
	const FSlateFontInfo Font = FAppStyle::GetFontStyle("SmallFont");

	FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(Left, Top))),
		White, ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, 0.04f));
	for (int32 s = 0; s <= (int32)PreviewSeconds; s += 30)
	{
		const float X = Left + W * s / PreviewSeconds;
		FSlateDrawElement::MakeLines(Out, Layer + 1, Geo.ToPaintGeometry(), { FVector2f(X, Top), FVector2f(X, Top + H) },
			ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, 0.1f));
		FSlateDrawElement::MakeText(Out, Layer + 1, Geo.ToPaintGeometry(FVector2f(60.f, 14.f), FSlateLayoutTransform(FVector2f(X - 8.f, Top + H + 4.f))),
			FString::Printf(TEXT("%d s"), s), Font, ESlateDrawEffect::None, Dim);
	}
	FSlateDrawElement::MakeText(Out, Layer + 1, Geo.ToPaintGeometry(FVector2f(40.f, 14.f), FSlateLayoutTransform(FVector2f(0.f, Top))),
		TEXT("1.0"), Font, ESlateDrawEffect::None, Dim);
	FSlateDrawElement::MakeText(Out, Layer + 1, Geo.ToPaintGeometry(FVector2f(40.f, 14.f), FSlateLayoutTransform(FVector2f(0.f, Top + H - 12.f))),
		TEXT("0.0"), Font, ESlateDrawEffect::None, Dim);

	// Subtle vertical markers where fronts cross the listener.
	for (const FFrontBar& Bar : CachedFrontBars)
	{
		const float Strength = FMath::Clamp(Bar.Peak, 0.05f, 1.f);
		const float X = Left + W * Bar.Start_s / PreviewSeconds;
		const float BarW = FMath::Max(2.f, W * Bar.Duration_s / PreviewSeconds);
		FSlateDrawElement::MakeBox(Out, Layer + 2,
			Geo.ToPaintGeometry(FVector2f(BarW, H * Strength), FSlateLayoutTransform(FVector2f(X, Top + H * (1.f - Strength)))),
			White, ESlateDrawEffect::None, Cyan.CopyWithNewOpacity(0.18f));
	}

	const int32 N = CachedEnvelope.Num();
	if (N > 1 && BgPoints.Num() == N && EnvPoints.Num() == N)
	{
		for (int32 k = 0; k < N; ++k)
		{
			const float X = Left + W * static_cast<float>(k) / static_cast<float>(N - 1);
			BgPoints[k] = FVector2f(X, Top + H * (1.f - FMath::Clamp(CachedBackground[k], 0.f, 1.f)));
			EnvPoints[k] = FVector2f(X, Top + H * (1.f - FMath::Clamp(CachedEnvelope[k], 0.f, 1.f)));
		}
		FSlateDrawElement::MakeLines(Out, Layer + 3, Geo.ToPaintGeometry(), BgPoints, ESlateDrawEffect::None, BgLine, true, 1.f);
		FSlateDrawElement::MakeLines(Out, Layer + 4, Geo.ToPaintGeometry(), EnvPoints, ESlateDrawEffect::None, Cyan, true, 1.8f);
	}
	FSlateDrawElement::MakeText(Out, Layer + 5,
		Geo.ToPaintGeometry(FVector2f(260.f, 14.f), FSlateLayoutTransform(FVector2f(Left + 6.f, Top + 2.f))),
		TEXT("envelope (cyan)  |  turbulence bg (grey)  |  fronts (bars)"), Font, ESlateDrawEffect::None, Dim);
	return Layer + 6;
}

// ============================================================================ designer

void SWindDesigner::Construct(const FArguments& InArgs)
{
	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsArgs;
	DetailsArgs.bAllowSearch = false;
	DetailsArgs.bHideSelectionTip = true;
	DetailsArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	FStructureDetailsViewArgs StructArgs;
	EditedRow = MakeShared<FStructOnScope>(FWindProfileRow::StaticStruct());
	Details = PropertyEditor.CreateStructureDetailView(DetailsArgs, StructArgs, EditedRow);
	Details->GetDetailsView()->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateSP(this, &SWindDesigner::IsPropertyVisible));
	Details->GetOnFinishedChangingPropertiesDelegate().AddSP(this, &SWindDesigner::OnFinishedChanging);
	SAssignNew(Preview, SWindGustPreview);

	ChildSlot
	[
		SNew(SScrollBox)
		+ SScrollBox::Slot().Padding(8.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(STextBlock).AutoWrapText(true)
				.Text(LOCTEXT("Intro", "Pick a preset, turn the knobs, read below what they do. Changes go straight into the wind profile table; in Play you hear them at once."))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(STextBlock).Text(LOCTEXT("Preset", "Preset"))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SAssignNew(RowCombo, SComboBox<TSharedPtr<FName>>)
					.OptionsSource(&RowNames)
					.OnGenerateWidget_Lambda([](TSharedPtr<FName> Item) { return SNew(STextBlock).Text(FText::FromName(*Item)); })
					.OnSelectionChanged_Lambda([this](TSharedPtr<FName> Item, ESelectInfo::Type) { if (Item.IsValid()) { LoadRow(*Item); } })
					[
						SNew(STextBlock).Text_Lambda([this]() { return FText::FromName(SelectedRow); })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f)
				[
					SNew(SButton).Text(LOCTEXT("Duplicate", "Copy as new preset")).OnClicked(this, &SWindDesigner::OnDuplicate)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SButton).Text(LOCTEXT("Save", "Save table")).OnClicked(this, &SWindDesigner::OnSave)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SButton).Text(LOCTEXT("UseInGame", "Use this preset in the game"))
					.ToolTipText(LOCTEXT("UseInGameTip", "Project Settings -> Wind Field -> Profile Row"))
					.OnClicked(this, &SWindDesigner::OnUseInGame)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SButton).Text(LOCTEXT("HearNow", "Hear it now (in Play)")).OnClicked(this, &SWindDesigner::OnHearNow)
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Right).VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]() { return bShowAdvanced ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bShowAdvanced = State == ECheckBoxState::Checked; Details->GetDetailsView()->ForceRefresh(); })
					[
						SNew(STextBlock).Text(LOCTEXT("Advanced", "Show advanced (physics numbers)"))
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(STextBlock).ColorAndOpacity(FSlateColor(WindDesignerPrivate::Dim)).Text_Lambda([this]() { return GetStatus(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f)
			[
				Details->GetWidget().ToSharedRef()
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 4.f)
			[
				SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("WhatYouGet", "What you will hear"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]() { return GetSummary(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 4.f)
			[
				SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("NextGusts", "The next two minutes: gust envelope (background + fronts, same seed = same wind)"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).HeightOverride(150.f)[ Preview.ToSharedRef() ]
			]
		]
	];

	RefreshRows(GetDefault<UWindFieldSettings>()->ProfileRow);
}

UDataTable* SWindDesigner::GetTable() const
{
	return GetDefault<UWindFieldSettings>()->ProfileTable.LoadSynchronous();
}

void SWindDesigner::RefreshRows(FName Select)
{
	RowNames.Reset();
	TSharedPtr<FName> ToSelect;
	if (UDataTable* Table = GetTable())
	{
		for (const FName& Name : Table->GetRowNames())
		{
			RowNames.Add(MakeShared<FName>(Name));
			if (Name == Select || !ToSelect.IsValid())
			{
				ToSelect = RowNames.Last();
			}
		}
	}
	if (RowCombo.IsValid())
	{
		RowCombo->RefreshOptions();
		if (ToSelect.IsValid())
		{
			RowCombo->SetSelectedItem(ToSelect);
		}
	}
	if (ToSelect.IsValid())
	{
		LoadRow(*ToSelect);
	}
	else
	{
		Status = LOCTEXT("NoTable", "No profile table: Project Settings -> Plugins -> Wind Field -> Profile Table.");
	}
}

void SWindDesigner::LoadRow(FName Row)
{
	UDataTable* Table = GetTable();
	const FWindProfileRow* Source = Table ? Table->FindRow<FWindProfileRow>(Row, TEXT("WindDesigner"), false) : nullptr;
	if (!Source)
	{
		return;
	}
	SelectedRow = Row;
	FWindProfileRow::StaticStruct()->CopyScriptStruct(EditedRow->GetStructMemory(), Source);
	Details->SetStructureData(EditedRow);
	Preview->SetProfile(Source->Resolved());
	Status = FText::Format(LOCTEXT("Editing", "Editing '{0}' in {1}"), FText::FromName(Row), FText::FromString(Table->GetName()));
}

const FWindProfileRow* SWindDesigner::Edited() const
{
	return EditedRow.IsValid() ? reinterpret_cast<const FWindProfileRow*>(EditedRow->GetStructMemory()) : nullptr;
}

void SWindDesigner::WriteBack()
{
	UDataTable* Table = GetTable();
	FWindProfileRow* Target = Table ? Table->FindRow<FWindProfileRow>(SelectedRow, TEXT("WindDesigner"), false) : nullptr;
	if (!Target || !Edited())
	{
		return;
	}
	Table->Modify();
	FWindProfileRow::StaticStruct()->CopyScriptStruct(Target, Edited());
	Table->HandleDataTableChanged(SelectedRow);   // a running Play session reloads the profile
	Table->MarkPackageDirty();
	Preview->SetProfile(Edited()->Resolved());
	Status = FText::Format(LOCTEXT("Changed", "'{0}' changed (not saved yet: Save table)"), FText::FromName(SelectedRow));
}

void SWindDesigner::OnFinishedChanging(const FPropertyChangedEvent& Event)
{
	WriteBack();
	Details->GetDetailsView()->ForceRefresh();   // EditConditions follow the Mode
}

bool SWindDesigner::IsPropertyVisible(const FPropertyAndParent& PropertyAndParent) const
{
	if (bShowAdvanced)
	{
		return true;
	}
	const FProperty& Root = PropertyAndParent.ParentProperties.Num() > 0 ? *PropertyAndParent.ParentProperties.Last() : PropertyAndParent.Property;
	return Root.GetMetaData(TEXT("Category")) == TEXT("Simple");
}

FText SWindDesigner::GetSummary() const
{
	const FWindProfileRow* Row = Edited();
	return Row ? FText::FromString(UWindFieldEditorLibrary::DescribeProfile(*Row)) : FText::GetEmpty();
}

FText SWindDesigner::GetStatus() const
{
	return Status;
}

FReply SWindDesigner::OnDuplicate()
{
	UDataTable* Table = GetTable();
	if (!Table || !Edited())
	{
		return FReply::Handled();
	}
	FName NewName;
	for (int32 i = 1; i < 1000; ++i)
	{
		NewName = FName(*FString::Printf(TEXT("%s_Copy%d"), *SelectedRow.ToString(), i));
		if (!Table->FindRow<FWindProfileRow>(NewName, TEXT("WindDesigner"), false))
		{
			break;
		}
	}
	Table->Modify();
	Table->AddRow(NewName, *Edited());
	Table->HandleDataTableChanged(NewName);
	Table->MarkPackageDirty();
	RefreshRows(NewName);
	Status = FText::Format(LOCTEXT("Copied", "New preset '{0}' (rename it in the table if you like; Save table to keep it)"), FText::FromName(NewName));
	return FReply::Handled();
}

FReply SWindDesigner::OnSave()
{
	if (UDataTable* Table = GetTable())
	{
		const bool bSaved = UEditorLoadingAndSavingUtils::SavePackages({ Table->GetPackage() }, false);
		Status = bSaved ? LOCTEXT("Saved", "Saved.") : LOCTEXT("NotSaved", "Not saved: is the file read-only?");
	}
	return FReply::Handled();
}

FReply SWindDesigner::OnUseInGame()
{
	UWindFieldSettings* Settings = GetMutableDefault<UWindFieldSettings>();
	Settings->ProfileRow = SelectedRow;
	Settings->TryUpdateDefaultConfigFile();
	Status = FText::Format(LOCTEXT("InGame", "The game now starts with '{0}' (Config/DefaultGame.ini)."), FText::FromName(SelectedRow));
	return FReply::Handled();
}

FReply SWindDesigner::OnHearNow()
{
	UWorld* PlayWorld = GEditor ? GEditor->PlayWorld.Get() : nullptr;
	if (UWindFieldSubsystem* Wind = PlayWorld ? UWindFieldSubsystem::Get(PlayWorld) : nullptr)
	{
		Wind->SetProfileRow(SelectedRow);
		Status = FText::Format(LOCTEXT("Hear", "Play is using '{0}' now."), FText::FromName(SelectedRow));
	}
	else
	{
		Status = LOCTEXT("NoPlay", "Start Play (Alt+P) first, then press this to switch the running game to this preset.");
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
