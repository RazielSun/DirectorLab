// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabSubtitleWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "DirLabConversation.h"
#include "DirLabSettings.h"

TSharedRef<SWidget> UDirLabSubtitleWidget::RebuildWidget()
{
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
		WidgetTree->RootWidget = Root;
		Rows = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Rows"));
		if (UCanvasPanelSlot* RowsSlot = Root->AddChildToCanvas(Rows))
		{
			RowsSlot->SetAnchors(FAnchors(0.5f, 1.0f));
			RowsSlot->SetAlignment(FVector2D(0.5f, 1.0f));
			RowsSlot->SetPosition(FVector2D(0.0f, -24.0f));
			RowsSlot->SetAutoSize(true);
		}
	}
	SetVisibility(ESlateVisibility::HitTestInvisible);
	return Super::RebuildWidget();
}

void UDirLabSubtitleWidget::Split(const FString& Text, int32 Limit, TArray<FString>& Out)
{
	Out.Reset();
	if (Text.Len() <= Limit) { Out.Add(Text); return; }
	// Sentence chunks (., !, ?, …), merged while they fit the limit.
	FString Current;
	FString Sentence;
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		Sentence.AppendChar(Text[Index]);
		const TCHAR C = Text[Index];
		const bool bEnd = (C == TEXT('.') || C == TEXT('!') || C == TEXT('?') || C == 0x2026) && (Index + 1 == Text.Len() || FChar::IsWhitespace(Text[Index + 1]));
		if (!bEnd && Index + 1 < Text.Len()) continue;
		Sentence.TrimStartAndEndInline();
		if (!Current.IsEmpty() && Current.Len() + 1 + Sentence.Len() > Limit) { Out.Add(Current); Current.Reset(); }
		Current = Current.IsEmpty() ? Sentence : Current + TEXT(" ") + Sentence;
		Sentence.Reset();
	}
	if (!Current.IsEmpty()) Out.Add(Current);
}

void UDirLabSubtitleWidget::PresentLine_Implementation(UDirLabConversation* Conversation, const FDirLabLineView& Line)
{
	Active.RemoveAll([Conversation](const FRow& Row) { return Row.Conversation.Get() == Conversation; });
	FRow& Row = Active.AddDefaulted_GetRef();
	Row.Conversation = Conversation;
	Row.LineId = Line.LineId;
	Row.Speaker = Line.SpeakerDisplay;
	Row.Color = Line.SpeakerColor;
	Row.Duration = FMath::Max(Line.Duration, 0.1f);
	Split(Line.Text.ToString(), FMath::Max(20, ChunkCharacters), Row.Chunks);
	// Each chunk gets time in proportion to its length.
	int32 Total = 0;
	for (const FString& Chunk : Row.Chunks) Total += FMath::Max(1, Chunk.Len());
	float End = 0.0f;
	for (const FString& Chunk : Row.Chunks)
	{
		End += Row.Duration * static_cast<float>(FMath::Max(1, Chunk.Len())) / static_cast<float>(FMath::Max(1, Total));
		Row.ChunkEnds.Add(End);
	}
	const int32 Pool = FMath::Max(1, GetDefault<UDirLabSettings>()->SubtitleRowPool);
	while (Active.Num() > Pool) Active.RemoveAt(0);
	Rebuild();
}

void UDirLabSubtitleWidget::PresentLineEnded_Implementation(UDirLabConversation* Conversation, FName LineId, EDirLabLineEndReason)
{
	if (Active.RemoveAll([Conversation, LineId](const FRow& Row) { return Row.Conversation.Get() == Conversation && Row.LineId == LineId; }) > 0) Rebuild();
}

void UDirLabSubtitleWidget::PresentConversationEnded_Implementation(UDirLabConversation* Conversation, EDirLabEndReason)
{
	if (Active.RemoveAll([Conversation](const FRow& Row) { return Row.Conversation.Get() == Conversation; }) > 0) Rebuild();
}

void UDirLabSubtitleWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	bool bChanged = false;
	for (FRow& Row : Active)
	{
		const UDirLabConversation* Conversation = Row.Conversation.Get();
		// The conversation's own clock (pauses and time scale included) when it still shows this line.
		Row.Elapsed = Conversation && Conversation->GetLineView().LineId == Row.LineId ? Conversation->GetLineView().Elapsed : Row.Elapsed + InDeltaTime;
		int32 Chunk = Row.ChunkEnds.IndexOfByPredicate([&Row](float End) { return Row.Elapsed < End; });
		if (Chunk == INDEX_NONE) Chunk = Row.Chunks.Num() - 1;
		bChanged |= Chunk != Row.Shown;
	}
	if (bChanged) Rebuild();
}

void UDirLabSubtitleWidget::Rebuild()
{
	if (!Rows || !WidgetTree) return;
	while (RowTexts.Num() < Active.Num())
	{
		UBorder* Back = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
		Back->SetBrushColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f));
		Back->SetPadding(FMargin(10.0f, 4.0f));
		UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		Text->SetAutoWrapText(true);
		Back->SetContent(Text);
		Rows->AddChildToVerticalBox(Back);
		RowTexts.Add(Text);
	}
	for (int32 Index = 0; Index < RowTexts.Num(); ++Index)
	{
		UWidget* Back = Rows->GetChildAt(Index);
		if (!Active.IsValidIndex(Index))
		{
			if (Back) Back->SetVisibility(ESlateVisibility::Collapsed);
			continue;
		}
		FRow& Row = Active[Index];
		int32 Chunk = Row.ChunkEnds.IndexOfByPredicate([&Row](float End) { return Row.Elapsed < End; });
		if (Chunk == INDEX_NONE) Chunk = Row.Chunks.Num() - 1;
		Row.Shown = Chunk;
		const FText Body = Row.Chunks.IsValidIndex(Chunk) ? FText::FromString(Row.Chunks[Chunk]) : FText::GetEmpty();
		RowTexts[Index]->SetText(Row.Speaker.IsEmpty() ? Body : FText::Format(NSLOCTEXT("DirectorLabUI", "Subtitle", "{0}: {1}"), Row.Speaker, Body));
		RowTexts[Index]->SetColorAndOpacity(FSlateColor(Row.Color));
		if (Back) Back->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	BP_OnRowsChanged();
}

TArray<FText> UDirLabSubtitleWidget::GetShownTexts() const
{
	TArray<FText> Out;
	for (int32 Index = 0; Index < Active.Num() && Index < RowTexts.Num(); ++Index) if (RowTexts[Index]) Out.Add(RowTexts[Index]->GetText());
	return Out;
}
