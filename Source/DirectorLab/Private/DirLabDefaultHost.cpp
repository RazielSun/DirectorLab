// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDefaultHost.h"

#include "AIController.h"
#include "BrainComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "DirLabCore.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

namespace DirLabDefaultHostPrivate
{
	const TCHAR* PauseReason = TEXT("DirectorLab staging");

	/** Raises Object's hold count, changing it first when nobody holds it yet. Change returns false when the
	 *  object is already in the staged state by someone else's doing (then it is neither held nor ever restored). */
	template <typename TObject>
	bool Hold(TMap<TWeakObjectPtr<UObject>, int32>& Holds, TObject* Object, TFunctionRef<bool(TObject*)> Change)
	{
		if (!Object) return false;
		if (int32* Count = Holds.Find(Object)) { ++*Count; return true; }
		if (!Change(Object)) return false;
		Holds.Add(Object, 1);
		return true;
	}

	/** Lowers the hold count; at zero the object is restored. */
	template <typename TObject>
	void Unhold(TMap<TWeakObjectPtr<UObject>, int32>& Holds, TObject* Object, TFunctionRef<void(TObject*)> Restore)
	{
		if (!Object) return;
		int32* Count = Holds.Find(Object);
		if (!Count || --*Count > 0) return;
		Holds.Remove(Object);
		Restore(Object);
	}
}

TScriptInterface<IDirLabHost> UDirLabDefaultHost::AsInterface()
{
	TScriptInterface<IDirLabHost> Out;
	Out.SetObject(this);
	Out.SetInterface(this);
	return Out;
}

bool UDirLabDefaultHost::IsSpeakerAvailable(FName, const AActor* Actor) const
{
	return !Actor || (IsValid(Actor) && !Actor->IsActorBeingDestroyed());
}

void UDirLabDefaultHost::GetLocalPlayers(TArray<APlayerController*>& Out) const
{
	DirLabGetLocalPlayers(GetWorld(), Out);
}

AActor* UDirLabDefaultHost::GetListener() const
{
	TArray<APlayerController*> Local;
	GetLocalPlayers(Local);
	return Local.IsEmpty() ? nullptr : Local[0]->GetPawn();
}

bool UDirLabDefaultHost::ApplyStaging(const FDirLabStagingRequest& Request, FDirLabStagingHandle& OutHandle)
{
	using namespace DirLabDefaultHostPrivate;
	FApplied Entry;
	Entry.Id = NextId++;
	Entry.FadeOut = Request.FadeOut;
	UWorld* World = GetWorld();
	TArray<APlayerController*> Local;
	GetLocalPlayers(Local);
	// The players taking part in the scene; a request without them (built by hand) stages every local player.
	TArray<APlayerController*> Staged;
	for (const TWeakObjectPtr<APlayerController>& Player : Request.LocalPlayers) if (APlayerController* Controller = Player.Get(); Controller && Local.Contains(Controller)) Staged.AddUnique(Controller);
	if (Request.LocalPlayers.IsEmpty()) Staged = Local;
	for (APlayerController* Controller : Staged)
	{
		FPlayerEntry& Player = Entry.Players.AddDefaulted_GetRef();
		Player.Controller = Controller;
		if (Request.Input != EDirLabInputStage::Full) { Controller->SetIgnoreMoveInput(true); Player.bIgnoreMove = true; }
		if (Request.Input == EDirLabInputStage::None) { Controller->SetIgnoreLookInput(true); Player.bIgnoreLook = true; }
		if (Request.Hud != EDirLabHudStage::Full)
		{
			if (AHUD* Hud = Controller->GetHUD())
			{
				FHudState& State = HudStates.FindOrAdd(Controller);
				if (State.Hiders++ == 0) { State.bWasShown = Hud->bShowHUD; Hud->bShowHUD = false; }
				Player.bHidHud = true;
			}
		}
		if (Request.FadeIn > 0.0f && Controller->PlayerCameraManager)
		{
			Controller->PlayerCameraManager->StartCameraFade(1.0f, 0.0f, Request.FadeIn, FLinearColor::Black, false, false);
		}
	}
	// AI hold, invulnerability and hiding change the world for every player; in a networked world the default host
	// leaves them out (a networked game decides them in its own host, on the server).
	const bool bStandalone = World && World->GetNetMode() == NM_Standalone;
	if (!bStandalone && (Request.Ai == EDirLabAiStage::Hold || Request.bDamageOff || Request.bHideOthers || !Request.HideRoles.IsEmpty()) && !bNetworkSkipLogged)
	{
		bNetworkSkipLogged = true;
		UE_LOG(LogDirLab, Log, TEXT("DirectorLab default host: networked world, scene staging keeps to the local players (no AI hold, damage or hide)"));
	}
	auto IsParticipant = [&Request](const AActor* Actor)
	{
		return Request.Participants.ContainsByPredicate([Actor](const TWeakObjectPtr<AActor>& P) { return P.Get() == Actor; });
	};
	auto IsLocalPawn = [&Local](const AActor* Actor)
	{
		return Local.ContainsByPredicate([Actor](const APlayerController* Controller) { return Controller->GetPawn() == Actor; });
	};
	if (World && bStandalone)
	{
		if (Request.bDamageOff)
		{
			for (APlayerController* Controller : Staged)
			{
				APawn* Pawn = Controller->GetPawn();
				if (Hold<APawn>(DamageHolds, Pawn, [](APawn* P) { if (!P->CanBeDamaged()) return false; P->SetCanBeDamaged(false); return true; })) Entry.InvulnerablePawns.Add(Pawn);
			}
		}
		if (Request.Ai == EDirLabAiStage::Hold)
		{
			for (TActorIterator<AAIController> It(World); It; ++It)
			{
				AAIController* Ai = *It;
				if (!Ai->GetBrainComponent() || IsParticipant(Ai->GetPawn())) continue;
				if (Hold<AAIController>(AiHolds, Ai, [](AAIController* A)
				{
					UBrainComponent* Brain = A->GetBrainComponent();
					if (Brain->IsPaused()) return false;
					Brain->PauseLogic(PauseReason);
					return true;
				})) Entry.PausedAi.Add(Ai);
			}
		}
		auto Hide = [this, &Entry](AActor* Actor)
		{
			if (Entry.Hidden.Contains(Actor)) return;
			if (Hold<AActor>(HideHolds, Actor, [](AActor* A) { if (A->IsHidden()) return false; A->SetActorHiddenInGame(true); return true; })) Entry.Hidden.Add(Actor);
		};
		if (Request.bHideOthers)
		{
			for (TActorIterator<APawn> It(World); It; ++It) if (!IsLocalPawn(*It) && !IsParticipant(*It)) Hide(*It);
		}
		for (const FName Role : Request.HideRoles)
		{
			if (const TWeakObjectPtr<AActor>* Actor = Request.RoleActors.Find(Role)) Hide(Actor->Get());
		}
	}
	OutHandle.Id = Entry.Id;
	Applied.Add(MoveTemp(Entry));
	return true;
}

