// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabConversation.h"

#include "DirLabCore.h"
#include "DirLabScriptAsset.h"
#include "DirLabSubsystem.h"
#include "DirLabHost.h"
#include "DirLabSequenceDriver.h"
#include "DirLabSettings.h"
#include "DirLabVoiceBackend.h"
#include "DirLabVoicePlayer.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "LevelSequence.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"

namespace FDirLabConversationPrivate
{
	int32 VisibleCharacterCount(const FString& Text)
	{
		int32 Count = 0;
		bool bMarkup = false;
		for (TCHAR Character : Text)
		{
			if (Character == TEXT('<')) { bMarkup = true; continue; }
			if (Character == TEXT('>') && bMarkup) { bMarkup = false; continue; }
			if (!bMarkup) ++Count;
		}
		return Count;
	}
}

using namespace FDirLabConversationPrivate;

void UDirLabConversation::Initialize(UDirLabSubsystem* InOwner, UDirLabScriptAsset* InAsset, FName Node)
{
	Owner = InOwner;
	SourceAsset = InAsset;
	Snapshot = InAsset ? InAsset->GetCompiledSnapshot() : nullptr;
	const FDirLabScript* Script = Snapshot ? &Snapshot->Script : nullptr;
	ProgramCounter = Script ? Script->FindNode(Node) : INDEX_NONE;
	EntryPc = ProgramCounter;
	NodeIndex = Script ? Script->Nodes.IndexOfByPredicate([Node](const FDirLabNodeEntry& Entry) { return Node.IsNone() || Entry.Title == Node; }) : INDEX_NONE;
	State = ProgramCounter == INDEX_NONE ? EDirLabConversationState::Finished : EDirLabConversationState::Loading;
}

void UDirLabConversation::InitializeForTest(UDirLabSubsystem* InOwner, const FDirLabScript& InScript, FName Node)
{
	Owner = InOwner;
	SourceAsset = nullptr;
	TSharedRef<FDirLabCompiledScript> TestSnapshot = MakeShared<FDirLabCompiledScript>();
	TestSnapshot->Script = InScript;
	DirLabCollectRoles(TestSnapshot->Script, TestSnapshot->EnvironmentRoles);
	Snapshot = TestSnapshot;
	ProgramCounter = Snapshot->Script.FindNode(Node);
	EntryPc = ProgramCounter;
	NodeIndex = Snapshot->Script.Nodes.IndexOfByPredicate([Node](const FDirLabNodeEntry& Entry) { return Node.IsNone() || Entry.Title == Node; });
	State = ProgramCounter == INDEX_NONE ? EDirLabConversationState::Finished : EDirLabConversationState::Loading;
}

void UDirLabConversation::SetRuleContext(const FDirLabRuleId& InRuleId, const FDirLabTriggerRequest& InRequest, FName InPrimarySpeaker, FName InChannel)
{
	RuleId = InRuleId;
	Request = InRequest;
	PrimarySpeaker = InPrimarySpeaker;
	PrimarySpeakerId = InPrimarySpeaker.IsNone() ? NAME_None : ResolveSpeakerId(InPrimarySpeaker);
	Channel = InChannel;
}

const FDirLabRuleHeaders& UDirLabConversation::GetRules() const
{
	static const FDirLabRuleHeaders Empty;
	return Snapshot && Snapshot->Script.Nodes.IsValidIndex(NodeIndex) ? Snapshot->Script.Nodes[NodeIndex].Rules : Empty;
}

void UDirLabConversation::Start()
{
	if (State != EDirLabConversationState::Loading || bStartRequested) return;
	bStartRequested = true;
	bool bNeedsHost = !Request.Roles.IsEmpty();
	if (!GetRules().Profile.IsNone())
	{
		FDirLabStagingRequest RequestedStaging;
		if (!Owner || !Owner->ResolveStagingRequest(GetRules(), Request, RequestedStaging)) { FinishError(TEXT("unknown profile ") + GetRules().Profile.ToString()); return; }
		bNeedsHost |= !RequestedStaging.IsDefault();
	}
	for (int32 Index = ProgramCounter; Snapshot && Snapshot->Script.Steps.IsValidIndex(Index); ++Index)
	{
		const FDirLabStep& Step = Snapshot->Script.Steps[Index];
		bNeedsHost |= Step.Type == EDirLabStepType::Event;
		if (Step.Type == EDirLabStepType::End) break;
	}
	if (bNeedsHost && (!Owner || !Owner->GetHost())) { FinishError(TEXT("no host registered (roles, staging or <<event>> need one)")); return; }
	AttachRoleDelegates();
	VoicePlayer = NewObject<UDirLabVoicePlayer>(this);
	if (TestVoiceBackend) VoicePlayer->Initialize(TestVoiceBackend);
	else VoicePlayer->TakeBackend(MakeDirLabAudioComponentBackend(Owner));
	StartTime = Owner ? Owner->GetNow() : 0.0;
	// This scene's own assets load now and stay loaded until it ends: the voice of its lines in the current
	// culture, and its shots (the conversation waits in Loading until they are resident, instead of hitching mid-scene).
	TArray<TSoftObjectPtr<ULevelSequence>> Sequences;
	CollectNodeAssets(Sequences, PinnedVoiceLines);
	if (Owner && SourceAsset)
	{
		Owner->PreloadVoiceAsset(SourceAsset, PinnedVoiceLines);
		bVoicePinned = true;
	}
	TArray<FSoftObjectPath> ToLoad;
	for (const TSoftObjectPtr<ULevelSequence>& Ref : Sequences)
	{
		if (ULevelSequence* Resident = Ref.Get()) HeldSequences.AddUnique(Resident);
		// A package that does not exist is not waited for: its <<sequence>> ends the scene with an Error that names it.
		else if (FPackageName::DoesPackageExist(Ref.ToSoftObjectPath().GetLongPackageName())) ToLoad.AddUnique(Ref.ToSoftObjectPath());
	}
	if (!ToLoad.IsEmpty())
	{
		PreloadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(ToLoad, FStreamableDelegate(), FStreamableManager::AsyncLoadHighPriority);
		if (PreloadHandle && !PreloadHandle->HasLoadCompleted() && !PreloadHandle->WasCanceled()) return;  // Advance continues
		TakePreloaded();
	}
	BeginAfterLoad();
}

void UDirLabConversation::TakePreloaded()
{
	if (!PreloadHandle) return;
	TArray<UObject*> Loaded;
	PreloadHandle->GetLoadedAssets(Loaded);
	for (UObject* Object : Loaded) if (ULevelSequence* Sequence = Cast<ULevelSequence>(Object)) HeldSequences.AddUnique(Sequence);
	PreloadHandle->ReleaseHandle();
	PreloadHandle.Reset();
}

void UDirLabConversation::BeginAfterLoad()
{
	if (bFinished || State != EDirLabConversationState::Loading) return;
	const double Delay = GetRules().Delay;
	if (Delay > 0.0)
	{
		State = EDirLabConversationState::Delayed;
		DelayRemaining = static_cast<float>(Delay);
		DelayElapsed = 0.0f;
		return;
	}
	if (!EnterRunning()) { FinishError(TEXT("staging refused by the host")); return; }
	AnnounceStarted();
	RunUntilBlocked();
}

