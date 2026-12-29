// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabSettings.h"

#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

UDirLabSettings::UDirLabSettings()
{
	CategoryEnablement.Add(TEXT("story"), true);
	CategoryEnablement.Add(TEXT("squad"), true);
	CategoryEnablement.Add(TEXT("combat"), true);
	CategoryEnablement.Add(TEXT("ambient"), true);
	ContentRoot.Path = TEXT("/Game/Director");
}

void UDirLabSettings::PostInitProperties()
{
	Super::PostInitProperties();
	if (!FMath::IsFinite(TimeScale) || TimeScale <= 0.0f) TimeScale = 1.0f;
	SubtitleRowPool = FMath::Max(1, SubtitleRowPool);
	MaxDeferredTriggers = FMath::Max(1, MaxDeferredTriggers);
	if (!FMath::IsFinite(VoicePadding) || VoicePadding < 0.0f) VoicePadding = 0.25f;
	if (ContentRoot.Path.IsEmpty()) ContentRoot.Path = TEXT("/Game/Director");
}

bool UDirLabSettings::AllowsWorld(const UWorld& World) const
{
	return AllowsWorldPackage(World.GetOutermost()->GetName());
}

bool UDirLabSettings::AllowsWorldPackage(const FString& PackageName) const
{
	if (Maps.IsEmpty())
	{
		return true;
	}
	const FString MapPackage = UWorld::RemovePIEPrefix(PackageName);
	for (const FSoftObjectPath& Map : Maps)
	{
		if (Map.GetLongPackageName() == MapPackage)
		{
			return true;
		}
	}
	// Only a world loaded from a map asset is filtered: transient, /Temp and test worlds have no package on disk.
	return !FPackageName::DoesPackageExist(MapPackage);
}
