// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// UDirLabSubsystem: the presentation bus - one Dispatch* path per event (native listeners, then presenters and
// performers, then the Blueprint mirror), the deferred-command queue, presenters and the staging contract.
#include "DirLabSubsystem.h"

#include "DirLabConversation.h"
#include "DirLabCore.h"
#include "DirLabSettings.h"
#include "DirLabPresentation.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

namespace DirLabSubsystemPresentation
{
	/** The actor itself and its components that implement the performer seam. */
	void ForEachPerformer(AActor* Actor, TFunctionRef<void(UObject*)> Visit)
	{
		if (!IsValid(Actor)) return;
		if (Actor->Implements<UDirLabPerformer>()) Visit(Actor);
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (Component && Component->Implements<UDirLabPerformer>()) Visit(Component);
		}
	}
}

void UDirLabSubsystem::ForEachPresenter(TFunctionRef<void(UObject*)> Visit)
{
	Presenters.RemoveAll([](const TWeakObjectPtr<UObject>& P) { return !P.IsValid(); });
	for (const TWeakObjectPtr<UObject>& Presenter : TArray<TWeakObjectPtr<UObject>>(Presenters)) if (UObject* Object = Presenter.Get()) Visit(Object);
}

void UDirLabSubsystem::DispatchConversationStarted(UDirLabConversation* Conversation)
{
	FDirLabBroadcastScope Scope(this);
	OnConversationStarted.Broadcast(Conversation);
	ForEachPresenter([Conversation](UObject* P) { IDirLabPresenter::Execute_PresentConversationStarted(P, Conversation); });
	OnConversationStartedEvent.Broadcast(Conversation);
}

void UDirLabSubsystem::DispatchLineStarted(UDirLabConversation* Conversation, const FDirLabLineView& Line)
{
	using namespace DirLabSubsystemPresentation;
	FDirLabBroadcastScope Scope(this);
	OnLineStarted.Broadcast(Conversation, Line);
	ForEachPresenter([Conversation, &Line](UObject* P) { IDirLabPresenter::Execute_PresentLine(P, Conversation, Line); });
	ForEachPerformer(Line.SpeakerActor.Get(), [Conversation, &Line](UObject* P) { IDirLabPerformer::Execute_PerformLine(P, Conversation, Line); });
	if (Line.ListenerActor != Line.SpeakerActor)
	{
		ForEachPerformer(Line.ListenerActor.Get(), [Conversation, &Line](UObject* P) { IDirLabPerformer::Execute_ListenLine(P, Conversation, Line); });
	}
	OnLineStartedEvent.Broadcast(Conversation, Line);
}

void UDirLabSubsystem::DispatchLineEnded(UDirLabConversation* Conversation, const FDirLabLineView& Line, EDirLabLineEndReason Reason)
{
	using namespace DirLabSubsystemPresentation;
	FDirLabBroadcastScope Scope(this);
	const FName LineId = Line.LineId;
	OnLineEnded.Broadcast(Conversation, LineId, Reason);
	ForEachPresenter([Conversation, LineId, Reason](UObject* P) { IDirLabPresenter::Execute_PresentLineEnded(P, Conversation, LineId, Reason); });
	ForEachPerformer(Line.SpeakerActor.Get(), [Conversation, LineId, Reason](UObject* P) { IDirLabPerformer::Execute_StopPerformance(P, Conversation, LineId, Reason); });
	if (Line.ListenerActor != Line.SpeakerActor)
	{
		ForEachPerformer(Line.ListenerActor.Get(), [Conversation, LineId, Reason](UObject* P) { IDirLabPerformer::Execute_StopPerformance(P, Conversation, LineId, Reason); });
	}
	OnLineEndedEvent.Broadcast(Conversation, LineId, Reason);
}

void UDirLabSubsystem::DispatchChoiceStarted(UDirLabConversation* Conversation, const TArray<FDirLabLineView>& Options)
{
	FDirLabBroadcastScope Scope(this);
	OnChoiceStarted.Broadcast(Conversation, Options);
	FDirLabChoiceView View;
	if (Conversation && Conversation->GetChoiceView(View))
	{
		ForEachPresenter([&View](UObject* P) { IDirLabPresenter::Execute_PresentChoice(P, View); });
	}
	OnChoiceStartedEvent.Broadcast(Conversation, Options);
}

void UDirLabSubsystem::DispatchChoiceEnded(UDirLabConversation* Conversation, EDirLabChoiceEndReason Reason)
{
	FDirLabBroadcastScope Scope(this);
	OnChoiceEnded.Broadcast(Conversation, Reason);
	ForEachPresenter([Conversation, Reason](UObject* P) { IDirLabPresenter::Execute_PresentChoiceEnded(P, Conversation, Reason); });
	OnChoiceEndedEvent.Broadcast(Conversation, Reason);
}

void UDirLabSubsystem::DispatchConversationEnded(UDirLabConversation* Conversation, EDirLabEndReason Reason)
{
	FDirLabBroadcastScope Scope(this);
	OnConversationEnded.Broadcast(Conversation, Reason);
	ForEachPresenter([Conversation, Reason](UObject* P) { IDirLabPresenter::Execute_PresentConversationEnded(P, Conversation, Reason); });
	OnConversationEndedEvent.Broadcast(Conversation, Reason);
}

void UDirLabSubsystem::DispatchScriptEvent(FName Event, const FDirLabEventArgs& Args)
{
	FDirLabBroadcastScope Scope(this);
	if (IDirLabHost* CurrentHost = GetHost()) CurrentHost->OnScriptEvent(Event, Args);
	OnScriptEventEvent.Broadcast(Event, Args);
}

