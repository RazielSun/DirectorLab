// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabChoiceWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "DirLabConversation.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"

void UDirLabOptionButton::Setup(UDirLabChoiceWidget* InOwner, int32 InIndex)
{
	Owner = InOwner;
	Index = InIndex;
	OnClicked.AddUniqueDynamic(this, &UDirLabOptionButton::HandleClicked);
}

void UDirLabOptionButton::HandleClicked()
{
	if (UDirLabChoiceWidget* Widget = Owner.Get()) Widget->ChooseNumber(Index + 1);
}

TSharedRef<SWidget> UDirLabChoiceWidget::RebuildWidget()
{
	// The default look, built in C++: a dark panel at the bottom centre with the question and the options.
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
		WidgetTree->RootWidget = Root;
		UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Panel"));
		Panel->SetBrushColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.65f));
		Panel->SetPadding(FMargin(18.0f, 12.0f));
		if (UCanvasPanelSlot* PanelSlot = Root->AddChildToCanvas(Panel))
		{
			PanelSlot->SetAnchors(FAnchors(0.5f, 1.0f));
			PanelSlot->SetAlignment(FVector2D(0.5f, 1.0f));
			PanelSlot->SetPosition(FVector2D(0.0f, -90.0f));
			PanelSlot->SetAutoSize(true);
		}
		List = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Options"));
		Panel->SetContent(List);
		Prompt = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("Prompt"));
		Prompt->SetColorAndOpacity(FSlateColor(FLinearColor(0.75f, 0.75f, 0.75f)));
		List->AddChildToVerticalBox(Prompt);
	}
	SetIsFocusable(true);
	if (!IsChoiceOpen()) SetVisibility(ESlateVisibility::Collapsed);
	return Super::RebuildWidget();
}