void UDirLabConversation::CollectNodeAssets(TArray<TSoftObjectPtr<ULevelSequence>>& OutSequences, TArray<FName>& OutLines) const
{
	OutSequences.Reset();
	OutLines.Reset();
	if (!Snapshot || !Snapshot->Script.Nodes.IsValidIndex(NodeIndex)) return;
	const FDirLabScript& Script = Snapshot->Script;
	const int32 End = Script.Nodes.IsValidIndex(NodeIndex + 1) ? Script.Nodes[NodeIndex + 1].FirstStep : Script.Steps.Num();
	for (int32 Index = Script.Nodes[NodeIndex].FirstStep; Index < End && Script.Steps.IsValidIndex(Index); ++Index)
	{
		const FDirLabStep& Step = Script.Steps[Index];
		if (Step.Type == EDirLabStepType::Line && Script.Lines.IsValidIndex(Step.Index)) OutLines.AddUnique(Script.Lines[Step.Index].Id);
		if (Step.Type != EDirLabStepType::Command || Step.Name != TEXT("sequence")) continue;
		bool bInTable = false;
		const FString* PathText = Step.Args.Find(TEXT("0"));
		const TSoftObjectPtr<ULevelSequence> Ref = PathText ? ResolveSequenceRef(*PathText, bInTable) : TSoftObjectPtr<ULevelSequence>();
		if (!Ref.IsNull()) OutSequences.AddUnique(Ref);
	}
}

TSoftObjectPtr<ULevelSequence> UDirLabConversation::ResolveSequenceRef(const FString& PathText, bool& bOutInTable) const
{
	bOutInTable = false;
	if (Snapshot)
	{
		// The text as written never changes; the table's soft references are fixed up by renames and redirected by the cook.
		if (const TSoftObjectPtr<ULevelSequence>* ByText = Snapshot->SequenceRefs.Find(PathText)) { bOutInTable = true; return *ByText; }
		if (const TSoftObjectPtr<ULevelSequence>* ByPath = Snapshot->Sequences.Find(FSoftObjectPath(PathText))) { bOutInTable = true; return *ByPath; }
	}
	return TSoftObjectPtr<ULevelSequence>(FSoftObjectPath(PathText));
}

void UDirLabConversation::ReleaseSceneAssets()
{
	if (PreloadHandle)
	{
		PreloadHandle->CancelHandle();
		PreloadHandle.Reset();
	}
	HeldSequences.Reset();
	if (bVoicePinned && Owner && SourceAsset) Owner->ReleaseVoiceAsset(SourceAsset, PinnedVoiceLines);
	bVoicePinned = false;
}

void UDirLabConversation::MarkCommitted()
{
	if (bCommitted) return;
	bCommitted = true;
	if (Owner && Owner->GetDirector()) Owner->GetDirector()->CommitConversation(this);
}

void UDirLabConversation::FinishError(const FString& Cause)
{
	if (bFinished) return;
	ErrorCause = Cause;
	Finish(EDirLabEndReason::Error);
}

bool UDirLabConversation::HasPendingConsequences() const
{
	if (bFinished || !bCommitted || !Snapshot) return false;
	const FDirLabScript& Script = Snapshot->Script;
	// The node the program counter is in now (a <<jump>> may have moved it to another node).
	int32 Node = INDEX_NONE;
	for (int32 Index = 0; Index < Script.Nodes.Num(); ++Index) if (Script.Nodes[Index].FirstStep <= ProgramCounter) Node = Index;
	if (!Script.Nodes.IsValidIndex(Node)) return false;
	const int32 First = Script.Nodes[Node].FirstStep;
	const int32 End = Script.Nodes.IsValidIndex(Node + 1) ? Script.Nodes[Node + 1].FirstStep : Script.Steps.Num();
	for (int32 Index = ProgramCounter; Index < End && Script.Steps.IsValidIndex(Index); ++Index)
	{
		const FDirLabStep& Step = Script.Steps[Index];
		if (Step.Type == EDirLabStepType::Set || Step.Type == EDirLabStepType::Event) return true;
		if (Step.Type == EDirLabStepType::Jump && (Step.Index < First || Step.Index >= End)) return true;
	}
	return false;
}

void UDirLabConversation::AnnounceStarted()
{
	if (bStartAnnounced || bFinished) return;
	bStartAnnounced = true;
	FDirLabBroadcastScope Scope(Owner);
	if (Owner) Owner->DispatchConversationStarted(this);
}

bool UDirLabConversation::EnterRunning()
{
	State = EDirLabConversationState::Running;
	if (!Owner) return true;
	if (!bStagingAcquired)
	{
		if (!Owner->ResolveStagingRequest(GetRules(), Request, StagingRequest)) return false;
		if (!StagingRequest.IsDefault())
		{
			IDirLabHost* Host = Owner->GetHost();
			if (!Host || !Host->ApplyStaging(StagingRequest, StagingHandle)) return false;
			// The handle belongs to this host; a host registered later never sees it.
			StagingHostObject = Owner->GetHostObject();
			StagingHostInterface = Host;
			bStagingAcquired = true;
			// Bridges learn that this scene is staged (and for whom) before it starts.
			Owner->NotifyStagingBegan(this, StagingRequest, StagingId);
		}
	}
	return true;
}

bool UDirLabConversation::Evaluate(const FNodeLangExpr& Expression) const
{
	// No condition written: true. A written condition that cannot run is false (the subsystem reports it).
	if (!Expression.IsSet()) return true;
	if (!Owner) return false;
	FNodeLangExprValue Value;
	int32 ErrorOffset = INDEX_NONE;
	return Owner->EvaluateExpression(Expression, Snapshot ? Snapshot->EnvironmentRoles : TConstArrayView<FName>(),
		&Request, RuleId, Value, ErrorOffset) == ENodeLangEvalStatus::Ok
		&& Value.Type == ENodeLangExprType::Bool && Value.B;
}

FName UDirLabConversation::ResolveSpeakerId(FName SpeakerName) const
{
	const FName* Bound = Request.RoleSpeakerIds.Find(SpeakerName);
	return Bound ? *Bound : SpeakerName;
}

bool UDirLabConversation::CheckSpeaker(FName SpeakerName)
{
	if (!Owner || SpeakerName.IsNone()) return true;
	const TWeakObjectPtr<AActor>* Actor = Request.Roles.Find(SpeakerName);
	// A role bound to an actor that is gone (destroyed, unloaded) is unavailable; only a speaker that never had an
	// actor (radio, narration) is asked as actor-less.
	const bool bBoundAndGone = Actor && !Actor->IsValid();
	if (!bBoundAndGone && Owner->IsSpeakerAvailable(ResolveSpeakerId(SpeakerName), Actor ? Actor->Get() : nullptr)) return true;
	if (GetRules().SpeakerLost == EDirLabSpeakerLost::End) Finish(EDirLabEndReason::SpeakerLost);
	return false;
}

