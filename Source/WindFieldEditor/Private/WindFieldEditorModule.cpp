#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "SWindDesigner.h"
#include "SWindReactorSetup.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "WindFieldEditorLibrary.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "WindFieldEditor"

namespace WindFieldEditorTabs
{
	const FName WindDesigner(TEXT("WindDesigner"));
	const FName WindReactorSetup(TEXT("WindReactorSetup"));
}

// Validators and the editor library are UObjects: gathered automatically. The module registers the Wind Designer and Wind Reactor Setup tabs.
class FWindFieldEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(WindFieldEditorTabs::WindDesigner,
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
			{
				return SNew(SDockTab).TabRole(ETabRole::NomadTab)[ SNew(SWindDesigner) ];
			}))
			.SetDisplayName(LOCTEXT("WindDesignerTab", "Wind Designer"))
			.SetTooltipText(LOCTEXT("WindDesignerTip", "Wind presets for sound designers: plain knobs, live in Play"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(WindFieldEditorTabs::WindReactorSetup,
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
			{
				return SNew(SDockTab).TabRole(ETabRole::NomadTab)[ SNew(SWindReactorSetup) ];
			}))
			.SetDisplayName(LOCTEXT("WindReactorSetupTab", "Wind Reactor Setup"))
			.SetTooltipText(LOCTEXT("WindReactorSetupTip", "Scan the level or project for thin meshes and batch-configure singing, resonance, jitter and glow"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));

		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
		{
			if (UToolMenu* ToolsMenu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools")))
			{
				FToolMenuSection& Section = ToolsMenu->FindOrAddSection(TEXT("WindField"));
				Section.Label = LOCTEXT("WindFieldMenuSection", "Wind Field");
				Section.AddMenuEntry(
					TEXT("SetupWindInCurrentLevel"),
					LOCTEXT("SetupWindLabel", "Setup Wind in Current Level"),
					LOCTEXT("SetupWindTip", "Spawn WindDirectionalSource and Amb_Wind (WindListener + MS_WindBed_Sample) in the active level."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"),
					FUIAction(FExecuteAction::CreateLambda([]()
					{
						UWindFieldEditorLibrary::SetupWindInCurrentLevel(true);
					}))
				);
			}
		}));
	}

	virtual void ShutdownModule() override
	{
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(WindFieldEditorTabs::WindDesigner);
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(WindFieldEditorTabs::WindReactorSetup);
		}
	}
};

IMPLEMENT_MODULE(FWindFieldEditorModule, WindFieldEditor)

#undef LOCTEXT_NAMESPACE
