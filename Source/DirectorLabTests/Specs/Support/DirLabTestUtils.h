// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "DirLabDirectorConfig.h"
#include "DirLabFrontEnd.h"

namespace DirLabTest
{
	inline TArray<uint8> Utf8(const FString& Source, bool bBom = false)
	{
		TArray<uint8> Bytes;
		if (bBom) Bytes.Append({0xEF, 0xBB, 0xBF});
		const FTCHARToUTF8 Converted(*Source, Source.Len());
		Bytes.Append(reinterpret_cast<const uint8*>(Converted.Get()), Converted.Length());
		return Bytes;
	}

	inline FDirLabDirectorConfig BoolXConfig()
	{
		FDirLabDirectorConfig Config;
		FDirLabFactDef& Fact = Config.Facts.AddDefaulted_GetRef();
		Fact.Name = TEXT("x");
		Fact.Type = EDirLabFactType::Bool;
		return Config;
	}

	inline FDirLabCompileResult Compile(const FString& Body, const FString& Args = FString(), const FString& Node = TEXT("start"),
		const FDirLabDirectorConfig& Config = BoolXConfig())
	{
		const FString Source = FString::Printf(TEXT("#! nodelang 0.4 directorlab\n%s = node(%s) \"\"\"\n%s\"\"\"\n"), *Node, *Args, *Body);
		return DirLabCompileScreenplay(Utf8(Source), TEXT("test.dlg.ng"), Config);
	}
}
