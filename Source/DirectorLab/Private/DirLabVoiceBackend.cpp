// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabVoiceBackend.h"

#include "Components/AudioComponent.h"
#include "DirLabSubsystem.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWave.h"

namespace FDirLabVoiceBackendPrivate
{
	struct FPlaying
	{
		TWeakObjectPtr<UAudioComponent> Component;
		FDelegateHandle FinishedHandle;
	};

	class FDirLabAudioComponentBackend final : public IDirLabVoiceBackend
	{
	public:
		explicit FDirLabAudioComponentBackend(UDirLabSubsystem* InSubsystem) : Subsystem(InSubsystem) {}
		virtual ~FDirLabAudioComponentBackend() override
		{
			TArray<uint32> Handles;
			Playing.GetKeys(Handles);
			for (uint32 Handle : Handles) Stop(Handle);
		}

		virtual uint32 RequestLoad(const TSoftObjectPtr<USoundWave>& Sound, TFunction<void(USoundWave*)> Done) override
		{
			return Subsystem.IsValid() ? Subsystem->RequestVoiceLoad(Sound, MoveTemp(Done)) : 0;
		}
		virtual void CancelLoad(uint32 Handle) override { if (Subsystem.IsValid()) Subsystem->CancelVoiceLoad(Handle); }
		virtual float GetDuration(const USoundWave* Sound) const override { return Sound ? Sound->GetDuration() : 0.0f; }
		virtual uint32 Start(USoundWave* Sound, AActor* AttachTo, bool bRadio, FName Channel, TFunction<void()> Finished) override;
		virtual void Stop(uint32 Handle) override;
		virtual void SetPaused(uint32 Handle, bool bPaused) override
		{
			if (FPlaying* Entry = Playing.Find(Handle)) if (UAudioComponent* Component = Entry->Component.Get()) Component->SetPaused(bPaused);
		}

	private:
		uint32 AllocateHandle()
		{
			do { ++NextHandle; } while (NextHandle == 0 || Playing.Contains(NextHandle));
			return NextHandle;
		}
		TWeakObjectPtr<UDirLabSubsystem> Subsystem;
		TMap<uint32, FPlaying> Playing;
		uint32 NextHandle = 0;
	};

	uint32 FDirLabAudioComponentBackend::Start(USoundWave* Sound, AActor* AttachTo, bool bRadio, FName Channel,
		TFunction<void()> Finished)
	{
		UDirLabSubsystem* Owner = Subsystem.Get();
		if (!Owner || !Sound) return 0;
		USoundConcurrency* Concurrency = Owner->GetVoiceConcurrency(Channel);
		UAudioComponent* Component = nullptr;
		if (bRadio)
		{
			Component = UGameplayStatics::CreateSound2D(Owner, Sound, 1.0f, 1.0f, 0.0f, Concurrency, false, true);
			if (Component && Owner->GetRadioSubmix()) Component->SetSubmixSend(Owner->GetRadioSubmix(), 1.0f);
		}
		else if (AttachTo && AttachTo->GetRootComponent())
		{
			Component = UGameplayStatics::SpawnSoundAttached(Sound, AttachTo->GetRootComponent(), NAME_None, FVector::ZeroVector,
				FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, true, 1.0f, 1.0f, 0.0f,
				Owner->GetBarkAttenuation(), Concurrency, true);
		}
		else
		{
			Component = UGameplayStatics::CreateSound2D(Owner, Sound, 1.0f, 1.0f, 0.0f, Concurrency, false, true);
		}
		if (!Component) return 0;
		// CreateSound2D only creates the component (SpawnSoundAttached already plays): start it after the submix send is set.
		if (!Component->IsPlaying()) Component->Play();
		const uint32 Handle = AllocateHandle();
		FPlaying& Entry = Playing.Add(Handle);
		Entry.Component = Component;
		Entry.FinishedHandle = Component->OnAudioFinishedNative.AddLambda(
			[this, Handle, Callback = MoveTemp(Finished)](UAudioComponent*) mutable
			{
				Playing.Remove(Handle);
				if (Callback) Callback();
			});
		return Handle;
	}

	void FDirLabAudioComponentBackend::Stop(uint32 Handle)
	{
		FPlaying Entry;
		if (!Playing.RemoveAndCopyValue(Handle, Entry)) return;
		if (UAudioComponent* Component = Entry.Component.Get())
		{
			Component->OnAudioFinishedNative.Remove(Entry.FinishedHandle);
			Component->Stop();
		}
	}
}

TUniquePtr<IDirLabVoiceBackend> MakeDirLabAudioComponentBackend(UDirLabSubsystem* Subsystem)
{
	return MakeUnique<FDirLabVoiceBackendPrivate::FDirLabAudioComponentBackend>(Subsystem);
}
