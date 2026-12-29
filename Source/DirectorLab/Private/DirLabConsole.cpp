// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabSubsystem.h"

#include "DirLabConversation.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace FDirLabConsole
{
	/** The world the command was typed in (a PIE client's own window), else the first game or PIE world. */
	UDirLabSubsystem* FindSubsystem(UWorld* InWorld)
	{
		if (InWorld && (InWorld->WorldType == EWorldType::Game || InWorld->WorldType == EWorldType::PIE))
		{
			if (UDirLabSubsystem* Own = InWorld->GetSubsystem<UDirLabSubsystem>()) return Own;
		}
		if (!GEngine) return nullptr;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE)) return World->GetSubsystem<UDirLabSubsystem>();
		}
		return nullptr;
	}

	const TCHAR* KindName(EDirLabTraceKind Kind)
	{
		static const TCHAR* Names[] = {TEXT("Seed"), TEXT("Reject"), TEXT("Start"), TEXT("Interrupt"), TEXT("Queue"), TEXT("Refresh"), TEXT("Resume"), TEXT("Expire"), TEXT("End"), TEXT("Warn")};
		const int32 Index = static_cast<int32>(Kind);
		return Index >= 0 && Index < UE_ARRAY_COUNT(Names) ? Names[Index] : TEXT("?");
	}

	FAutoConsoleCommandWithWorld ListCommand(TEXT("dirlab.list"), TEXT("Lists active DirectorLab conversations."), FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		const UDirLabSubsystem* Subsystem = FindSubsystem(World);
		if (!Subsystem) return;
		UE_LOG(LogTemp, Display, TEXT("DirectorLab conversations: %d"), Subsystem->GetConversations().Num());
		for (const UDirLabConversation* Conversation : Subsystem->GetConversations())
		{
			if (!Conversation) continue;
			UE_LOG(LogTemp, Display, TEXT("  %s state %s channel %s"), *Conversation->GetRuleId().ToString(),
				*StaticEnum<EDirLabConversationState>()->GetNameStringByValue(static_cast<int64>(Conversation->GetState())), *Conversation->GetChannel().ToString());
		}
	}));

	FAutoConsoleCommandWithWorld StopCommand(TEXT("dirlab.stop"), TEXT("Stops all DirectorLab conversations."), FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (UDirLabSubsystem* Subsystem = FindSubsystem(World)) Subsystem->StopAll();
	}));

	FAutoConsoleCommandWithWorldAndArgs PlayCommand(TEXT("dirlab.play"), TEXT("Queues a DirectorLab concept."), FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!Args.IsEmpty()) if (UDirLabSubsystem* Subsystem = FindSubsystem(World)) Subsystem->EnqueueTrigger(FName(*Args[0]));
	}));

	// dirlab.choose <n | option-id>: answers the first open choice (manual checks without a choice UI).
	FAutoConsoleCommandWithWorldAndArgs ChooseCommand(TEXT("dirlab.choose"), TEXT("Answers the first open DirectorLab choice: dirlab.choose <visible index | option line id>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UDirLabSubsystem* Subsystem = FindSubsystem(World);
		if (!Subsystem || Args.IsEmpty()) return;
		for (UDirLabConversation* Conversation : Subsystem->GetLiveConversations())
		{
			if (!Conversation || Conversation->GetState() != EDirLabConversationState::Choice) continue;
			const bool bOk = Args[0].IsNumeric() ? Conversation->Choose(FCString::Atoi(*Args[0])) : Conversation->ChooseById(FName(*Args[0]));
			UE_LOG(LogTemp, Display, TEXT("dirlab.choose %s: %s"), *Args[0], bOk ? TEXT("chosen") : TEXT("no such option"));
			return;
		}
		UE_LOG(LogTemp, Display, TEXT("dirlab.choose: no open choice"));
	}));

	FAutoConsoleCommandWithWorldAndArgs TimeScaleCommand(TEXT("dirlab.timescale"), TEXT("Sets DirectorLab time scale."), FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!Args.IsEmpty()) if (UDirLabSubsystem* Subsystem = FindSubsystem(World)) Subsystem->SetTimeScale(FCString::Atof(*Args[0]));
	}));

	// The decisions behind "why did nothing play": starts, rejects with their reason, expression errors with the
	// VM status and byte offset, queue and interrupt events.
	FAutoConsoleCommandWithWorldAndArgs TraceCommand(TEXT("dirlab.trace"), TEXT("Prints the last N DirectorLab decisions (default 20): dirlab.trace [N]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UDirLabSubsystem* Subsystem = FindSubsystem(World);
		if (!Subsystem) return;
		const int32 Count = Args.IsEmpty() ? 20 : FMath::Max(1, FCString::Atoi(*Args[0]));
		TArray<FDirLabTraceEntry> Trace;
		Subsystem->GetDirector()->GetTrace(Trace);
		UE_LOG(LogTemp, Display, TEXT("DirectorLab time %.3f, %d trace entries, last %d:"), Subsystem->GetNow(), Trace.Num(), FMath::Min(Count, Trace.Num()));
		for (int32 Index = FMath::Max(0, Trace.Num() - Count); Index < Trace.Num(); ++Index)
		{
			const FDirLabTraceEntry& E = Trace[Index];
			FString Line = FString::Printf(TEXT("  %8.3f %-9s %s"), E.Time, KindName(E.Kind), E.Rule.IsValid() ? *E.Rule.ToString() : TEXT("-"));
			if (!E.Reason.IsNone()) Line += TEXT(" ") + E.Reason.ToString();
			if (E.Reason == TEXT("ExprError")) Line += FString::Printf(TEXT(" status=%d at=%d"), E.Code, E.SpanOffset);
			if (E.ScoreTotal > 0) Line += FString::Printf(TEXT(" score=%d/%d"), E.ScoreTrue, E.ScoreTotal);
			if (E.Kind == EDirLabTraceKind::Seed) Line += FString::Printf(TEXT(" seed=%d"), E.Value);
			UE_LOG(LogTemp, Display, TEXT("%s"), *Line);
		}
	}));
}