FText UDirLabConversation::SubstituteFacts(const FText& Text) const
{
	// {name} shows the global fact `name`; unknown names and unmatched braces stay literal.
	const FString Source = Text.ToString();
	int32 Open = INDEX_NONE;
	if (!Owner || !Source.FindChar(TEXT('{'), Open)) return Text;
	const FDirLabDirectorConfig* Config = Owner->GetDirectorConfig();
	UDirLabFactStore* Facts = Owner->GetFactStore();
	FString Result;
	Result.Reserve(Source.Len() + 16);
	int32 At = 0;
	bool bChanged = false;
	while (At < Source.Len())
	{
		const int32 Close = Source[At] == TEXT('{') ? Source.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1) : INDEX_NONE;
		const FName Key = Close != INDEX_NONE ? FName(*Source.Mid(At + 1, Close - At - 1).TrimStartAndEnd()) : NAME_None;
		const FDirLabFactDef* Definition = Config && !Key.IsNone() ? Config->FindFact(Key) : nullptr;
		if (!Definition)
		{
			Result.AppendChar(Source[At++]);
			continue;
		}
		// An unset fact shows its type zero, as expressions read it.
		const FDirLabFact* Fact = Facts ? Facts->Find(Key, NAME_None) : nullptr;
		FDirLabFactValue Zero;
		Zero.Kind = Definition->Type == EDirLabFactType::Bool ? EDirLabFactKind::Bool
			: Definition->Type == EDirLabFactType::Number ? EDirLabFactKind::Number : EDirLabFactKind::String;
		const FDirLabFactValue& Fv = Fact ? Fact->Value : Zero;
		FString Value;
		switch (Fv.Kind)
		{
		case EDirLabFactKind::Bool: Value = Fv.bBool ? TEXT("true") : TEXT("false"); break;
		case EDirLabFactKind::Number:
		{
			// The current culture's digits and separators (1,500 / 1 500 / 1.5 / 1,5), at most 3 decimals.
			FNumberFormattingOptions Format;
			Format.SetMaximumFractionalDigits(3);
			Value = FText::AsNumber(Fv.Number, &Format).ToString();
			break;
		}
		default: Value = Fv.String; break;
		}
		Result += Value;
		At = Close + 1;
		bChanged = true;
	}
	return bChanged ? FText::AsCultureInvariant(Result) : Text;
}

void UDirLabConversation::PresentLine(int32 LineIndex, bool bReplay)
{
	if (!Snapshot || !Snapshot->Script.Lines.IsValidIndex(LineIndex)) { FinishError(FString::Printf(TEXT("line %d does not exist"), LineIndex)); return; }
	const FDirLabLine& Line = Snapshot->Script.Lines[LineIndex];
	LineView = FDirLabLineView();
	LineView.LineId = Line.Id;
	LineView.Speaker = Line.Speaker;
	LineView.SpeakerDisplay = Line.Speaker.IsNone() ? FText::GetEmpty() : FText::FromName(Line.Speaker);
	if (const FDirLabSpeakerDef* Speaker = Owner && Owner->GetDirectorConfig() ? Owner->GetDirectorConfig()->FindSpeaker(ResolveSpeakerId(Line.Speaker)) : nullptr)
	{
		LineView.SpeakerIcon = Speaker->Icon;
		LineView.bRadio = Speaker->bRadio;
		if (const FText* Localized = Owner->FindSpeakerDisplay(Speaker->Name)) LineView.SpeakerDisplay = *Localized;
		else if (!Speaker->Display.IsEmpty()) LineView.SpeakerDisplay = FText::FromString(Speaker->Display);
		LineView.SpeakerColor = FLinearColor(Speaker->Color);
	}
	if (const FDirLabChannelDef* ChannelDef = Owner && Owner->GetDirectorConfig() ? Owner->GetDirectorConfig()->FindChannel(Channel) : nullptr)
	{
		LineView.bRadio |= ChannelDef->Kind == EDirLabChannelKind::Radio;
	}
	LineView.Category = Snapshot->Script.Nodes.IsValidIndex(NodeIndex) ? Snapshot->Script.Nodes[NodeIndex].Rules.Category : NAME_None;
	LineView.Text = SubstituteFacts(Snapshot->GetLineText(Line));
	LineView.Tags = Line.Tags;
	CurrentLineIndex = LineIndex;
	if (const TWeakObjectPtr<AActor>* Actor = Request.Roles.Find(Line.Speaker)) LineView.SpeakerActor = *Actor;
	// The listener: `[to=Role]`, else the previous other speaker, else the host's listener.
	if (const FString* To = Line.Tags.Find(TEXT("to")); To && !To->IsEmpty()) LineView.Listener = FName(**To);
	else if (!PreviousSpeaker.IsNone() && PreviousSpeaker != Line.Speaker) LineView.Listener = PreviousSpeaker;
	if (const TWeakObjectPtr<AActor>* ListenerActor = Request.Roles.Find(LineView.Listener)) LineView.ListenerActor = *ListenerActor;
	else if (LineView.Listener.IsNone() && Owner && Owner->GetHost()) LineView.ListenerActor = Owner->GetHost()->GetListener();
	if (!Line.Speaker.IsNone()) PreviousSpeaker = Line.Speaker;
	const FDirLabLineTiming Timing = Owner ? Owner->GetLineTiming() : FDirLabLineTiming();
	LineView.Duration = FMath::Max(Timing.MinLineSeconds, VisibleCharacterCount(LineView.Text.ToString()) * Timing.SecondsPerCharacter) + Timing.LinePadding;
	if (!bReplay) ShownLines.Add(Line.Id);  // a line replayed after an interruption was already shown
	State = EDirLabConversationState::Line;
	bLineActive = true;
	LastLineView = LineView;
	const uint32 Serial = ++LineSerial;
	{
		// A listener that skips or stops this line from OnLineStarted must not leave later listeners with a stale
		// event: its command runs when every listener has heard the start (the end of this scope).
		FDirLabBroadcastScope Scope(Owner);
		if (Owner) Owner->DispatchLineStarted(this, LineView);
	}
	if (bFinished || !bLineActive || LineSerial != Serial) return;
	BeginVoiceLine();
}

void UDirLabConversation::BeginVoiceLine()
{
	if (!VoicePlayer) return;
	if (!bTestVoiceConfigured && !SourceAsset) return;
	TSoftObjectPtr<USoundWave> Sound;
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	// VoiceRoot is where the importer looks for files; playback depends only on bVoiceEnabled and the asset.
	bool bEnabled = Settings->bVoiceEnabled;
	float Padding = Settings->VoicePadding;
	if (bTestVoiceConfigured)
	{
		Sound = TestVoiceSound;
		bEnabled = bTestVoiceEnabled;
		Padding = TestVoicePadding;
	}
	else if (SourceAsset)
	{
		// The current culture's parents too (ru-RU -> ru), in the engine's priority order (the same pick as the preload).
		if (const FDirLabVoiceEntry* Entry = UDirLabSubsystem::FindVoiceEntry(*SourceAsset, LineView.LineId)) Sound = Entry->Sound;
	}
	// A speaker bound to an actor is positional; without its actor it gets no voice (never 2D at full volume).
	const bool bPositional = !LineView.bRadio && Request.Roles.Contains(LineView.Speaker);
	VoicePlayer->BeginLine(Sound, LineView.SpeakerActor.Get(), LineView.bRadio, Channel, Padding, bEnabled, bPositional,
		[WeakThis = TWeakObjectPtr<UDirLabConversation>(this)]()
		{
			if (UDirLabConversation* Self = WeakThis.Get(); Self && Self->bLineActive && !Self->bFinished) Self->FinishLine();
		},
		[WeakThis = TWeakObjectPtr<UDirLabConversation>(this)](FName Cause)
		{
			if (UDirLabConversation* Self = WeakThis.Get()) Self->VoiceFallback(Cause);
		});
}

void UDirLabConversation::VoiceFallback(FName Cause)
{
	if (Owner && Owner->GetDirector()) Owner->GetDirector()->TraceVoiceFallback(RuleId, Cause);
}

