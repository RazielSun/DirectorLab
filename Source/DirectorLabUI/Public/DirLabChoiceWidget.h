// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"
#include "DirLabPresentation.h"
#include "DirLabChoiceWidget.generated.h"

class UTextBlock;
class UVerticalBox;
class UDirLabChoiceWidget;

/** One option row; a click chooses its option. */
UCLASS()
class DIRECTORLABUI_API UDirLabOptionButton : public UButton
{
	GENERATED_BODY()
public:
	void Setup(UDirLabChoiceWidget* InOwner, int32 InIndex);
private:
	UFUNCTION() void HandleClicked();
	TWeakObjectPtr<UDirLabChoiceWidget> Owner;
	int32 Index = INDEX_NONE;
};

/**
 * Default choice presenter: the question and a vertical list of options, built in C++ (no asset). Mouse, keys
 * 1..9, Up/Down + Enter, gamepad d-pad + face button. Collapsed while no choice is open; when several conversations
 * offer one, the first open choice is shown and the others wait in line (each opens when the one before closes). The
 * keyboard/gamepad focus goes back to the game viewport when the last one closes. Subclass in Blueprint (ChoiceWidgetClass) to restyle: BP_OnChoiceOpened /
 * BP_OnChoiceClosed / BP_OnSelectionChanged.
 */
UCLASS()
class DIRECTORLABUI_API UDirLabChoiceWidget : public UUserWidget, public IDirLabPresenter
{
	GENERATED_BODY()
public:
	virtual void PresentChoice_Implementation(const FDirLabChoiceView& Choice) override;
	virtual void PresentChoiceEnded_Implementation(UDirLabConversation* Conversation, EDirLabChoiceEndReason Reason) override;

	/** 1-based, as the keys: chooses option N of the open choice. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool ChooseNumber(int32 Number);
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void SelectNext();
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") void SelectPrevious();
	UFUNCTION(BlueprintCallable, Category = "DirectorLab") bool ConfirmSelection();
	UFUNCTION(BlueprintPure, Category = "DirectorLab") bool IsChoiceOpen() const { return Current.Conversation.IsValid() && !Current.Options.IsEmpty(); }
	UFUNCTION(BlueprintPure, Category = "DirectorLab") int32 GetSelectedIndex() const { return Selected; }
	UFUNCTION(BlueprintPure, Category = "DirectorLab") const FDirLabChoiceView& GetChoice() const { return Current; }

	UFUNCTION(BlueprintImplementableEvent, Category = "DirectorLab") void BP_OnChoiceOpened(const FDirLabChoiceView& Choice);
	UFUNCTION(BlueprintImplementableEvent, Category = "DirectorLab") void BP_OnChoiceClosed(EDirLabChoiceEndReason Reason);
	UFUNCTION(BlueprintImplementableEvent, Category = "DirectorLab") void BP_OnSelectionChanged(int32 Index);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual FReply NativeOnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
private:
	void BuildRows();
	void RefreshSelection();
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> List;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Prompt;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> RowTexts;
	FDirLabChoiceView Current;
	/** Other conversations whose choice opened while this one was shown, oldest first. */
	TArray<TWeakObjectPtr<UDirLabConversation>> Waiting;
	int32 Selected = 0;
};