void UDirLabChoiceWidget::BuildRows()
{
	if (!List) return;
	while (List->GetChildrenCount() > 1) List->RemoveChildAt(List->GetChildrenCount() - 1);
	RowTexts.Reset();
	if (Prompt)
	{
		const bool bHasPrompt = !Current.Prompt.Text.IsEmpty();
		Prompt->SetText(bHasPrompt ? FText::Format(NSLOCTEXT("DirectorLabUI", "Prompt", "{0}: {1}"), Current.Prompt.SpeakerDisplay, Current.Prompt.Text) : FText::GetEmpty());
		Prompt->SetVisibility(bHasPrompt ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	for (int32 Index = 0; Index < Current.Options.Num(); ++Index)
	{
		const FDirLabOptionView& Option = Current.Options[Index];
		UDirLabOptionButton* Button = WidgetTree->ConstructWidget<UDirLabOptionButton>(UDirLabOptionButton::StaticClass());
		Button->Setup(this, Index);
		Button->SetBackgroundColor(FLinearColor(1.0f, 1.0f, 1.0f, 0.08f));
		UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		Text->SetText(FText::Format(NSLOCTEXT("DirectorLabUI", "Option", "{0}. {1}"), FText::AsNumber(Index + 1), Option.Text));
		Button->SetContent(Text);
		if (UVerticalBoxSlot* RowSlot = List->AddChildToVerticalBox(Button)) RowSlot->SetPadding(FMargin(0.0f, 3.0f, 0.0f, 0.0f));
		RowTexts.Add(Text);
	}
	RefreshSelection();
}

void UDirLabChoiceWidget::RefreshSelection()
{
	for (int32 Index = 0; Index < RowTexts.Num(); ++Index)
	{
		if (!RowTexts[Index]) continue;
		const bool bSeen = Current.Options.IsValidIndex(Index) && Current.Options[Index].bSeen;
		const FLinearColor Color = Index == Selected ? FLinearColor(1.0f, 0.85f, 0.3f) : (bSeen ? FLinearColor(0.6f, 0.6f, 0.6f) : FLinearColor::White);
		RowTexts[Index]->SetColorAndOpacity(FSlateColor(Color));
	}
}

void UDirLabChoiceWidget::PresentChoice_Implementation(const FDirLabChoiceView& Choice)
{
	// The first open choice owns the widget; a second conversation's choice waits in line until it closes.
	if (IsChoiceOpen() && Current.Conversation != Choice.Conversation)
	{
		// Its timeout waits too, so the player gets the full window once it is shown.
		if (UDirLabConversation* Queued = Choice.Conversation.Get()) { Waiting.AddUnique(Queued); Queued->HoldChoiceTimeout(true); }
		return;
	}
	Waiting.Remove(Choice.Conversation);
	if (UDirLabConversation* Shown = Choice.Conversation.Get()) Shown->HoldChoiceTimeout(false);
	Current = Choice;
	Selected = 0;
	BuildRows();
	SetVisibility(ESlateVisibility::Visible);
	if (APlayerController* Player = GetOwningPlayer()) SetUserFocus(Player);
	BP_OnChoiceOpened(Current);
}

void UDirLabChoiceWidget::PresentChoiceEnded_Implementation(UDirLabConversation* Conversation, EDirLabChoiceEndReason Reason)
{
	if (Current.Conversation.Get() != Conversation)
	{
		// A waiting choice closed before it was shown (interrupted, its conversation ended).
		Waiting.Remove(Conversation);
		return;
	}
	Current = FDirLabChoiceView();
	RowTexts.Reset();
	BP_OnChoiceClosed(Reason);
	// The next conversation still waiting in its choice gets the widget.
	while (!Waiting.IsEmpty())
	{
		const TWeakObjectPtr<UDirLabConversation> Next = Waiting[0];
		Waiting.RemoveAt(0);
		FDirLabChoiceView View;
		if (UDirLabConversation* NextConversation = Next.Get(); NextConversation && NextConversation->GetChoiceView(View))
		{
			PresentChoice_Implementation(View);
			return;
		}
	}
	SetVisibility(ESlateVisibility::Collapsed);
	// Low: the widget took the keyboard/gamepad focus for the choice; give it back to the game viewport.
	if (HasAnyUserFocus() && FSlateApplication::IsInitialized()) FSlateApplication::Get().SetAllUserFocusToGameViewport();
}

bool UDirLabChoiceWidget::ChooseNumber(int32 Number)
{
	if (!IsChoiceOpen() || !Current.Options.IsValidIndex(Number - 1)) return false;
	UDirLabConversation* Conversation = Current.Conversation.Get();
	// ChooseById ends the choice (PresentChoiceEnded clears Current) and may run the script on.
	return Conversation && Conversation->ChooseById(Current.Options[Number - 1].OptionId);
}

void UDirLabChoiceWidget::SelectNext()
{
	if (!IsChoiceOpen()) return;
	Selected = (Selected + 1) % Current.Options.Num();
	RefreshSelection();
	BP_OnSelectionChanged(Selected);
}

void UDirLabChoiceWidget::SelectPrevious()
{
	if (!IsChoiceOpen()) return;
	Selected = (Selected + Current.Options.Num() - 1) % Current.Options.Num();
	RefreshSelection();
	BP_OnSelectionChanged(Selected);
}

bool UDirLabChoiceWidget::ConfirmSelection()
{
	return ChooseNumber(Selected + 1);
}

FReply UDirLabChoiceWidget::NativeOnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	if (!IsChoiceOpen()) return Super::NativeOnKeyDown(InGeometry, InKeyEvent);
	const FKey Key = InKeyEvent.GetKey();
	static const FKey Numbers[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine };
	static const FKey NumPad[] = { EKeys::NumPadOne, EKeys::NumPadTwo, EKeys::NumPadThree, EKeys::NumPadFour, EKeys::NumPadFive, EKeys::NumPadSix, EKeys::NumPadSeven, EKeys::NumPadEight, EKeys::NumPadNine };
	for (int32 Index = 0; Index < 9; ++Index)
	{
		if (Key == Numbers[Index] || Key == NumPad[Index]) return ChooseNumber(Index + 1) ? FReply::Handled() : FReply::Unhandled();
	}
	if (Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Down || Key == EKeys::Gamepad_LeftStick_Down) { SelectNext(); return FReply::Handled(); }
	if (Key == EKeys::Up || Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_LeftStick_Up) { SelectPrevious(); return FReply::Handled(); }
	if (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom) { ConfirmSelection(); return FReply::Handled(); }
	return Super::NativeOnKeyDown(InGeometry, InKeyEvent);
}