bool UDirLabConversation::ExecuteLine(const FDirLabStep& Step)
{
	if (bHeld && !bSkipping)
	{
		// Hold applies at the line boundary (a skip passes it); the program counter still points at this line.
		PauseCauses |= EDirLabPauseCause::Hold;
		StateBeforePause = EDirLabConversationState::Running;
		State = EDirLabConversationState::Paused;
		return false;
	}
	// An unavailable speaker ends the conversation only with speaker_lost: end; otherwise the line still plays.
	if (Snapshot->Script.Lines.IsValidIndex(Step.Index) && !CheckSpeaker(Snapshot->Script.Lines[Step.Index].Speaker) && IsFinished()) return false;
	// The first line (presented, or passed over by a skip) is the moment the scene happened.
	MarkCommitted();
	++ProgramCounter;
	if (PendingVariant != INDEX_NONE)
	{
		if (Owner && Owner->GetDirector()) Owner->GetDirector()->CommitVariant(RuleId, GetRules(), PendingVariant);
		PendingVariant = INDEX_NONE;
	}
	if (bSkipping)
	{
		// Skip fast-forward: the line counts as shown (for `seen`/once-per-line logic) but is never presented.
		if (Snapshot->Script.Lines.IsValidIndex(Step.Index)) ShownLines.Add(Snapshot->Script.Lines[Step.Index].Id);
		return true;
	}
	PresentLine(Step.Index);
	return false;
}

bool UDirLabConversation::ExecuteVariantSelect(const FDirLabStep& Step)
{
	const TConstArrayView<FDirLabVariant> Variants = MakeArrayView(Snapshot->Script.Variants).Mid(Step.Index, Step.Count);
	UDirLabDirector* Director = Owner ? Owner->GetDirector() : nullptr;
	const int32 Picked = Variants.IsEmpty() ? INDEX_NONE : (Director ? Director->PickVariant(RuleId, GetRules(), Variants) : 0);
	if (Picked == INDEX_NONE) { FinishError(TEXT("variant select has no variant")); return false; }
	PendingVariant = Director ? Picked : INDEX_NONE;
	ProgramCounter = Variants[Picked].TargetStep;
	return true;
}

void UDirLabConversation::ExecuteSet(const FDirLabStep& Step)
{
	if (Owner)
	{
		FNodeLangExprValue Value;
		int32 ErrorOffset = INDEX_NONE;
		FString Error, Text;
		const ENodeLangEvalStatus Status = Owner->EvaluateExpression(Step.Expression, Snapshot->EnvironmentRoles, &Request, RuleId, Value, ErrorOffset, &Text);
		if (Status != ENodeLangEvalStatus::Ok) Error = FString::Printf(TEXT("expression failed (status %d)"), static_cast<int32>(Status));
		else Owner->SetExpressionFact(Step.Name, Step.Expression, Value, Error, &Text);
		// A failed <<set>> is not silent; the script goes on (the fact keeps its value).
		if (!Error.IsEmpty())
		{
			UE_LOG(LogDirLab, Warning, TEXT("DirectorLab: %s step %d: <<set $%s>> failed: %s"),
				RuleId.IsValid() ? *RuleId.ToString() : *GetNameSafe(SourceAsset), ProgramCounter, *Step.Name.ToString(), *Error);
		}
	}
	++ProgramCounter;
}

bool UDirLabConversation::ExecuteChoice(const FDirLabStep& Step)
{
	VisibleOptions.Reset();
	if (Step.Index < 0 || Step.Count < 0 || static_cast<int64>(Step.Index) + Step.Count > Snapshot->Script.Options.Num())
	{
		FinishError(FString::Printf(TEXT("choice at step %d indexes options %d..%d of %d"), ProgramCounter, Step.Index, Step.Index + Step.Count, Snapshot->Script.Options.Num()));
		return false;
	}
	for (int32 Index = 0; Index < Step.Count; ++Index) if (Evaluate(Snapshot->Script.Options[Step.Index + Index].Condition)) VisibleOptions.Add(Step.Index + Index);
	if (VisibleOptions.IsEmpty()) { ProgramCounter = Step.Exit; return true; }
	ChoiceStep = ProgramCounter;
	State = EDirLabConversationState::Choice;
	AnnounceChoice();
	return false;
}

void UDirLabConversation::AnnounceChoice()
{
	if (State != EDirLabConversationState::Choice) return;
	MarkCommitted();
	bChoiceOpen = true;
	++ChoiceSerial;
	// `-> Text [default timeout=10]` - the option chosen when the player does not choose in time.
	ChoiceElapsed = 0.0f;
	ChoiceTimeout = 0.0f;
	bChoiceTimeoutHeld = false;
	DefaultOptionId = NAME_None;
	for (const int32 OptionIndex : VisibleOptions)
	{
		const int32 LineIndex = Snapshot && Snapshot->Script.Options.IsValidIndex(OptionIndex) ? Snapshot->Script.Options[OptionIndex].LineIndex : INDEX_NONE;
		if (!Snapshot || !Snapshot->Script.Lines.IsValidIndex(LineIndex)) continue;
		const FDirLabLine& Line = Snapshot->Script.Lines[LineIndex];
		bool bDefault = Line.Tags.Contains(TEXT("default"));
		for (const TPair<FName, FString>& Tag : Line.Tags) bDefault |= Tag.Value == TEXT("default") && Tag.Key.ToString().IsNumeric();
		if (!bDefault) continue;
		DefaultOptionId = Line.Id;
		if (const FString* Timeout = Line.Tags.Find(TEXT("timeout"))) ChoiceTimeout = FMath::Max(0.0f, FCString::Atof(**Timeout));
		break;
	}
	if (!Owner) return;
	// The host/UI learns that a choice is open and what it offers (no polling of GetVisibleOptions needed).
	TArray<FDirLabLineView> Options;
	GetVisibleOptions(Options);
	{
		FDirLabBroadcastScope Scope(Owner);
		Owner->DispatchChoiceStarted(this, Options);
	}
}

void UDirLabConversation::EndChoice(EDirLabChoiceEndReason Reason)
{
	if (!bChoiceOpen) return;
	bChoiceOpen = false;
	FDirLabBroadcastScope Scope(Owner);
	if (Owner) Owner->DispatchChoiceEnded(this, Reason);
}

bool UDirLabConversation::RunShot(ULevelSequence* Sequence, FName From, FName To, bool bSeekOnly)
{
	if (SequenceDriver && SequenceDriver->IsFor(Sequence))
	{
		// The next segment of the same sequence continues in the same player and actor.
		return bSeekOnly ? SequenceDriver->SeekSegmentEnd(From, To) : SequenceDriver->PlaySegment(From, To);
	}
	TMap<FName, AActor*> Roles;
	for (const TPair<FName, TWeakObjectPtr<AActor>>& Pair : Request.Roles) Roles.Add(Pair.Key, Pair.Value.Get());
	// Another asset: the previous shot stops (no orphaned player or actor); its saved gameplay camera passes on.
	UDirLabSequenceDriver* Previous = SequenceDriver;
	SequenceDriver = NewObject<UDirLabSequenceDriver>(this);
	++SequenceDriversCreated;
	if (Previous)
	{
		SequenceDriver->InheritViewTarget(*Previous);
		Previous->StopAndRestore(/*bRestoreCamera*/ false);
	}
	SequenceDriver->OnFinished.BindUObject(this, &UDirLabConversation::HandleSequenceFinished);
	SequenceDriver->SetReturnBlend(StagingRequest.BlendOut);
	if (!SequenceDriver->Start(Sequence, Roles, FTransform(Request.OriginRotation, Request.Origin), From, To)) return false;
	if (bSeekOnly) SequenceDriver->SkipToEnd();
	if (IsSuspended()) SequenceDriver->Pause();
	return true;
}

