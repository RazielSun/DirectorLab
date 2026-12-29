// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "DirLabUISubsystem.generated.h"

class UDirLabChoiceWidget;
class UDirLabSubtitleWidget;
class UUserWidget;

/**
 * Shows the default presenters (DirLabSettings: bShowDefaultChoiceUI, bShowDefaultSubtitles, ChoiceWidgetClass,
 * SubtitleWidgetClass) for the first local player of a game world once it has one, and registers them with the
 * DirectorLab subsystem. A project with its own UI turns the settings off and registers its own presenters.
 */
UCLASS()
class DIRECTORLABUI_API UDirLabUISubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override { return false; }
	UFUNCTION(BlueprintPure, Category = "DirectorLab") UUserWidget* GetChoiceWidget() const { return ChoiceWidget; }
	UFUNCTION(BlueprintPure, Category = "DirectorLab") UUserWidget* GetSubtitleWidget() const { return SubtitleWidget; }
private:
	UUserWidget* Create(class APlayerController* Player, const struct FSoftClassPath& Override, UClass* Default);
	UPROPERTY(Transient) TObjectPtr<UUserWidget> ChoiceWidget;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> SubtitleWidget;
	bool bDone = false;
};
