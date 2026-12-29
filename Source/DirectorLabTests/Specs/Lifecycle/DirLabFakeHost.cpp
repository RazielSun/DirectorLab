// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Lifecycle/DirLabFakeHost.h"

#include "GameFramework/Actor.h"

UDirLabFakeHost::UDirLabFakeHost()
{
	InputLayers.SetBase(EDirLabInputStage::Full);
	HudLayers.SetBase(EDirLabHudStage::Full);
	CameraLayers.SetBase(EDirLabCameraStage::Keep);
	AiLayers.SetBase(0);
	DamageLayers.SetBase(true);
	HiddenLayers.SetBase(false);
	FadeLayers.SetBase(0.0f);
	RefreshState();
}

bool UDirLabFakeHost::IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const
{
	return bSpeakersAvailable && (!Actor || !Actor->IsActorBeingDestroyed());
}

bool UDirLabFakeHost::ApplyStaging(const FDirLabStagingRequest& Request, FDirLabStagingHandle& OutHandle)
{
	if (OutHandle.IsValid() || bRefuseStaging) return false;
	const uint32 Id = NextHandleId++;
	OutHandle.Id = Id;
	LiveHandles.Add(Id);
	InputLayers.Push(Id, Request.Input);
	HudLayers.Push(Id, Request.Hud);
	CameraLayers.Push(Id, Request.Camera);
	AiLayers.Push(Id, Request.Ai == EDirLabAiStage::Hold ? 1 : 0);
	DamageLayers.Push(Id, !Request.bDamageOff);
	HiddenLayers.Push(Id, Request.bHideOthers || !Request.HideRoles.IsEmpty());
	FadeLayers.Push(Id, FMath::Max(Request.FadeIn, Request.FadeOut));
	++ApplyCalls;
	RefreshState();
	return true;
}

void UDirLabFakeHost::ReleaseStaging(FDirLabStagingHandle Handle)
{
	++ReleaseCalls;
	if (!Handle.IsValid() || LiveHandles.Remove(Handle.Id) == 0)
	{
		++UnknownReleaseCalls;
		return;
	}
	InputLayers.Release(Handle.Id);
	HudLayers.Release(Handle.Id);
	CameraLayers.Release(Handle.Id);
	AiLayers.Release(Handle.Id);
	DamageLayers.Release(Handle.Id);
	HiddenLayers.Release(Handle.Id);
	FadeLayers.Release(Handle.Id);
	RefreshState();
}

void UDirLabFakeHost::OnScriptEvent(FName Event, const FDirLabEventArgs& Args)
{
	Events.Add(Event);
}

bool UDirLabFakeHost::IsAtBase() const
{
	return Input == EDirLabInputStage::Full && Hud == EDirLabHudStage::Full && Camera == EDirLabCameraStage::Keep
		&& AiPausedCount == 0 && bDamageEnabled && !bHidden && Fade == 0.0f;
}

TScriptInterface<IDirLabHost> UDirLabFakeHost::AsInterface()
{
	TScriptInterface<IDirLabHost> Result;
	Result.SetObject(this);
	Result.SetInterface(Cast<IDirLabHost>(this));
	return Result;
}

void UDirLabFakeHost::RefreshState()
{
	Input = InputLayers.Effective();
	Hud = HudLayers.Effective();
	Camera = CameraLayers.Effective();
	AiPausedCount = AiLayers.Effective();
	bDamageEnabled = DamageLayers.Effective();
	bHidden = HiddenLayers.Effective();
	Fade = FadeLayers.Effective();
}