bool UDirLabConversation::ExecuteCommand(const FDirLabStep& Step)
{
	++ProgramCounter;
	// <<event>> compiles to EDirLabStepType::Event (ExecuteStep), never to a command.
	if (Step.Name == TEXT("sequence"))
	{
		const FString* PathText = Step.Args.Find(TEXT("0"));
		const FString* From = Step.Args.Find(TEXT("marker"));
		const FString* To = Step.Args.Find(TEXT("to"));
		// Through the script's sequence table (soft references follow renames and the cook), then the path as written.
		// Normally resident (the scene loaded its shots before it started); a synchronous load is only the fallback.
		bool bInTable = false;
		const TSoftObjectPtr<ULevelSequence> Ref = PathText ? ResolveSequenceRef(*PathText, bInTable) : TSoftObjectPtr<ULevelSequence>();
		if (PathText && SourceAsset && !bInTable)
		{
			UE_LOG(LogDirLab, Warning, TEXT("DirectorLab: %s: sequence %s is not in the script's sequence table (reimport the script); using the path as written"),
				*GetNameSafe(SourceAsset), **PathText);
		}
		ULevelSequence* Sequence = Ref.Get();
		if (!Sequence && !Ref.IsNull())
		{
			UE_LOG(LogDirLab, Verbose, TEXT("DirectorLab: sequence %s was not preloaded; loading synchronously"), *Ref.ToString());
			Sequence = Ref.LoadSynchronous();
		}
		if (bSkipping)
		{
			// A skipped shot is not played, but its end is put on screen, so whatever the fast-forward stops at (a
			// choice) shows over the last shot the script reached, not over the one the player skipped from.
			if (Sequence && From && To) RunShot(Sequence, FName(**From), FName(**To), /*bSeekOnly*/ true);
			return true;
		}
		const FString Shot = FString::Printf(TEXT("<<sequence %s marker=%s to=%s>>"), PathText ? **PathText : TEXT("?"), From ? **From : TEXT("?"), To ? **To : TEXT("?"));
		if (!Sequence) { FinishError(Shot + TEXT(": the sequence does not load (") + Ref.ToString() + TEXT(")")); return false; }
		if (!From || !To) { FinishError(Shot + TEXT(": marker= and to= are required")); return false; }
		if (!RunShot(Sequence, FName(**From), FName(**To), /*bSeekOnly*/ false)) { FinishError(Shot + TEXT(": the markers are missing or out of order")); return false; }
		if (Step.Args.FindRef(TEXT("wait")).ToBool()) { State = EDirLabConversationState::Sequence; return false; }
		return true;
	}
	if (Step.Name != TEXT("wait")) return true;
	const FString* Seconds = Step.Args.Find(TEXT("0"));
	WaitRemaining = Seconds ? FCString::Atof(**Seconds) : 1.0f;
	State = EDirLabConversationState::Waiting;
	return false;
}

void UDirLabConversation::HandleSequenceFinished()
{
	if (State != EDirLabConversationState::Sequence || bFinished) return;
	State = EDirLabConversationState::Running;
	RunUntilBlocked();
}

bool UDirLabConversation::ExecuteStep()
{
	if (!Snapshot || !Snapshot->Script.Steps.IsValidIndex(ProgramCounter)) { FinishError(TEXT("the program counter left the script")); return false; }
	const FDirLabStep& Step = Snapshot->Script.Steps[ProgramCounter];
	// Until the replay after a restart reaches the step where the scene was cut, effects that already
	// ran are skipped, also after a branch it did not take before; new effects on that branch run.
	bool bAlreadyRan = false;
	VisitedSteps.Add(ProgramCounter, &bAlreadyRan);
	if (ProgramCounter == ReplayEndPc) ReplayEndPc = INDEX_NONE;
	if (ReplayEndPc != INDEX_NONE && bAlreadyRan && (Step.Type == EDirLabStepType::Set || Step.Type == EDirLabStepType::Event)) { ++ProgramCounter; return true; }
	switch (Step.Type)
	{
	case EDirLabStepType::Line: return ExecuteLine(Step);
	case EDirLabStepType::Jump: ProgramCounter = Step.Index; return true;
	case EDirLabStepType::JumpIfFalse: ProgramCounter = Evaluate(Step.Expression) ? ProgramCounter + 1 : Step.Index; return true;
	case EDirLabStepType::Set: ExecuteSet(Step); return true;
	case EDirLabStepType::Choice: return ExecuteChoice(Step);
	case EDirLabStepType::VariantSelect: return ExecuteVariantSelect(Step);
	case EDirLabStepType::Command: return ExecuteCommand(Step);
	case EDirLabStepType::Event:
		++ProgramCounter;
		if (Owner)
		{
			// <<event Name key=value 0th...>>: named and positional ("0", "1", ...) arguments reach the host as written,
			// and Blueprint through the subsystem's OnScriptEventEvent.
			FDirLabEventArgs Args;
			for (const TPair<FName, FString>& Arg : Step.Args) Args.Values.Add(Arg.Key, Arg.Value);
			FDirLabBroadcastScope Scope(Owner);
			Owner->DispatchScriptEvent(Step.Name, Args);
		}
		return State == EDirLabConversationState::Running;
	case EDirLabStepType::End: Finish(bSkipping ? EDirLabEndReason::Skipped : EDirLabEndReason::Completed); return false;
	}
	return false;
}

void UDirLabConversation::RunUntilBlocked()
{
	int32 Guard = 0;
	for (; State == EDirLabConversationState::Running && Guard < 10000; ++Guard) if (!ExecuteStep()) break;
	// A step loop without a blocking step (a <<jump>> cycle) would otherwise stay Running forever and hold its slot.
	if (Guard == 10000 && State == EDirLabConversationState::Running && !bFinished) FinishError(TEXT("10000 steps without a line, choice or wait (a <<jump>> loop)"));
}

void UDirLabConversation::FinishLine(EDirLabLineEndReason Reason)
{
	const uint32 Serial = LineSerial;
	EndActiveLine(Reason);
	// A line-end listener may stop, pause or move the scene; only the same live line continues.
	if (bFinished || State != EDirLabConversationState::Line || LineSerial != Serial) return;
	if (VoicePlayer) VoicePlayer->StopAll();
	LineView = FDirLabLineView();
	State = EDirLabConversationState::Running;
	RunUntilBlocked();
}

void UDirLabConversation::EndActiveLine(EDirLabLineEndReason Reason)
{
	if (!bLineActive) return;
	bLineActive = false;
	FDirLabBroadcastScope Scope(Owner);
	if (Owner) Owner->DispatchLineEnded(this, LineView, Reason);
}

