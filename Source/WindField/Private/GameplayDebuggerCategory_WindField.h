#pragma once

#if WITH_GAMEPLAY_DEBUGGER

#include "CoreMinimal.h"
#include "GameplayDebuggerCategory.h"

/**
 * Gameplay Debugger category "WindField" (apostrophe in game, then the category number): wind, front, zone,
 * profile, reactors and what the local listener measures. Collected on the authority, replicated as text.
 */
class FGameplayDebuggerCategory_WindField : public FGameplayDebuggerCategory
{
public:
	FGameplayDebuggerCategory_WindField();

	virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override;
	virtual void DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext) override;

	static TSharedRef<FGameplayDebuggerCategory> MakeInstance();

private:
	struct FRepData
	{
		TArray<FString> Lines;
		void Serialize(FArchive& Ar);
	};
	FRepData DataPack;
};

#endif // WITH_GAMEPLAY_DEBUGGER
