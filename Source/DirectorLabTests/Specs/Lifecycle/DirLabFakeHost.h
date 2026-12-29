// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabHost.h"
#include "DirLabStagingLayers.h"
#include "UObject/Object.h"
#include "DirLabFakeHost.generated.h"

UCLASS()
class UDirLabFakeHost final : public UObject, public IDirLabHost
{
	GENERATED_BODY()
public:
	UDirLabFakeHost();
	virtual bool IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const override;
	virtual AActor* GetListener() const override { return Listener.Get(); }
	virtual bool ApplyStaging(const FDirLabStagingRequest& Request, FDirLabStagingHandle& OutHandle) override;
	virtual void ReleaseStaging(FDirLabStagingHandle Handle) override;
	virtual void OnScriptEvent(FName Event, const FDirLabEventArgs& Args) override;

	int32 NumLiveHandles() const { return LiveHandles.Num(); }
	bool IsAtBase() const;
	TScriptInterface<IDirLabHost> AsInterface();

	EDirLabInputStage Input = EDirLabInputStage::Full;
	EDirLabHudStage Hud = EDirLabHudStage::Full;
	EDirLabCameraStage Camera = EDirLabCameraStage::Keep;
	int32 AiPausedCount = 0;
	bool bDamageEnabled = true;
	bool bHidden = false;
	float Fade = 0.0f;
	bool bSpeakersAvailable = true;
	/** ApplyStaging fails (a host that cannot stage right now, e.g. the player is in combat). */
	bool bRefuseStaging = false;
	int32 ApplyCalls = 0;
	int32 ReleaseCalls = 0;
	int32 UnknownReleaseCalls = 0;
	TArray<FName> Events;
	TSet<uint32> LiveHandles;

private:
	void RefreshState();
	uint32 NextHandleId = 1;
	TWeakObjectPtr<AActor> Listener;
	TDirLabStagingLayers<EDirLabInputStage> InputLayers;
	TDirLabStagingLayers<EDirLabHudStage> HudLayers;
	TDirLabStagingLayers<EDirLabCameraStage> CameraLayers;
	TDirLabStagingLayers<int32> AiLayers;
	TDirLabStagingLayers<bool> DamageLayers;
	TDirLabStagingLayers<bool> HiddenLayers;
	TDirLabStagingLayers<float> FadeLayers;
};
