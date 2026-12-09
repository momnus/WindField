#include "Modules/ModuleManager.h"

#include "IAudioParameterInterfaceRegistry.h"
#include "Misc/CoreDelegates.h"
#include "WindFieldInterface.h"
#include "WindFieldLog.h"

#if WITH_GAMEPLAY_DEBUGGER
#include "GameplayDebugger.h"
#include "GameplayDebuggerCategory_WindField.h"
#endif

DEFINE_LOG_CATEGORY(LogWindField);

class FWindFieldModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// PreDefault loading phase: the interface exists before any MetaSound asset that uses it
		// is loaded. MetaSounds also listen for later registrations (OnRegistration).
		// All versions side by side: an asset keeps the exact version it declared.
		for (const Audio::FParameterInterfacePtr& Interface : WindFieldInterface::GetAllVersions())
		{
			Audio::IAudioParameterInterfaceRegistry::Get().RegisterInterface(Interface);
		}

#if WITH_GAMEPLAY_DEBUGGER
		// The Gameplay Debugger loads after this module: register the category once the engine is up.
		PostEngineInitHandle = FCoreDelegates::OnPostEngineInit.AddLambda([]()
		{
			if (IGameplayDebugger::IsAvailable())
			{
				IGameplayDebugger& Debugger = IGameplayDebugger::Get();
				Debugger.RegisterCategory(TEXT("WindField"),
					IGameplayDebugger::FOnGetCategory::CreateStatic(&FGameplayDebuggerCategory_WindField::MakeInstance),
					EGameplayDebuggerCategoryState::EnabledInGameAndSimulate);
				Debugger.NotifyCategoriesChanged();
			}
		});
#endif
	}

	virtual void ShutdownModule() override
	{
#if WITH_GAMEPLAY_DEBUGGER
		FCoreDelegates::OnPostEngineInit.Remove(PostEngineInitHandle);
		if (IGameplayDebugger::IsAvailable())
		{
			IGameplayDebugger::Get().UnregisterCategory(TEXT("WindField"));
			IGameplayDebugger::Get().NotifyCategoriesChanged();
		}
#endif
	}

private:
	FDelegateHandle PostEngineInitHandle;
};

IMPLEMENT_MODULE(FWindFieldModule, WindField)
