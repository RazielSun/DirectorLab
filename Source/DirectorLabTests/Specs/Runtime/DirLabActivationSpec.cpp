// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Components/ActorTestSpawner.h"
#include "DirLabDirectorComponent.h"
#include "DirLabDirectorAsset.h"
#include "DirLabEnvironment.h"
#include "DirLabScriptAsset.h"
#include "DirLabSubsystem.h"
#include "Support/DirLabTestUtils.h"
#include "UObject/Package.h"

/*
 * bActivateOnRequest: a subsystem that was never activated rejects every trigger; Activate installs the assets it
 * is given; Deactivate ends what plays and uninstalls, and the narrative state (a `once` rule that played) is still there
 * after the next Activate. UDirLabDirectorComponent (what a game puts on its game mode) owns the activation it made
 * and only that one.
 */
namespace FDirLabActivationSpecPrivate
{
	FDirLabDirectorConfig InlineConfig()
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\nch = channel(slots: 1)\nCommander = speaker(display: \"Commander\")\n");
		return DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("inline.director.ng")).Config;
	}

	struct FAssets
	{
		UDirLabDirectorAsset* Config = nullptr;
		UDirLabScriptAsset* Script = nullptr;
	};

	/** A valid config and one script: rule T (once) says one short line on channel ch. */
	FAssets MakeAssets()
	{
		FAssets Out;
		Out.Config = NewObject<UDirLabDirectorAsset>(GetTransientPackage());
		Out.Config->Config = InlineConfig();
		FNodeLangEnvironment Environment;
		TArray<FNodeLangDiagnostic> Diagnostics;
		DirLabBuildEnvironment(Out.Config->Config, Environment, Out.Config->EnvironmentInfo, Diagnostics);
		Out.Script = NewObject<UDirLabScriptAsset>(GetTransientPackage());
		Out.Script->Script = DirLabTest::Compile(TEXT("Commander: Hi. #line:a\n"), TEXT("trigger: T, channel: ch, once: true"), TEXT("start"), Out.Config->Config).Script;
		TArray<FName> Roles;
		DirLabCollectRoles(Out.Script->Script, Roles);
		FNodeLangEnvironment ScriptEnvironment;
		DirLabBuildEnvironment(Out.Config->Config, Roles, ScriptEnvironment, Out.Script->EnvironmentInfo, Diagnostics);
		Out.Script->RebuildSnapshot();
		return Out;
	}

	FDirLabActivation ActivationOf(const FAssets& Assets)
	{
		FDirLabActivation Activation;
		Activation.DirectorConfig = Assets.Config;
		Activation.ScriptAssets = {Assets.Script};
		return Activation;
	}

	UDirLabDirectorComponent& AddComponent(FActorTestSpawner& Spawner)
	{
		AActor& Owner = Spawner.SpawnActor<AActor>();
		UDirLabDirectorComponent* Component = NewObject<UDirLabDirectorComponent>(&Owner);
		Component->RegisterComponent();
		return *Component;
	}

	/** Fires T and advances one tick: how many conversations are live after it. */
	int32 TriggerT(UDirLabSubsystem& Subsystem)
	{
		Subsystem.EnqueueTrigger(TEXT("T"));
		Subsystem.AdvanceForTest(0.1f);
		return Subsystem.NumLiveConversations();
	}

	/** Advances until no conversation is live (the line played to its end), at most 20 seconds. */
	void PlayOut(UDirLabSubsystem& Subsystem)
	{
		for (int32 Step = 0; Step < 200 && Subsystem.NumLiveConversations() > 0; ++Step) Subsystem.AdvanceForTest(0.1f);
	}
}

