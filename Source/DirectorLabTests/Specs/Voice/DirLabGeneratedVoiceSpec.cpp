// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "AudioDeviceHandle.h"
#include "Components/ActorTestSpawner.h"
#include "DirLabSubsystem.h"
#include "DirLabVoiceBackend.h"
#include "Engine/Engine.h"
#include "Sound/SoundWaveProcedural.h"

TEST_CLASS_WITH_FLAGS(FDirLabGeneratedVoiceSpec, "DirectorLabHost.Voice.GeneratedSound",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(StartsGeneratedSoundWhenDeviceExists)
	{
		if (!GEngine || !GEngine->GetMainAudioDevice().IsValid())
		{
			AddWarning(TEXT("SKIP: no main audio device; generated sound is not proof"));
			return;
		}
		FActorTestSpawner Spawner;
		UDirLabSubsystem* Subsystem = Spawner.GetWorld().GetSubsystem<UDirLabSubsystem>();
		TUniquePtr<IDirLabVoiceBackend> Backend = MakeDirLabAudioComponentBackend(Subsystem);
		USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(Subsystem);
		const uint32 Handle = Backend->Start(Wave, nullptr, true, TEXT("radio"), []() {});
		ASSERT_THAT(IsTrue(Handle != 0));
		Backend->Stop(Handle);
	}
};
#endif