void UDirLabConversation::Advance(float DeltaSeconds)
{
	if (!FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0.0f) return;
	if (State == EDirLabConversationState::Loading)
	{
		// Waiting for this scene's shots to be resident.
		if (!bStartRequested || (PreloadHandle && !PreloadHandle->HasLoadCompleted() && !PreloadHandle->WasCanceled())) return;
		TakePreloaded();
		BeginAfterLoad();
		return;
	}
	if (State == EDirLabConversationState::Delayed)
	{
		// The delay and the expiry run while the speaker is unavailable too: waiting for a speaker who never comes back
		// must end as Stale, not hold the channel slot forever.
		DelayElapsed += DeltaSeconds;
		DelayRemaining -= DeltaSeconds;
		const double Expire = GetRules().Expire;
		const bool bSpeakerReady = CheckSpeaker(PrimarySpeaker);
		if (bFinished) return;
		if ((DelayRemaining > 0.0f || !bSpeakerReady) && Expire > 0.0 && DelayElapsed >= Expire) { Finish(EDirLabEndReason::Stale); return; }
		if (!bSpeakerReady)
		{
			// Without its own `expire`, a due scene waits a bounded time: a speaker who never returns must not hold the slot.
			const float Limit = GetDefault<UDirLabSettings>()->SpeakerWaitSeconds;
			if (DelayRemaining <= 0.0f && Expire <= 0.0 && Limit > 0.0f && -DelayRemaining >= Limit) Finish(EDirLabEndReason::SpeakerLost);
			return;
		}
		if (DelayRemaining <= 0.0f) { if (!EnterRunning()) FinishError(TEXT("staging refused by the host")); else { AnnounceStarted(); RunUntilBlocked(); } }
	}
	else if (State == EDirLabConversationState::Line)
	{
		LineView.Elapsed += DeltaSeconds;
		if (VoicePlayer) VoicePlayer->Advance(DeltaSeconds, Owner ? Owner->GetRealDeltaSeconds() : -1.0f);
		if (State != EDirLabConversationState::Line) return;
		if ((!VoicePlayer || !VoicePlayer->IsControllingLine()) && LineView.Elapsed >= LineView.Duration) FinishLine();
	}
	else if (State == EDirLabConversationState::Waiting)
	{
		WaitRemaining -= DeltaSeconds;
		if (WaitRemaining <= 0.0f) { State = EDirLabConversationState::Running; RunUntilBlocked(); }
	}
	else if (State == EDirLabConversationState::Choice && ChoiceTimeout > 0.0f && !DefaultOptionId.IsNone() && !bChoiceTimeoutHeld)
	{
		// The player did not choose in time; the default option is chosen (the clock stops while the scene is paused).
		ChoiceElapsed += DeltaSeconds;
		if (ChoiceElapsed >= ChoiceTimeout) ChooseById(DefaultOptionId);
	}
}

void UDirLabConversation::Stop()
{
	if (bFinished) return;
	if (Owner && Owner->IsBroadcasting())
	{
		Owner->RunOrDefer([WeakThis = TWeakObjectPtr<UDirLabConversation>(this)] { if (UDirLabConversation* Self = WeakThis.Get()) Self->Stop(); });
		return;
	}
	Finish(EDirLabEndReason::Cancelled);
}

void UDirLabConversation::HoldChoiceTimeout(bool bHold)
{
	if (State != EDirLabConversationState::Choice || bChoiceTimeoutHeld == bHold) return;
	bChoiceTimeoutHeld = bHold;
	if (!bHold) ChoiceElapsed = 0.0f;
}

void UDirLabConversation::GetVisibleOptions(TArray<FDirLabLineView>& Out) const
{
	Out.Reset();
	if (State != EDirLabConversationState::Choice || !Snapshot) return;
	for (const int32 OptionIndex : VisibleOptions)
	{
		FDirLabLineView& View = Out.AddDefaulted_GetRef();
		if (!Snapshot->Script.Options.IsValidIndex(OptionIndex)) continue;
		const int32 LineIndex = Snapshot->Script.Options[OptionIndex].LineIndex;
		if (!Snapshot->Script.Lines.IsValidIndex(LineIndex)) continue;
		const FDirLabLine& Line = Snapshot->Script.Lines[LineIndex];
		View.LineId = Line.Id;
		View.Speaker = Line.Speaker;
		View.Text = SubstituteFacts(Snapshot->GetLineText(Line));
		View.Tags = Line.Tags;  // `-> Text [tone=calm slot=up]`
	}
}

bool UDirLabConversation::GetChoiceView(FDirLabChoiceView& Out) const
{
	Out = FDirLabChoiceView();
	if (State != EDirLabConversationState::Choice || !Snapshot) return false;
	Out.Conversation = const_cast<UDirLabConversation*>(this);
	Out.Prompt = LastLineView;
	Out.TimeoutSeconds = DefaultOptionId.IsNone() ? 0.0f : ChoiceTimeout;
	Out.DefaultOptionId = DefaultOptionId;
	TArray<FDirLabLineView> Lines;
	GetVisibleOptions(Lines);
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		FDirLabOptionView& Option = Out.Options.AddDefaulted_GetRef();
		Option.OptionId = Lines[Index].LineId;
		Option.Index = Index;
		Option.Text = Lines[Index].Text;
		Option.Tags = Lines[Index].Tags;
		if (const FString* Short = Option.Tags.Find(TEXT("short"))) Option.ShortText = FText::FromString(*Short);
		Option.bSeen = ShownLines.Contains(Option.OptionId);
	}
	return true;
}

bool UDirLabConversation::Choose(int32 VisibleIndex)
{
	if (State != EDirLabConversationState::Choice || !VisibleOptions.IsValidIndex(VisibleIndex)) return false;
	if (Owner && Owner->IsBroadcasting())
	{
		// Chosen from a listener (a presenter that auto-advances): every listener hears the choice open first.
		Owner->RunOrDefer([WeakThis = TWeakObjectPtr<UDirLabConversation>(this), VisibleIndex, Serial = ChoiceSerial]
		{
			if (UDirLabConversation* Self = WeakThis.Get(); Self && Self->ChoiceSerial == Serial) Self->Choose(VisibleIndex);
		});
		return true;
	}
	const FDirLabOption& Option = Snapshot->Script.Options[VisibleOptions[VisibleIndex]];
	if (Snapshot->Script.Lines.IsValidIndex(Option.LineIndex)) ShownLines.Add(Snapshot->Script.Lines[Option.LineIndex].Id);
	ProgramCounter = Option.TargetStep;
	State = EDirLabConversationState::Running;
	EndChoice(EDirLabChoiceEndReason::Chosen);
	RunUntilBlocked();
	return true;
}

bool UDirLabConversation::ChooseById(FName OptionId)
{
	if (State != EDirLabConversationState::Choice || OptionId.IsNone() || !Snapshot) return false;
	for (int32 Visible = 0; Visible < VisibleOptions.Num(); ++Visible)
	{
		const int32 LineIndex = Snapshot->Script.Options.IsValidIndex(VisibleOptions[Visible]) ? Snapshot->Script.Options[VisibleOptions[Visible]].LineIndex : INDEX_NONE;
		if (Snapshot->Script.Lines.IsValidIndex(LineIndex) && Snapshot->Script.Lines[LineIndex].Id == OptionId) return Choose(Visible);
	}
	return false;
}

void UDirLabConversation::Pause()
{
	if (State == EDirLabConversationState::Finished) return;
	PauseCauses |= EDirLabPauseCause::Pause;
	// The shot holds its frame with the conversation (a shot that ran on would end unseen and leave the script waiting).
	if (SequenceDriver) SequenceDriver->Pause();
	if (State == EDirLabConversationState::Paused) return;
	StateBeforePause = State;
	State = EDirLabConversationState::Paused;
	if (VoicePlayer && bLineActive) VoicePlayer->Pause();
	if (StateBeforePause == EDirLabConversationState::Choice) EndChoice(EDirLabChoiceEndReason::Interrupted);
}

