// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirector.h"
#include "DirLabSubsystem.h"

/** In-memory director for trace specs: config and screenplays come from inline `.director.ng` / `.dlg.ng` text through the
 *  real front-ends, the director is seeded with 7 and time only moves through Tick. One line lasts exactly one second. */
class FDirLabDirectorFixture
{
public:
	/** `ConfigBody` is appended to a director(...) declaration; pass channel/pool/profile lines. */
	explicit FDirLabDirectorFixture(const FString& ConfigBody, int32 Seed = 7);
	~FDirLabDirectorFixture();
	bool IsValid() const { return bValid; }

	/** `Nodes` are node declarations without the header. Registers the script as /Test/<Name>.<Name>. */
	bool AddScript(const FString& Name, const FString& Nodes);
	static FString Node(const FString& Id, const FString& Args, const FString& Body);
	/** `Lines` lines spoken by `Speaker`, ids unique per node. */
	static FString Lines(const FString& Speaker, int32 Count, const FString& IdPrefix = TEXT("l"));

	void Trigger(FName Concept, const TMap<FName, FName>& RoleSpeakerIds = TMap<FName, FName>(), const FVector& Origin = FVector::ZeroVector);
	void Tick(float Dt = 0.5f, int32 Count = 1);
	/** Ticks long enough for any conversation here to start, finish and be serviced. */
	void RunToIdle() { Tick(0.5f, 8); }
	void SetFlag(const TCHAR* Name, bool bValue);
	int32 Mark() const;
	/** "Kind:node[:reason]" entries, seed excluded, from `Mark` on. */
	TArray<FString> TraceKinds(int32 FromMark = 0) const;
	static FString Join(const TArray<FString>& Items) { return FString::Join(Items, TEXT("|")); }
	FString RuleId(const FString& Script, const FString& Node) const { return FString::Printf(TEXT("/Test/%s.%s:%s"), *Script, *Script, *Node); }
	double TimeOf(EDirLabTraceKind Kind, const FString& Node, int32 Occurrence = 0) const;

	UDirLabSubsystem* Subsystem = nullptr;
	UDirLabDirector* Director = nullptr;
	FDirLabDirectorConfig Config;

private:
	bool bValid = false;
};
