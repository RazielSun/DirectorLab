// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "Lifecycle/DirLabFakeHost.h"

/** A start that fails (a staged scene without a host) burns neither `once` nor a gap; the retry starts at once. */
TEST_CLASS_WITH_FLAGS(FDirLabStartFailedSpec, "DirectorLab.Director.StartFailed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(RetryRightAfterAFailedStartStarts)
	{
		FDirLabDirectorFixture Fixture(TEXT("staged = profile(input: none, skippable: true)\n"));
		ASSERT_THAT(IsTrue(Fixture.IsValid()));
		Fixture.Config.Settings.GlobalGap = 5.0;
		Fixture.Director->SetConfig(Fixture.Config);
		ASSERT_THAT(IsTrue(Fixture.AddScript(TEXT("story"), FDirLabDirectorFixture::Node(TEXT("brief"), TEXT("trigger: Start, once: true, profile: staged, category: story"), TEXT("A: Hello. #line:h1\n")))));
		Fixture.Trigger(TEXT("Start"));
		Fixture.Tick(0.1f);
		const TArray<FString> Failed = Fixture.TraceKinds();
		ASSERT_THAT(IsTrue(Failed.Contains(TEXT("Warn:brief:start_failed")), *FDirLabDirectorFixture::Join(Failed)));
		UDirLabFakeHost* Host = NewObject<UDirLabFakeHost>(Fixture.Subsystem);
		ASSERT_THAT(IsTrue(Fixture.Subsystem->RegisterHost(Host->AsInterface())));
		const int32 Mark = Fixture.Mark();
		Fixture.Trigger(TEXT("Start"));
		Fixture.Tick(0.1f);
		const TArray<FString> Retry = Fixture.TraceKinds(Mark);
		ASSERT_THAT(IsTrue(Retry.Contains(TEXT("Start:brief")) && !Retry.ContainsByPredicate([](const FString& E) { return E.Contains(TEXT("global_gap")) || E.Contains(TEXT("once")); }),
			*FDirLabDirectorFixture::Join(Retry)));
	}
};
#endif