void UDirLabConversation::Suspend(bool bRestart)
{
	Pause();
	// A restart wins over a line replay; an interruption (not a pause menu) replays the cut-off line from its start.
	if (bRestart) ResumeMode = EDirLabResumeMode::RestartNode;
	else if (ResumeMode != EDirLabResumeMode::RestartNode)
	{
		ResumeMode = GetDefault<UDirLabSettings>()->bRestartInterruptedLine && StateBeforePause == EDirLabConversationState::Line
			? EDirLabResumeMode::ReplayLine : EDirLabResumeMode::Continue;
	}
	// A line that will start over (or a node that restarts) is over now: presenters, performers and the line
	// views (GetLineViews) all drop it at once and get it again when it is presented on resume.
	if (bLineActive && ResumeMode != EDirLabResumeMode::Continue)
	{
		EndActiveLine(EDirLabLineEndReason::Interrupted);
		if (VoicePlayer) VoicePlayer->StopAll();
	}
}

void UDirLabConversation::SkipLine()
{
	// DL-03: one line only; the script continues with the next step.
	if (State != EDirLabConversationState::Line || !bLineActive) return;
	// A staged scene obeys its profile's `skippable`, like RequestSkip; unstaged conversations always may.
	if (!GetRules().Profile.IsNone() && !StagingRequest.bSkippable) return;
	if (Owner && Owner->IsBroadcasting())
	{
		Owner->RunOrDefer([WeakThis = TWeakObjectPtr<UDirLabConversation>(this), Serial = LineSerial]
		{
			if (UDirLabConversation* Self = WeakThis.Get(); Self && Self->LineSerial == Serial) Self->SkipLine();
		});
		return;
	}
	FinishLine(EDirLabLineEndReason::Skipped);
}

void UDirLabConversation::ContinueFromPause()
{
	// The shot continues with the conversation (a restart below may also replay the node's <<sequence>>).
	if (SequenceDriver) SequenceDriver->Resume();
	// A scene interrupted while loading or waiting for its delay has run nothing: it continues where it was
	// (staging, OnConversationStarted and the async load still happen once, when it actually starts).
	if (StateBeforePause == EDirLabConversationState::Loading || StateBeforePause == EDirLabConversationState::Delayed) ResumeMode = EDirLabResumeMode::Continue;
	if (ResumeMode == EDirLabResumeMode::RestartNode)
	{
		ResumeMode = EDirLabResumeMode::Continue;
		// The node plays again from its entry, but the <<set>> and <<event>> steps it already ran are not run a
		// second time while it replays what it already played (gold is paid once, MoveUnits is sent once).
		// A second cut during the replay keeps the first cut's end.
		if (ReplayEndPc == INDEX_NONE) ReplayEndPc = ProgramCounter;
		EndActiveLine(EDirLabLineEndReason::Interrupted);
		if (VoicePlayer) VoicePlayer->StopAll();
		ProgramCounter = EntryPc;
		ChoiceStep = INDEX_NONE;
		PendingVariant = INDEX_NONE;
		WaitRemaining = 0.0f;
		LineView = FDirLabLineView();
		State = EDirLabConversationState::Running;
		RunUntilBlocked();
		return;
	}
	State = StateBeforePause;
	if (ResumeMode == EDirLabResumeMode::ReplayLine && State == EDirLabConversationState::Line && Snapshot && Snapshot->Script.Lines.IsValidIndex(CurrentLineIndex))
	{
		ResumeMode = EDirLabResumeMode::Continue;
		EndActiveLine(EDirLabLineEndReason::Interrupted);
		if (VoicePlayer) VoicePlayer->StopAll();
		PresentLine(CurrentLineIndex, /*bReplay*/ true);
		return;
	}
	ResumeMode = EDirLabResumeMode::Continue;
	if (VoicePlayer && bLineActive) VoicePlayer->Resume();
	// A <<sequence wait=true>> whose shot reached `to` before or during the pause continues the script now.
	if (State == EDirLabConversationState::Sequence && (!SequenceDriver || SequenceDriver->IsSegmentDone())) State = EDirLabConversationState::Running;
	// The UI closed the choice on Interrupted: announce it again.
	if (State == EDirLabConversationState::Choice) AnnounceChoice();
	if (State == EDirLabConversationState::Running) RunUntilBlocked();
}

void UDirLabConversation::Resume()
{
	if (State != EDirLabConversationState::Paused) return;
	EnumRemoveFlags(PauseCauses, EDirLabPauseCause::Pause);
	if (EnumHasAnyFlags(PauseCauses, EDirLabPauseCause::Hold) && bHeld) return;
	PauseCauses = EDirLabPauseCause::None;
	ContinueFromPause();
}

void UDirLabConversation::SetHeld(bool bInHeld)
{
	bHeld = bInHeld;
	if (bHeld || !IsHoldPaused()) return;
	EnumRemoveFlags(PauseCauses, EDirLabPauseCause::Hold);
	if (State == EDirLabConversationState::Paused && !IsSuspended()) ContinueFromPause();
}

void UDirLabConversation::Finish(EDirLabEndReason Reason)
{
	if (bFinished) return;
	// A scene that completed (or was skipped to its end) without a line or choice still counts as played.
	if (Reason == EDirLabEndReason::Completed || Reason == EDirLabEndReason::Skipped) MarkCommitted();
	bFinished = true;
	EndReason = Reason;
	EndTime = Owner ? Owner->GetNow() : 0.0;
	if (Reason == EDirLabEndReason::Error)
	{
		// Never only a trace entry.
		UE_LOG(LogDirLab, Warning, TEXT("DirectorLab: %s ended with Error at step %d: %s"),
			RuleId.IsValid() ? *RuleId.ToString() : *(GetNameSafe(SourceAsset) + TEXT(":") + (Snapshot && Snapshot->Script.Nodes.IsValidIndex(NodeIndex) ? Snapshot->Script.Nodes[NodeIndex].Title.ToString() : FString())),
			ProgramCounter, ErrorCause.IsEmpty() ? TEXT("(no cause given)") : *ErrorCause);
	}
	EDirLabLineEndReason LineReason = EDirLabLineEndReason::Interrupted;
	if (Reason == EDirLabEndReason::Completed) LineReason = EDirLabLineEndReason::Completed;
	else if (Reason == EDirLabEndReason::Skipped) LineReason = EDirLabLineEndReason::Skipped;
	else if (Reason == EDirLabEndReason::Error || Reason == EDirLabEndReason::WorldEnd || Reason == EDirLabEndReason::Reloaded) LineReason = EDirLabLineEndReason::Terminated;
	EndActiveLine(LineReason);
	EndChoice(EDirLabChoiceEndReason::Finished);
	if (VoicePlayer) VoicePlayer->StopAll();
	// Order is ownership: line end, audio stop, staging release, then conversation end.
	LineView = FDirLabLineView();
	if (SequenceDriver) SequenceDriver->StopAndRestore();
	if (StagingHandle.IsValid())
	{
		// Released on the host that issued the handle, even when another host is registered now; a host that is
		// gone took its staging with it.
		if (StagingHostInterface && StagingHostObject.IsValid()) StagingHostInterface->ReleaseStaging(StagingHandle);
		StagingHandle.Reset();
		StagingHostObject.Reset();
		StagingHostInterface = nullptr;
	}
	if (StagingId != 0 && Owner) Owner->NotifyStagingEnded(StagingId);
	StagingId = 0;
	ReleaseSceneAssets();
	WriteEndFacts(Reason);
	DetachDelegates();
	State = EDirLabConversationState::Finished;
	PauseCauses = EDirLabPauseCause::None;
	FDirLabBroadcastScope Scope(Owner);
	// The director settles its rollback before public listeners can save.
	OnEnded.Broadcast(this, Reason);
	OnEnded.Clear();
	if (Owner) Owner->DispatchConversationEnded(this, Reason);
}

