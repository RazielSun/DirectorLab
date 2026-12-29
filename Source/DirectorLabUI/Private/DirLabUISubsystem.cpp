// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabUISubsystem.h"

#include "Blueprint/UserWidget.h"
#include "DirLabChoiceWidget.h"
#include "DirLabPresentation.h"
#include "DirLabSettings.h"
#include "DirLabSubtitleWidget.h"
#include "DirLabSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, DirectorLabUI)

bool UDirLabUISubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	// No UI on a dedicated server (in PIE IsRunningDedicatedServer() is false there; the world's net mode is not).
	return World && World->IsGameWorld() && !IsRunningDedicatedServer() && World->GetNetMode() != NM_DedicatedServer
		&& (Settings->bShowDefaultChoiceUI || Settings->bShowDefaultSubtitles) && Settings->AllowsWorld(*World);
}

TStatId UDirLabUISubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UDirLabUISubsystem, STATGROUP_Tickables);
}

UUserWidget* UDirLabUISubsystem::Create(APlayerController* Player, const FSoftClassPath& Override, UClass* Default)
{
	UClass* Class = Override.IsValid() ? Override.TryLoadClass<UUserWidget>() : nullptr;
	if (Override.IsValid() && !Class) UE_LOG(LogTemp, Warning, TEXT("DirectorLabUI: widget class %s not found, using the default"), *Override.ToString());
	if (!Class) Class = Default;
	UUserWidget* Widget = CreateWidget<UUserWidget>(Player, Class);
	if (!Widget) return nullptr;
	Widget->AddToPlayerScreen(50);
	if (UDirLabSubsystem* Director = GetWorld()->GetSubsystem<UDirLabSubsystem>())
	{
		if (!Director->RegisterPresenter(Widget)) UE_LOG(LogTemp, Warning, TEXT("DirectorLabUI: %s does not implement IDirLabPresenter"), *Class->GetName());
	}
	return Widget;
}

void UDirLabUISubsystem::Tick(float)
{
	// Widgets need a local player controller; wait for the first one. Split-screen: the widgets belong to the first local
	// player (the choice is one decision; a project that wants one per player registers its own presenters).
	if (bDone) return;
	UWorld* World = GetWorld();
	if (!World) return;
	// A dormant DirectorLab shows nothing; the presenters come with the first activation.
	if (GetDefault<UDirLabSettings>()->bActivateOnRequest)
	{
		const UDirLabSubsystem* Director = World->GetSubsystem<UDirLabSubsystem>();
		if (!Director || !Director->IsActivated()) return;
	}
	APlayerController* Player = nullptr;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (APlayerController* Candidate = It->Get(); Candidate && Candidate->IsLocalController() && Candidate->GetLocalPlayer()) { Player = Candidate; break; }
	}
	if (!Player) return;
	bDone = true;
	const UDirLabSettings* Settings = GetDefault<UDirLabSettings>();
	if (Settings->bShowDefaultChoiceUI) ChoiceWidget = Create(Player, Settings->ChoiceWidgetClass, UDirLabChoiceWidget::StaticClass());
	if (Settings->bShowDefaultSubtitles) SubtitleWidget = Create(Player, Settings->SubtitleWidgetClass, UDirLabSubtitleWidget::StaticClass());
	UE_LOG(LogTemp, Display, TEXT("DirectorLabUI: presenters shown (choice %s, subtitles %s)"), *GetNameSafe(ChoiceWidget), *GetNameSafe(SubtitleWidget));
}

void UDirLabUISubsystem::Deinitialize()
{
	if (UDirLabSubsystem* Director = GetWorld() ? GetWorld()->GetSubsystem<UDirLabSubsystem>() : nullptr)
	{
		Director->UnregisterPresenter(ChoiceWidget);
		Director->UnregisterPresenter(SubtitleWidget);
	}
	for (UUserWidget* Widget : { ChoiceWidget.Get(), SubtitleWidget.Get() }) if (Widget) Widget->RemoveFromParent();
	ChoiceWidget = nullptr;
	SubtitleWidget = nullptr;
	Super::Deinitialize();
}
