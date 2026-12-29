// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabCanonicalDump.h"

#include "DirLabTypes.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace FDirLabCanonicalDump
{
	TSharedRef<FJsonObject> SortedMap(const TMap<FName, FString>& Map)
	{
		TArray<FName> Keys;
		Map.GetKeys(Keys);
		Keys.Sort(FNameLexicalLess());
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		for (const FName Key : Keys) Object->SetStringField(Key.ToString(), Map[Key]);
		return Object;
	}
}

using namespace FDirLabCanonicalDump;

FString DirLabCanonicalDump(const FDirLabScript& Script)
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("name"), Script.Name.ToString());
	TArray<TSharedPtr<FJsonValue>> Nodes;
	for (const FDirLabNodeEntry& Node : Script.Nodes)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("title"), Node.Title.ToString());
		Object->SetNumberField(TEXT("first"), Node.FirstStep);
		Object->SetObjectField(TEXT("headers"), SortedMap(Node.Headers));
		Nodes.Add(MakeShared<FJsonValueObject>(Object));
	}
	TArray<TSharedPtr<FJsonValue>> Steps;
	for (const FDirLabStep& Step : Script.Steps)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("type"), StaticEnum<EDirLabStepType>()->GetNameStringByValue(static_cast<int64>(Step.Type)));
		Object->SetNumberField(TEXT("index"), Step.Index);
		Object->SetNumberField(TEXT("count"), Step.Count);
		Object->SetNumberField(TEXT("exit"), Step.Exit);
		Object->SetStringField(TEXT("name"), Step.Name.ToString());
		Object->SetStringField(TEXT("expr"), Step.Expression.Source);
		Object->SetObjectField(TEXT("args"), SortedMap(Step.Args));
		Steps.Add(MakeShared<FJsonValueObject>(Object));
	}
	TArray<TSharedPtr<FJsonValue>> Lines;
	for (const FDirLabLine& Line : Script.Lines)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Line.Id.ToString());
		Object->SetStringField(TEXT("speaker"), Line.Speaker.ToString());
		Object->SetStringField(TEXT("text"), Line.Text);
		Object->SetStringField(TEXT("comment"), Line.Comment);
		Object->SetBoolField(TEXT("option"), Line.bIsOption);
		Object->SetObjectField(TEXT("tags"), SortedMap(Line.Tags));
		Lines.Add(MakeShared<FJsonValueObject>(Object));
	}
	TArray<TSharedPtr<FJsonValue>> Options;
	for (const FDirLabOption& Option : Script.Options)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("line"), Option.LineIndex);
		Object->SetStringField(TEXT("if"), Option.Condition.Source);
		Object->SetNumberField(TEXT("target"), Option.TargetStep);
		Options.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("nodes"), Nodes);
	Root->SetArrayField(TEXT("steps"), Steps);
	Root->SetArrayField(TEXT("lines"), Lines);
	Root->SetArrayField(TEXT("options"), Options);
	if (!Script.Variants.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Variants;
		for (const FDirLabVariant& Variant : Script.Variants)
		{
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetNumberField(TEXT("line"), Variant.LineIndex);
			Object->SetNumberField(TEXT("target"), Variant.TargetStep);
			Object->SetNumberField(TEXT("weight"), Variant.Weight);
			Variants.Add(MakeShared<FJsonValueObject>(Object));
		}
		Root->SetArrayField(TEXT("variants"), Variants);
	}
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Root, Writer);
	// LINE_TERMINATOR is CRLF on Windows; the goldens are LF.
	Out.ReplaceInline(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
	return Out;
}
