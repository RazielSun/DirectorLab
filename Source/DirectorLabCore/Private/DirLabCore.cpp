// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabCore.h"

DEFINE_LOG_CATEGORY(LogDirLab);

FString FDirLabDiagnostic::ToString(const FString& File) const
{
	const FString Where = Line > 0 ? FString::Printf(TEXT("%s:%d"), *File, Line) : File;
	return FString::Printf(TEXT("%s: %s: %s"), *Where, bError ? TEXT("error") : TEXT("warning"), *Message);
}

bool FDirLabParseResult::HasErrors() const
{
	return Diagnostics.ContainsByPredicate([](const FDirLabDiagnostic& D) { return D.bError; });
}

void FDirLabParseResult::Error(int32 InLine, int32 InColumn, const FString& InMessage, const FString& InPath)
{
	FDirLabDiagnostic& D = Diagnostics.AddDefaulted_GetRef();
	D.Line = InLine;
	D.Column = InColumn;
	D.Message = InMessage;
	D.Path = InPath;
}

void FDirLabParseResult::Warning(int32 InLine, int32 InColumn, const FString& InMessage, const FString& InPath)
{
	Error(InLine, InColumn, InMessage, InPath);
	Diagnostics.Last().bError = false;
}

int32 FDirLabScript::FindNode(FName Title) const
{
	if (Title.IsNone()) return Nodes.IsEmpty() ? INDEX_NONE : Nodes[0].FirstStep;
	for (const FDirLabNodeEntry& Node : Nodes) if (Node.Title == Title) return Node.FirstStep;
	return INDEX_NONE;
}

int32 FDirLabScript::FindLine(FName LineId) const
{
	return Lines.IndexOfByPredicate([LineId](const FDirLabLine& Line) { return Line.Id == LineId; });
}
