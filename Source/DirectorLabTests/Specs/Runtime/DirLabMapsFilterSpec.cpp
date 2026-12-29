// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabSettings.h"
#include "UObject/Package.h"

/** UDirLabSettings::Maps: which worlds get a DirectorLab subsystem. */
TEST_CLASS_WITH_FLAGS(FDirLabMapsFilterSpec, "DirectorLab.Runtime.MapsFilter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(EmptyListAllowsEveryWorld)
	{
		UDirLabSettings* Settings = NewObject<UDirLabSettings>();
		Settings->Maps.Reset();
		ASSERT_THAT(IsTrue(Settings->AllowsWorldPackage(TEXT("/Engine/Maps/Entry"))));
	}

	TEST_METHOD(ListedMapRunsInGameAndPie)
	{
		UDirLabSettings* Settings = NewObject<UDirLabSettings>();
		Settings->Maps.Reset(); // a new settings object reads the project's config
		Settings->Maps.Add(FSoftObjectPath(TEXT("/Game/Maps/Example.Example")));
		ASSERT_THAT(IsTrue(Settings->AllowsWorldPackage(TEXT("/Game/Maps/Example"))));
		ASSERT_THAT(IsTrue(Settings->AllowsWorldPackage(TEXT("/Game/Maps/UEDPIE_0_Example"))));
	}

	TEST_METHOD(UnlistedMapGetsNoDirector)
	{
		UDirLabSettings* Settings = NewObject<UDirLabSettings>();
		Settings->Maps.Reset(); // a new settings object reads the project's config
		Settings->Maps.Add(FSoftObjectPath(TEXT("/Game/Maps/Example.Example")));
		// An engine map: a map asset every project has on disk.
		ASSERT_THAT(IsFalse(Settings->AllowsWorldPackage(TEXT("/Engine/Maps/Entry"))));
		ASSERT_THAT(IsFalse(Settings->AllowsWorldPackage(TEXT("/Engine/Maps/UEDPIE_1_Entry"))));
	}

	/** Automation and other transient worlds are not map assets, so the filter leaves them alone. */
	TEST_METHOD(TransientWorldsAreNeverFiltered)
	{
		UDirLabSettings* Settings = NewObject<UDirLabSettings>();
		Settings->Maps.Reset(); // a new settings object reads the project's config
		Settings->Maps.Add(FSoftObjectPath(TEXT("/Game/Maps/Example.Example")));
		ASSERT_THAT(IsTrue(Settings->AllowsWorldPackage(TEXT("/Temp/Untitled_3"))));
		ASSERT_THAT(IsTrue(Settings->AllowsWorldPackage(GetTransientPackage()->GetName())));
	}
};

#endif