using namespace FDirLabActivationSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabActivationSpec, "DirectorLab.Runtime.Activation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(ADormantDirectorRejectsTriggersUntilActivated)
	{
		const FAssets Assets = MakeAssets();
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		ASSERT_THAT(IsFalse(Subsystem->IsActivated()));
		ASSERT_THAT(AreEqual(0, TriggerT(*Subsystem)));
		FName Reason;
		ASSERT_THAT(IsFalse(Subsystem->QueryAvailable(TEXT("T"), {}, Reason)));
		ASSERT_THAT(AreEqual(FName(TEXT("runtime_disabled")), Reason));

		TArray<bool> Heard;
		Subsystem->OnAssetsReady.AddLambda([&Heard](bool bEnabled) { Heard.Add(bEnabled); });
		ASSERT_THAT(IsTrue(Subsystem->Activate(ActivationOf(Assets))));
		ASSERT_THAT(IsTrue(Subsystem->IsActivated() && Subsystem->IsAssetsReady() && Subsystem->IsRuntimeEnabled()));
		ASSERT_THAT(AreEqual(1, Heard.Num()));
		ASSERT_THAT(IsTrue(Heard[0]));
		ASSERT_THAT(AreEqual(1, TriggerT(*Subsystem)));
	}

	TEST_METHOD(ASecondActivateWhileActiveIsIgnored)
	{
		const FAssets Assets = MakeAssets();
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		ASSERT_THAT(IsTrue(Subsystem->Activate(ActivationOf(Assets))));
		TestRunner->AddExpectedMessagePlain(TEXT("Activate ignored, already active"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		ASSERT_THAT(IsFalse(Subsystem->Activate(ActivationOf(Assets))));
		ASSERT_THAT(IsTrue(Subsystem->IsRuntimeEnabled()));
	}

	TEST_METHOD(DeactivateEndsWhatPlaysAndUninstalls)
	{
		const FAssets Assets = MakeAssets();
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		ASSERT_THAT(IsTrue(Subsystem->Activate(ActivationOf(Assets))));
		ASSERT_THAT(AreEqual(1, TriggerT(*Subsystem)));

		TArray<bool> Heard;
		Subsystem->OnAssetsReady.AddLambda([&Heard](bool bEnabled) { Heard.Add(bEnabled); });
		Subsystem->Deactivate();
		ASSERT_THAT(AreEqual(0, Subsystem->NumLiveConversations()));
		ASSERT_THAT(IsFalse(Subsystem->IsActivated() || Subsystem->IsAssetsReady() || Subsystem->IsRuntimeEnabled()));
		ASSERT_THAT(AreEqual(1, Heard.Num()));
		ASSERT_THAT(IsFalse(Heard[0]));
		ASSERT_THAT(AreEqual(0, TriggerT(*Subsystem)));
		Subsystem->Deactivate();
		ASSERT_THAT(AreEqual(1, Heard.Num()));

		// The scene was cut by the deactivation (WorldEnd: not played), so the once rule plays again.
		ASSERT_THAT(IsTrue(Subsystem->Activate(ActivationOf(Assets))));
		ASSERT_THAT(AreEqual(1, TriggerT(*Subsystem)));
	}

	TEST_METHOD(WhatPlayedBeforeADeactivateStaysPlayed)
	{
		const FAssets Assets = MakeAssets();
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		ASSERT_THAT(IsTrue(Subsystem->Activate(ActivationOf(Assets))));
		ASSERT_THAT(AreEqual(1, TriggerT(*Subsystem)));
		PlayOut(*Subsystem);
		ASSERT_THAT(AreEqual(0, Subsystem->NumLiveConversations()));
		ASSERT_THAT(AreEqual(0, TriggerT(*Subsystem)));

		Subsystem->Deactivate();
		ASSERT_THAT(IsTrue(Subsystem->HasPendingSaveState()));
		ASSERT_THAT(IsTrue(Subsystem->Activate(ActivationOf(Assets))));
		ASSERT_THAT(IsFalse(Subsystem->HasPendingSaveState()));
		ASSERT_THAT(AreEqual(0, TriggerT(*Subsystem)));
	}

	TEST_METHOD(AComponentOwnsTheActivationItMadeAndOnlyThatOne)
	{
		const FAssets Assets = MakeAssets();
		FActorTestSpawner Spawner;
		UDirLabSubsystem* Director = Spawner.GetWorld().GetSubsystem<UDirLabSubsystem>();
		ASSERT_THAT(IsNotNull(Director));
		ASSERT_THAT(IsFalse(Director->IsActivated()));
		UDirLabDirectorComponent& First = AddComponent(Spawner);
		UDirLabDirectorComponent& Second = AddComponent(Spawner);
		ASSERT_THAT(IsTrue(First.bActivateOnBeginPlay));

		ASSERT_THAT(IsTrue(First.ActivateDirector(ActivationOf(Assets))));
		ASSERT_THAT(IsTrue(Director->IsActivated() && Director->IsRuntimeEnabled()));
		ASSERT_THAT(IsFalse(Second.ActivateDirector(ActivationOf(Assets))));
		ASSERT_THAT(IsFalse(Second.HasActivatedDirector()));

		// Not the owner: stopping it leaves the director running.
		Second.DeactivateDirector();
		ASSERT_THAT(IsTrue(Director->IsActivated()));
		First.DeactivateDirector();
		ASSERT_THAT(IsFalse(Director->IsActivated() || First.HasActivatedDirector()));
	}
};
#endif
