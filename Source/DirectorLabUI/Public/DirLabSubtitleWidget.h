// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "DirLabPresentation.h"
#include "DirLabSubtitleWidget.generated.h"

class UTextBlock;
class UVerticalBox;

/**
 * Default subtitles presenter: one row per conversation with a line on screen, "Speaker: text" in the speaker's
 * colour, at most DirLabSettings::SubtitleRowPool rows (oldest dropped). A long line is shown in sentence chunks timed
 * over its duration (the voice length when there is one). Built in C++; subclass to restyle (BP_OnRowsChanged).
 */
UCLASS()
class DIRECTORLABUI_API UDirLabSubtitleWidget : public UUserWidget, public IDirLabPresenter
{
	GENERATED_BODY()
public:
	virtual void PresentLine_Implementation(UDirLabConversation* Conversation, const FDirLabLineView& Line) override;
	virtual void PresentLineEnded_Implementation(UDirLabConversation* Conversation, FName LineId, EDirLabLineEndReason Reason) override;
	virtual void PresentConversationEnded_Implementation(UDirLabConversation* Conversation, EDirLabEndReason Reason) override;

	/** The texts shown now, top to bottom (tests, custom skins). */
	UFUNCTION(BlueprintPure, Category = "DirectorLab") TArray<FText> GetShownTexts() const;
	UFUNCTION(BlueprintImplementableEvent, Category = "DirectorLab") void BP_OnRowsChanged();
	/** Characters above which a line is split into chunks. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DirectorLab") int32 ChunkCharacters = 110;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
private:
	struct FRow
	{
		TWeakObjectPtr<UDirLabConversation> Conversation;
		FName LineId;
		FText Speaker;
		FLinearColor Color = FLinearColor::White;
		TArray<FString> Chunks;
		TArray<float> ChunkEnds;
		float Duration = 0.0f;
		float Elapsed = 0.0f;
		int32 Shown = INDEX_NONE;
	};
	void Rebuild();
	static void Split(const FString& Text, int32 Limit, TArray<FString>& Out);
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Rows;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> RowTexts;
	TArray<FRow> Active;
};
