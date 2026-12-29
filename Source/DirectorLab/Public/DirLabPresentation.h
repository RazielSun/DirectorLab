// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabEndReason.h"
#include "DirLabLineView.h"
#include "UObject/Interface.h"
#include "DirLabPresentation.generated.h"

class UDirLabConversation;

/**
 * Presenter seam: subtitles, choice UI, prompts. Any number at once; register with
 * UDirLabSubsystem::RegisterPresenter (a widget, a HUD object, a Blueprint). Every call has a C++ default that does
 * nothing, so a presenter implements only what it shows. Choosing: UDirLabConversation::ChooseById(Option.OptionId).
 */
UINTERFACE(BlueprintType, Blueprintable)
class DIRECTORLAB_API UDirLabPresenter : public UInterface
{
	GENERATED_BODY()
};

class DIRECTORLAB_API IDirLabPresenter
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void PresentConversationStarted(UDirLabConversation* Conversation);
	virtual void PresentConversationStarted_Implementation(UDirLabConversation* Conversation) {}
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void PresentLine(UDirLabConversation* Conversation, const FDirLabLineView& Line);
	virtual void PresentLine_Implementation(UDirLabConversation* Conversation, const FDirLabLineView& Line) {}
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void PresentLineEnded(UDirLabConversation* Conversation, FName LineId, EDirLabLineEndReason Reason);
	virtual void PresentLineEnded_Implementation(UDirLabConversation* Conversation, FName LineId, EDirLabLineEndReason Reason) {}
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void PresentChoice(const FDirLabChoiceView& Choice);
	virtual void PresentChoice_Implementation(const FDirLabChoiceView& Choice) {}
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void PresentChoiceEnded(UDirLabConversation* Conversation, EDirLabChoiceEndReason Reason);
	virtual void PresentChoiceEnded_Implementation(UDirLabConversation* Conversation, EDirLabChoiceEndReason Reason) {}
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void PresentConversationEnded(UDirLabConversation* Conversation, EDirLabEndReason Reason);
	virtual void PresentConversationEnded_Implementation(UDirLabConversation* Conversation, EDirLabEndReason Reason) {}
};

/**
 * Performer seam: how a role's actor plays its line (gesture, emotion, look at the listener, lip sync). DirectorLab
 * calls the components of the speaking and listening actors that implement it (and the actors themselves); neither
 * side knows more of the other than FDirLabLineView. An animation plugin implements it in a small bridge plugin.
 */
UINTERFACE(BlueprintType, Blueprintable)
class DIRECTORLAB_API UDirLabPerformer : public UInterface
{
	GENERATED_BODY()
};

class DIRECTORLAB_API IDirLabPerformer
{
	GENERATED_BODY()
public:
	/** This actor says Line. */
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void PerformLine(UDirLabConversation* Conversation, const FDirLabLineView& Line);
	virtual void PerformLine_Implementation(UDirLabConversation* Conversation, const FDirLabLineView& Line) {}
	/** This actor is the line's listener (Line.ListenerActor). */
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void ListenLine(UDirLabConversation* Conversation, const FDirLabLineView& Line);
	virtual void ListenLine_Implementation(UDirLabConversation* Conversation, const FDirLabLineView& Line) {}
	/** The line this actor performed or listened to ended. */
	UFUNCTION(BlueprintNativeEvent, Category = "DirectorLab") void StopPerformance(UDirLabConversation* Conversation, FName LineId, EDirLabLineEndReason Reason);
	virtual void StopPerformance_Implementation(UDirLabConversation* Conversation, FName LineId, EDirLabLineEndReason Reason) {}
};
