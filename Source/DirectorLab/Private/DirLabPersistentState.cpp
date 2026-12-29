// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabPersistentState.h"

#include "DirLabSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

UDirLabSubsystem* UDirLabPersistentState::LiveWorldDirector() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	UWorld* World = GameInstance ? GameInstance->GetWorld() : nullptr;
	UDirLabSubsystem* Director = World ? World->GetSubsystem<UDirLabSubsystem>() : nullptr;
	return Director && Director->IsAssetsReady() ? Director : nullptr;
}

FDirLabSaveState UDirLabPersistentState::CaptureSaveState() const
{
	if (const UDirLabSubsystem* Director = LiveWorldDirector()) return Director->CaptureSaveState();
	if (bHasPending) return Pending;
	return bHasCarried ? Carried : FDirLabSaveState();
}

bool UDirLabPersistentState::ApplySaveState(const FDirLabSaveState& State, bool bStrict, FString& OutError)
{
	if (UDirLabSubsystem* Director = LiveWorldDirector())
	{
		return Director->ApplySaveState(State, OutError, bStrict ? EDirLabSaveApply::Strict : EDirLabSaveApply::Lenient);
	}
	if (!DirLabSave::ValidateShape(State, OutError)) return false;
	++ExplicitSerial;
	Pending = State;
	PendingMode = bStrict ? EDirLabSaveApply::Strict : EDirLabSaveApply::Lenient;
	bHasPending = true;
	// A loaded save replaces whatever the previous level left.
	bHasCarried = false;
	Carried = FDirLabSaveState();
	return true;
}

void UDirLabPersistentState::ResetForNewGame()
{
	++ExplicitSerial;
	Pending = FDirLabSaveState();
	Carried = FDirLabSaveState();
	bHasPending = false;
	bHasCarried = false;
	if (UDirLabSubsystem* Director = LiveWorldDirector())
	{
		FString Error;
		Director->ApplySaveState(FDirLabSaveState(), Error, EDirLabSaveApply::Lenient);
	}
}

void UDirLabPersistentState::Carry(const FDirLabSaveState& State)
{
	Carried = State;
	bHasCarried = true;
}

bool UDirLabPersistentState::Take(FDirLabSaveState& OutState, EDirLabSaveApply& OutMode)
{
	if (bHasPending)
	{
		OutState = MoveTemp(Pending);
		OutMode = PendingMode;
	}
	else if (bHasCarried)
	{
		OutState = MoveTemp(Carried);
		OutMode = EDirLabSaveApply::Lenient;
	}
	else
	{
		return false;
	}
	Pending = FDirLabSaveState();
	Carried = FDirLabSaveState();
	bHasPending = false;
	bHasCarried = false;
	return true;
}
