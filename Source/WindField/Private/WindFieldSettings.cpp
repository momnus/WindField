#include "WindFieldSettings.h"

#include "UObject/UnrealType.h"

TArray<FName> UWindFieldSettings::GetAssetPackages() const
{
	TArray<FName> Packages;
	for (TFieldIterator<FSoftObjectProperty> It(StaticClass()); It; ++It) // every asset field, also one added later
	{
		const FSoftObjectPath Path = It->GetPropertyValue_InContainer(this).ToSoftObjectPath();
		if (!Path.IsNull())
		{
			Packages.AddUnique(Path.GetLongPackageFName());
		}
	}
	return Packages;
}
