// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "Components/ActorTestSpawner.h"
#include "DirLabConversation.h"
#include "DirLabDirector.h"
#include "DirLabSubsystem.h"
#include "EngineUtils.h"
#include "LevelSequenceActor.h"
#include "Lifecycle/DirLabFakeHost.h"
#include "Support/DirLabTestUtils.h"

class FDirLabLifecycleTestFixture
{
public:
	FDirLabLifecycleTestFixture()
	{
		Subsystem = Spawner.GetWorld().GetSubsystem<UDirLabSubsystem>();
		check(Subsystem);
		Subsystem->ReleaseHostForTest();
		Subsystem->ConfigureForTest();
		// The scripts compile against DirLabTest::BoolXConfig(): the runtime declares the same facts, so expressions run in
		// the environment they were compiled for (the VM checks the live environment's hash).
		FDirLabDirectorConfig Config = DirLabTest::BoolXConfig();
		FDirLabProfileDef& Profile = Config.Profiles.AddDefaulted_GetRef();
		Profile.Name = TEXT("staged");
		Profile.Input = EDirLabInputMode::None;
		Profile.Hud = EDirLabHudMode::Subtitles;
		Profile.Camera = EDirLabCameraMode::Keep;
		Profile.Ai = EDirLabAiMode::Hold;
		Profile.bDamageOff = true;
		Profile.Hide = TEXT("others");
		Profile.FadeIn = 0.2;
		Profile.FadeOut = 0.1;
		Profile.bSkippable = true;
		Profile.SkipHold = 0.25;
		FDirLabProfileDef& Overlay = Config.Profiles.AddDefaulted_GetRef();
		Overlay.Name = TEXT("overlay");
		Overlay.Input = EDirLabInputMode::Look;
		Overlay.Hud = EDirLabHudMode::None;
		Overlay.Ai = EDirLabAiMode::Run;
		Overlay.FadeIn = 0.8;
		Subsystem->GetDirector()->SetConfig(Config);
		Subsystem->GetFactStore()->Configure(Config);
		Host = NewObject<UDirLabFakeHost>(Subsystem);
		HostInterface = Host->AsInterface();
		check(Subsystem->RegisterHost(HostInterface));
	}

	UDirLabConversation* Start(const FString& Body = TEXT("A: One. #line:a\n"), const FString& ExtraArgs = FString(),
		const FDirLabTriggerRequest& Request = FDirLabTriggerRequest())
	{
		return StartProfile(TEXT("staged"), Body, ExtraArgs, Request);
	}

	UDirLabConversation* StartProfile(FName Profile, const FString& Body = TEXT("A: One. #line:a\n"), const FString& ExtraArgs = FString(),
		const FDirLabTriggerRequest& Request = FDirLabTriggerRequest())
	{
		const FString Args = TEXT("profile: ") + Profile.ToString() + (ExtraArgs.IsEmpty() ? FString() : TEXT(", ") + ExtraArgs);
		const FDirLabCompileResult Compiled = DirLabTest::Compile(Body, Args);
		if (!Compiled.bOk) return nullptr;
		return Subsystem->StartScriptForTest(Compiled.Script, TEXT("start"), Request);
	}

	void DrainFinished() { Subsystem->AdvanceForTest(0.0f); }

	int32 NumLineViews() const
	{
		TArray<FDirLabLineView> Views;
		Subsystem->GetActiveLineViews(Views);
		return Views.Num();
	}

	int32 NumSequenceActors()
	{
		int32 Count = 0;
		for (TActorIterator<ALevelSequenceActor> It(&Spawner.GetWorld()); It; ++It)
		{
			if (!It->IsActorBeingDestroyed()) ++Count;
		}
		return Count;
	}

	FActorTestSpawner Spawner;
	UDirLabSubsystem* Subsystem = nullptr;
	UDirLabFakeHost* Host = nullptr;
	TScriptInterface<IDirLabHost> HostInterface;
};
