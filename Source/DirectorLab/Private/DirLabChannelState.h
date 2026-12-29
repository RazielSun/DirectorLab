// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirector.h"

class UDirLabConversation;

struct FDirLabQueued
{
	FDirLabRuleId Rule;
	FDirLabTriggerRequest Request;
	FString DuplicateKey;
	int32 Priority = 0;
	uint64 EnqueueSeq = 0;
	double ExpireAt = TNumericLimits<double>::Max();
	bool bChained = false;
};

struct FDirLabChannelState
{
	TArray<TObjectPtr<UDirLabConversation>> Active;
	/** Sorted priority descending, then EnqueueSeq ascending. */
	TArray<FDirLabQueued> Queue;
	/** LIFO: the most recently displaced conversation is the last element. */
	TArray<TObjectPtr<UDirLabConversation>> InterruptedStack;
	double GapUntil = 0.0;
	bool bHeld = false;
};
