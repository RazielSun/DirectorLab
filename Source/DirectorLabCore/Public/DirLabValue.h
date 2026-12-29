// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabValue.generated.h"

/** Save/host-boundary value. Compiled expressions use FNodeLangExprValue internally. */
USTRUCT(BlueprintType)
struct DIRECTORLABCORE_API FDirLabValue
{
	GENERATED_BODY()
	enum class EType : uint8 { None, Bool, Number, String, Name };
	EType Type = EType::None;
	bool B = false;
	double N = 0.0;
	FString S;
	static FDirLabValue Bool(bool V) { FDirLabValue R; R.Type = EType::Bool; R.B = V; return R; }
	static FDirLabValue Number(double V) { FDirLabValue R; R.Type = EType::Number; R.N = V; return R; }
	static FDirLabValue String(const FString& V) { FDirLabValue R; R.Type = EType::String; R.S = V; return R; }
	static FDirLabValue Name(FName V) { FDirLabValue R; R.Type = EType::Name; R.S = V.ToString(); return R; }
	bool AsBool() const;
	double AsNumber() const;
	FString ToString() const;
	bool Equals(const FDirLabValue& Other) const;
};
