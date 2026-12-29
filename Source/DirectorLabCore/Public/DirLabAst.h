// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

using FDirLabPairs = TArray<TPair<FString, FString>>;

enum class EDirLabAstKind : uint8 { Line, Choice, If, Set, Jump, Event, Command, End };
struct FDirLabAstOption;
struct FDirLabAstBranch;

struct DIRECTORLABCORE_API FDirLabAstStmt
{
	EDirLabAstKind Kind = EDirLabAstKind::Line;
	int32 SourceLine = 0;
	FString Path;
	FString Speaker;
	FString Text;
	FString Id;
	FString Comment;
	FDirLabPairs Tags;
	TArray<FDirLabAstOption> Options;
	TArray<FDirLabAstBranch> Branches;
	FString Var;
	FString Expr;
	FString Target;
	FString Name;
	FDirLabPairs Args;
};

struct DIRECTORLABCORE_API FDirLabAstOption
{
	FString Text;
	FString Id;
	FString Comment;
	FString Condition;
	/** Trailing `[key=value ...]` after the option text (same grammar as line tags). */
	FDirLabPairs Tags;
	int32 SourceLine = 0;
	FString Path;
	TArray<FDirLabAstStmt> Body;
};

struct DIRECTORLABCORE_API FDirLabAstBranch
{
	FString Condition;
	int32 SourceLine = 0;
	TArray<FDirLabAstStmt> Body;
};

struct DIRECTORLABCORE_API FDirLabAstNode
{
	FString Title;
	int32 SourceLine = 0;
	FDirLabPairs Headers;
	TArray<FDirLabAstStmt> Body;
};

struct DIRECTORLABCORE_API FDirLabAstDocument
{
	FString Name;
	TArray<FDirLabAstNode> Nodes;
};

struct DIRECTORLABCORE_API FDirLabDiagnostic
{
	bool bError = true;
	int32 Line = 0;
	int32 Column = 0;
	FString Path;
	FString Message;
	FString ToString(const FString& File) const;
};

struct DIRECTORLABCORE_API FDirLabParseResult
{
	FDirLabAstDocument Doc;
	TArray<FDirLabDiagnostic> Diagnostics;
	bool HasErrors() const;
	void Error(int32 Line, int32 Column, const FString& Message, const FString& Path = FString());
	void Warning(int32 Line, int32 Column, const FString& Message, const FString& Path = FString());
};