bool UDirLabSubsystem::RegisterPresenter(UObject* Presenter)
{
	if (!IsValid(Presenter) || !Presenter->Implements<UDirLabPresenter>()) return false;
	if (Presenters.Contains(Presenter)) return true;
	Presenters.Add(Presenter);
	// A presenter registered late is shown the choices already open; nobody could answer them otherwise.
	FDirLabBroadcastScope Scope(this);
	for (UDirLabConversation* Conversation : TArray<TObjectPtr<UDirLabConversation>>(Conversations))
	{
		FDirLabChoiceView View;
		if (Conversation && Conversation->GetChoiceView(View)) IDirLabPresenter::Execute_PresentChoice(Presenter, View);
	}
	return true;
}

void UDirLabSubsystem::UnregisterPresenter(UObject* Presenter)
{
	Presenters.Remove(Presenter);
}

void UDirLabSubsystem::NotifyStagingBegan(UDirLabConversation* Conversation, const FDirLabStagingRequest& Request, int32& OutStagingId)
{
	FDirLabStagingInfo& Info = ActiveStagings.AddDefaulted_GetRef();
	Info.StagingId = OutStagingId = ++LastStagingId;
	Info.Conversation = Conversation;
	Info.Profile = Conversation ? Conversation->GetRules().Profile : NAME_None;
	Info.Channel = Conversation ? Conversation->GetChannel() : NAME_None;
	Info.Request = Request;
	const FDirLabStagingInfo Copy = Info;  // a listener may stage or end another scene
	FDirLabBroadcastScope Scope(this);
	OnStagingBegan.Broadcast(Copy);
	OnStagingBeganEvent.Broadcast(Copy);
}

void UDirLabSubsystem::NotifyStagingEnded(int32 StagingId)
{
	const int32 Index = ActiveStagings.IndexOfByPredicate([StagingId](const FDirLabStagingInfo& Info) { return Info.StagingId == StagingId; });
	if (Index == INDEX_NONE) return;
	const FDirLabStagingInfo Info = ActiveStagings[Index];
	ActiveStagings.RemoveAt(Index);
	FDirLabBroadcastScope Scope(this);
	OnStagingEnded.Broadcast(Info);
	OnStagingEndedEvent.Broadcast(Info);
}

bool UDirLabSubsystem::IsActorStaged(const AActor* Actor) const
{
	if (!Actor) return false;
	for (const FDirLabStagingInfo& Info : ActiveStagings)
	{
		for (const TWeakObjectPtr<AActor>& Participant : Info.Request.Participants) if (Participant.Get() == Actor) return true;
		for (const TWeakObjectPtr<APlayerController>& Player : Info.Request.LocalPlayers)
		{
			if (const APlayerController* Controller = Player.Get(); Controller && (Controller == Actor || Controller->GetPawn() == Actor)) return true;
		}
	}
	return false;
}

TArray<AActor*> UDirLabSubsystem::GetStagedActors(const FDirLabStagingInfo& Staging)
{
	TArray<AActor*> Out;
	for (const TWeakObjectPtr<AActor>& Actor : Staging.Request.Participants) if (AActor* Live = Actor.Get()) Out.AddUnique(Live);
	return Out;
}

TArray<APlayerController*> UDirLabSubsystem::GetStagedLocalPlayers(const FDirLabStagingInfo& Staging)
{
	TArray<APlayerController*> Out;
	for (const TWeakObjectPtr<APlayerController>& Player : Staging.Request.LocalPlayers) if (APlayerController* Live = Player.Get()) Out.AddUnique(Live);
	return Out;
}

bool UDirLabSubsystem::IsLocalPlayerStaged(const APlayerController* Player) const
{
	return Player && ActiveStagings.ContainsByPredicate([Player](const FDirLabStagingInfo& Info)
	{
		return Info.Request.LocalPlayers.ContainsByPredicate([Player](const TWeakObjectPtr<APlayerController>& P) { return P.Get() == Player; });
	});
}

FDirLabBroadcastScope::FDirLabBroadcastScope(UDirLabSubsystem* InOwner)
	: Owner(InOwner)
{
	if (InOwner) InOwner->BeginBroadcast();
}

FDirLabBroadcastScope::~FDirLabBroadcastScope()
{
	if (UDirLabSubsystem* Subsystem = Owner.Get()) Subsystem->EndBroadcast();
}

void UDirLabSubsystem::RunOrDefer(TFunction<void()> Command)
{
	if (!Command) return;
	if (BroadcastDepth > 0) { DeferredCommands.Add(MoveTemp(Command)); return; }
	Command();
}

void UDirLabSubsystem::EndBroadcast()
{
	if (BroadcastDepth <= 0 || --BroadcastDepth > 0) return;
	// Commands run in call order, outside any broadcast; one that broadcasts defers its own listeners' commands again.
	for (int32 Guard = 0; !DeferredCommands.IsEmpty() && BroadcastDepth == 0 && Guard < 1000; ++Guard)
	{
		TFunction<void()> Command = MoveTemp(DeferredCommands[0]);
		DeferredCommands.RemoveAt(0);
		if (Command) Command();
	}
}

void UDirLabSubsystem::GetActiveLineViews(TArray<FDirLabLineView>& Out) const
{
	Out.Reset();
	for (const UDirLabConversation* Conversation : Conversations)
	{
		// The same rule as the line events: a line counts from OnLineStarted to OnLineEnded (a paused line too).
		if (Conversation && Conversation->IsLineActive()) Out.Add(Conversation->GetLineView());
	}
}
