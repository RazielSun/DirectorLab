// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabStaging.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

bool FDirLabStagingRequest::IsDefault() const
{
	return Input == EDirLabInputStage::Full && Hud == EDirLabHudStage::Full && Camera == EDirLabCameraStage::Keep && Ai == EDirLabAiStage::Run
		&& !bDamageOff && !bHideOthers && HideRoles.IsEmpty() && FadeIn == 0.0f && FadeOut == 0.0f && !bSkippable;
}

void DirLabGetLocalPlayers(const UWorld* World, TArray<APlayerController*>& Out)
{
	Out.Reset();
	if (!World) return;
	// A server's controllers of remote players are not local. A standalone game has no remote players: every
	// controller is local there (also one without a ULocalPlayer, which IsLocalController() does not count).
	const bool bStandalone = World->GetNetMode() == NM_Standalone;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (APlayerController* Controller = It->Get(); Controller && (bStandalone || Controller->IsLocalController())) Out.Add(Controller);
	}
}