void UDirLabDefaultHost::ReleaseStaging(FDirLabStagingHandle Handle)
{
	using namespace DirLabDefaultHostPrivate;
	const int32 Index = Applied.IndexOfByPredicate([&Handle](const FApplied& E) { return E.Id == Handle.Id; });
	if (Index == INDEX_NONE) return;
	const FApplied Entry = MoveTemp(Applied[Index]);
	Applied.RemoveAt(Index);
	for (const FPlayerEntry& Player : Entry.Players)
	{
		APlayerController* Controller = Player.Controller.Get();
		if (!Controller) continue;
		if (Player.bIgnoreMove) Controller->SetIgnoreMoveInput(false);
		if (Player.bIgnoreLook) Controller->SetIgnoreLookInput(false);
		if (Player.bHidHud)
		{
			FHudState* State = HudStates.Find(Controller);
			if (State && --State->Hiders == 0)
			{
				if (AHUD* Hud = Controller->GetHUD()) Hud->bShowHUD = State->bWasShown;
				HudStates.Remove(Controller);
			}
		}
		if (Entry.FadeOut > 0.0f && Controller->PlayerCameraManager)
		{
			Controller->PlayerCameraManager->StartCameraFade(1.0f, 0.0f, Entry.FadeOut, FLinearColor::Black, false, false);
		}
	}
	// Each object comes back only when the last scene holding it lets go, in whatever order the scenes end.
	for (const TWeakObjectPtr<APawn>& Pawn : Entry.InvulnerablePawns) Unhold<APawn>(DamageHolds, Pawn.Get(), [](APawn* P) { P->SetCanBeDamaged(true); });
	for (const TWeakObjectPtr<AAIController>& Ai : Entry.PausedAi)
	{
		Unhold<AAIController>(AiHolds, Ai.Get(), [](AAIController* A) { if (UBrainComponent* Brain = A->GetBrainComponent()) Brain->ResumeLogic(PauseReason); });
	}
	for (const TWeakObjectPtr<AActor>& Actor : Entry.Hidden) Unhold<AActor>(HideHolds, Actor.Get(), [](AActor* A) { A->SetActorHiddenInGame(false); });
	// Holds of objects that are gone.
	auto Prune = [](TMap<TWeakObjectPtr<UObject>, int32>& Holds) { for (auto It = Holds.CreateIterator(); It; ++It) if (!It->Key.IsValid()) It.RemoveCurrent(); };
	Prune(DamageHolds);
	Prune(AiHolds);
	Prune(HideHolds);
}
