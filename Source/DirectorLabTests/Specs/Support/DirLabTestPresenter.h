// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabHost.h"
#include "DirLabPresentation.h"
#include "Components/ActorComponent.h"
#include "UObject/Object.h"
#include "DirLabTestPresenter.generated.h"

/** Records every presenter call as "Kind:detail" (tests of the presenter seam). */
UCLASS()
class UDirLabTestPresenter : public UObject, public IDirLabPresenter
{
	GENERATED_BODY()
public:
	virtual void PresentConversationStarted_Implementation(UDirLabConversation*) override { Calls.Add(TEXT("Started")); }
	virtual void PresentLine_Implementation(UDirLabConversation*, const FDirLabLineView& Line) override { Calls.Add(TEXT("Line:") + Line.LineId.ToString()); Lines.Add(Line); }
	virtual void PresentLineEnded_Implementation(UDirLabConversation*, FName LineId, EDirLabLineEndReason) override { Calls.Add(TEXT("LineEnded:") + LineId.ToString()); }
	virtual void PresentChoice_Implementation(const FDirLabChoiceView& Choice) override { Calls.Add(FString::Printf(TEXT("Choice:%d"), Choice.Options.Num())); Choices.Add(Choice); }
	virtual void PresentChoiceEnded_Implementation(UDirLabConversation*, EDirLabChoiceEndReason) override { Calls.Add(TEXT("ChoiceEnded")); }
	virtual void PresentConversationEnded_Implementation(UDirLabConversation*, EDirLabEndReason) override { Calls.Add(TEXT("Ended")); }
	UFUNCTION() void OnScriptEvent(FName Event, const FDirLabEventArgs& Args) { Calls.Add(TEXT("Event:") + Event.ToString()); }
	TArray<FString> Calls;
	TArray<FDirLabLineView> Lines;
	TArray<FDirLabChoiceView> Choices;
};

/** A performer component (tests of the performer seam). */
UCLASS()
class UDirLabTestPerformer : public UActorComponent, public IDirLabPerformer
{
	GENERATED_BODY()
public:
	virtual void PerformLine_Implementation(UDirLabConversation*, const FDirLabLineView& Line) override { Calls.Add(TEXT("Perform:") + Line.LineId.ToString()); }
	virtual void ListenLine_Implementation(UDirLabConversation*, const FDirLabLineView& Line) override { Calls.Add(TEXT("Listen:") + Line.LineId.ToString()); }
	virtual void StopPerformance_Implementation(UDirLabConversation*, FName LineId, EDirLabLineEndReason) override { Calls.Add(TEXT("Stop:") + LineId.ToString()); }
	TArray<FString> Calls;
};
