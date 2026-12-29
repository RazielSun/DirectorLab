// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabStaging.h"
#include "NodeLangExpr.h"
#include "UObject/Interface.h"
#include "DirLabHost.generated.h"

class AActor;

USTRUCT(BlueprintType)
struct DIRECTORLAB_API FDirLabEventArgs
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "DirectorLab") TMap<FName, FString> Values;
};

UINTERFACE()
class DIRECTORLAB_API UDirLabHost : public UInterface
{
	GENERATED_BODY()
};

class DIRECTORLAB_API IDirLabHost
{
	GENERATED_BODY()
public:
	virtual bool IsSpeakerAvailable(FName SpeakerId, const AActor* Actor) const = 0;
	/** Raw target for `$intensity`, in [0,1]. The director owns the smoothing; the default is calm. */
	virtual float GetTargetIntensity() const { return 0.f; }
	virtual AActor* GetListener() const = 0;
	virtual bool ApplyStaging(const FDirLabStagingRequest& Request, FDirLabStagingHandle& OutHandle) = 0;
	virtual void ReleaseStaging(FDirLabStagingHandle Handle) = 0;
	virtual void OnScriptEvent(FName Event, const FDirLabEventArgs& Args) = 0;
	/**
	 * Provider-relative function id. Ref arguments index Refs (an invalid ref is a null actor) and name or string
	 * arguments index ProgramStrings; both tables belong to the caller. Default fails closed until a game host
	 * implements the function set.
	 */
	virtual bool EvaluateFunction(int32 FunctionId, TConstArrayView<FNodeLangExprValue> Args,
		TConstArrayView<FString> ProgramStrings, TConstArrayView<TWeakObjectPtr<UObject>> Refs,
		FNodeLangExprValue& Out) { return false; }
};