void UDirLabConversation::AttachRoleDelegates()
{
	for (FName Role : GetRules().Roles)
	{
		const TWeakObjectPtr<AActor>* Bound = Request.Roles.Find(Role);
		AActor* Actor = Bound ? Bound->Get() : nullptr;
		if (!Actor || BoundRoleActors.Contains(Actor)) continue;
		// EndPlay too, not only Destroyed: a level streamed out removes its actors without destroying them (and an
		// actor that never began play is destroyed without EndPlay).
		Actor->OnEndPlay.AddUniqueDynamic(this, &UDirLabConversation::HandleRoleEndPlay);
		Actor->OnDestroyed.AddUniqueDynamic(this, &UDirLabConversation::HandleRoleDestroyed);
		BoundRoleActors.Add(Actor);
	}
}

void UDirLabConversation::DetachDelegates()
{
	for (const TWeakObjectPtr<AActor>& Actor : BoundRoleActors)
	{
		if (AActor* Bound = Actor.GetEvenIfUnreachable())
		{
			Bound->OnEndPlay.RemoveDynamic(this, &UDirLabConversation::HandleRoleEndPlay);
			Bound->OnDestroyed.RemoveDynamic(this, &UDirLabConversation::HandleRoleDestroyed);
		}
	}
	BoundRoleActors.Reset();
	if (SequenceDriver) SequenceDriver->OnFinished.Unbind();
}

void UDirLabConversation::WriteEndFacts(EDirLabEndReason Reason)
{
	if (!Owner || (Reason != EDirLabEndReason::Completed && Reason != EDirLabEndReason::Skipped)) return;
	if (!GetRules().Profile.IsNone() && RuleId.IsValid()) Owner->GetDirector()->MarkSceneSeen(RuleId.Node);
}

void UDirLabConversation::HandleRoleEndPlay(AActor* Actor, EEndPlayReason::Type Reason)
{
	// The world itself is ending (PIE end, quit, level travel): the subsystem ends every conversation with WorldEnd.
	if (Reason == EEndPlayReason::EndPlayInEditor || Reason == EEndPlayReason::Quit || Reason == EEndPlayReason::LevelTransition) return;
	HandleRoleDestroyed(Actor);
}

void UDirLabConversation::HandleRoleDestroyed(AActor* Actor)
{
	if (Actor)
	{
		Actor->OnEndPlay.RemoveDynamic(this, &UDirLabConversation::HandleRoleEndPlay);
		Actor->OnDestroyed.RemoveDynamic(this, &UDirLabConversation::HandleRoleDestroyed);
	}
	BoundRoleActors.Remove(Actor);
	Finish(EDirLabEndReason::SpeakerLost);
}

void UDirLabConversation::RequestSkip()
{
	if (bFinished) return;
	if (Owner && Owner->IsBroadcasting())
	{
		Owner->RunOrDefer([WeakThis = TWeakObjectPtr<UDirLabConversation>(this)] { if (UDirLabConversation* Self = WeakThis.Get()) Self->RequestSkip(); });
		return;
	}
	// A delayed scene has not resolved its staging yet: read `skippable` from its profile.
	FDirLabStagingRequest Staging = StagingRequest;
	if (State == EDirLabConversationState::Delayed && Owner && !GetRules().Profile.IsNone() && !Owner->ResolveStagingRequest(GetRules(), Request, Staging)) return;
	if (!Staging.bSkippable) return;
	// Skipping fast-forwards the script instead of dropping it. Lines are passed over, waits and sequences end at
	// once, while <<set>> and <<event>> still run, so story facts and host events are never lost. A choice stops the
	// fast-forward: the player still decides. Reaching the end finishes as Skipped.
	bool bRepause = false;
	if (State == EDirLabConversationState::Delayed)
	{
		// A scene still waiting for its delay starts now (staging included) and is fast-forwarded like any other.
		// A refused staging is a failed start, not a skip (Skipped would count the scene as played and seen
		// although none of its sets or events ran).
		if (!EnterRunning()) { FinishError(TEXT("skip: staging refused by the host")); return; }
		AnnounceStarted();
	}
	else if (State == EDirLabConversationState::Paused)
	{
		// A paused or interrupted scene is fast-forwarded too (its sets and events still run); if it was suspended,
		// it stays paused at wherever the fast-forward stopped (a choice) and continues from there on Resume.
		bRepause = IsSuspended();
		State = StateBeforePause;
		EnumRemoveFlags(PauseCauses, EDirLabPauseCause::Hold);
		ResumeMode = EDirLabResumeMode::Continue;
	}
	{
		TGuardValue<bool> Skipping(bSkipping, true);
		for (int32 Guard = 0; Guard < 10000 && !bFinished; ++Guard)
		{
			bool bStop = false;
			switch (State)
			{
			case EDirLabConversationState::Line:
				EndActiveLine(EDirLabLineEndReason::Skipped);
				if (VoicePlayer) VoicePlayer->StopAll();
				LineView = FDirLabLineView();
				State = EDirLabConversationState::Running;
				break;
			case EDirLabConversationState::Waiting:
				WaitRemaining = 0.0f;
				State = EDirLabConversationState::Running;
				break;
			case EDirLabConversationState::Sequence:
				if (SequenceDriver && !SequenceDriver->SkipToEnd()) { FinishError(TEXT("skip: the shot cannot jump to its end marker")); return; }
				State = EDirLabConversationState::Running;
				break;
			case EDirLabConversationState::Running:
				RunUntilBlocked();
				break;
			default:  // Choice: the player decides; Finished: done
				bStop = true;
				break;
			}
			if (bStop) break;
		}
	}
	if (bFinished) return;
	if (State == EDirLabConversationState::Running) { FinishError(TEXT("skip: the fast-forward did not reach a choice or the end")); return; }
	if (bRepause && State == EDirLabConversationState::Choice)
	{
		// Still interrupted: the UI hears about the choice when the conversation resumes.
		EndChoice(EDirLabChoiceEndReason::Interrupted);
		StateBeforePause = State;
		State = EDirLabConversationState::Paused;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UDirLabConversation::ConfigureVoiceForTest(IDirLabVoiceBackend* Backend, const TSoftObjectPtr<USoundWave>& Sound,
	bool bEnabled, float Padding)
{
	TestVoiceBackend = Backend;
	TestVoiceSound = Sound;
	bTestVoiceConfigured = true;
	bTestVoiceEnabled = bEnabled;
	TestVoicePadding = Padding;
}

bool UDirLabConversation::HasBoundDelegatesForTest() const
{
	return OnEnded.IsBound() || !BoundRoleActors.IsEmpty() || (SequenceDriver && SequenceDriver->HasBoundDelegatesForTest());
}
#endif
