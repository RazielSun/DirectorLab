// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabDirectorComponent.h"

#include "DirLabCore.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DirLabDirectorComponent)

UDirLabDirectorComponent::UDirLabDirectorComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(false);
}

void UDirLabDirectorComponent::BeginPlay()
{
	Super::BeginPlay();
	if (bActivateOnBeginPlay) ActivateDirector(Activation);
}

void UDirLabDirectorComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	DeactivateDirector();
	Super::EndPlay(EndPlayReason);
}

UDirLabSubsystem* UDirLabDirectorComponent::FindDirector() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UDirLabSubsystem>() : nullptr;
}

bool UDirLabDirectorComponent::ActivateDirector(const FDirLabActivation& InActivation)
{
	if (bActivatedDirector) return true;
	UDirLabSubsystem* Director = FindDirector();
	if (!Director)
	{
		UE_LOG(LogDirLab, Warning, TEXT("%s: no DirectorLab in this world (UDirLabSettings::Maps, dedicated server?); the director stays off"), *GetPathNameSafe(this));
		return false;
	}
	if (Director->IsActivated())
	{
		UE_LOG(LogDirLab, Verbose, TEXT("%s: DirectorLab is already active; it belongs to whoever activated it"), *GetPathNameSafe(this));
		return false;
	}
	Director->Activate(InActivation);
	bActivatedDirector = Director->IsActivated();
	return bActivatedDirector;
}

void UDirLabDirectorComponent::DeactivateDirector()
{
	if (!bActivatedDirector) return;
	bActivatedDirector = false;
	if (UDirLabSubsystem* Director = FindDirector()) Director->Deactivate();
}
