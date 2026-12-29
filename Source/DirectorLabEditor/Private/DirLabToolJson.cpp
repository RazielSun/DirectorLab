// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabToolJson.h"

#include "DirLabCore.h"
#include "DirLabDirectorConfig.h"
#include "DirLabEnvironment.h"
#include "DirLabFunctionProvider.h"
#include "DirLabTypes.h"
#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace DirLabToolJsonPrivate
{
	FString TypeName(const FNodeLangTypeDesc& Type, const TArray<TPair<FName, TArray<FName>>>& Enums)
	{
		auto Name = [&Enums](ENodeLangExprType T, int32 EnumId) -> FString
		{
			switch (T)
			{
			case ENodeLangExprType::Bool: return TEXT("bool");
			case ENodeLangExprType::Number: return TEXT("number");
			case ENodeLangExprType::String: return TEXT("string");
			case ENodeLangExprType::Name: return TEXT("name");
			case ENodeLangExprType::Ref: return TEXT("ref");
			case ENodeLangExprType::Enum: return Enums.IsValidIndex(EnumId) ? Enums[EnumId].Key.ToString() : TEXT("enum");
			case ENodeLangExprType::List: return TEXT("list");
			default: return TEXT("none");
			}
		};
		FString Text = Type.Type == ENodeLangExprType::List ? FString::Printf(TEXT("list<%s>"), *Name(Type.Element, Type.EnumId)) : Name(Type.Type, Type.EnumId);
		if (Type.bOptional) Text += TEXT("?");
		return Text;
	}

	FString Print(const TSharedRef<FJsonObject>& Object, bool bPretty)
	{
		FString Out;
		if (bPretty)
		{
			const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
			FJsonSerializer::Serialize(Object, Writer);
			// The pretty policy ends lines with LINE_TERMINATOR (CRLF on Windows); tool output and dumps are LF everywhere.
			Out.ReplaceInline(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
		}
		else
		{
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
			FJsonSerializer::Serialize(Object, Writer);
		}
		return Out;
	}

	TArray<TSharedPtr<FJsonValue>> Strings(const TArray<FString>& Values)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		for (const FString& Value : Values) Out.Add(MakeShared<FJsonValueString>(Value));
		return Out;
	}
}

FString DirLabToolJson::CodeFor(const FNodeLangDiagnostic& Diagnostic)
{
	uint32 Hash = 2166136261u;
	TCHAR Quote = 0;
	for (const TCHAR C : Diagnostic.Message)
	{
		if (Quote) { if (C == Quote) Quote = 0; continue; }
		if (C == '\'' || C == '`' || C == '"') { Quote = C; continue; }
		if (FChar::IsDigit(C)) continue;
		Hash = (Hash ^ static_cast<uint32>(FChar::ToLower(C))) * 16777619u;
	}
	return FString::Printf(TEXT("DL%04u"), Hash % 10000u);
}

FString DirLabToolJson::DiagnosticLine(const FNodeLangDiagnostic& Diagnostic)
{
	TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("code"), CodeFor(Diagnostic));
	Object->SetStringField(TEXT("severity"), Diagnostic.Severity == ENodeLangSeverity::Error ? TEXT("error") : TEXT("warning"));
	Object->SetStringField(TEXT("file"), Diagnostic.File);
	Object->SetNumberField(TEXT("line"), Diagnostic.Line);
	Object->SetNumberField(TEXT("col"), Diagnostic.ByteColumn);
	Object->SetNumberField(TEXT("length"), 0);
	Object->SetStringField(TEXT("message"), Diagnostic.Message);
	return DirLabToolJsonPrivate::Print(Object, false);
}

FString DirLabToolJson::DiagnosticLines(const TArray<FNodeLangDiagnostic>& Diagnostics)
{
	FString Out;
	for (const FNodeLangDiagnostic& Diagnostic : Diagnostics) Out += DiagnosticLine(Diagnostic) + TEXT("\n");
	return Out;
}

bool DirLabToolJson::EnvironmentJson(const FDirLabDirectorConfig& Config, FString& OutJson, FString& OutHash, TArray<FNodeLangDiagnostic>& Diagnostics)
{
	using namespace DirLabToolJsonPrivate;
	FNodeLangEnvironment Environment;
	FDirLabEnvironmentInfo Info;
	if (!DirLabBuildEnvironment(Config, Environment, Info, Diagnostics)) return false;
	// Every provider (namespaced names as expressions write them); the environment built above already succeeded.
	TArray<TPair<FName, TArray<FName>>> Enums;
	TArray<FDirLabFunctionSignature> Functions;
	FDirLabEnvironmentInfo Identity;
	TArray<FNodeLangDiagnostic> Ignored;
	DirLabCollectProviderDeclarations(Enums, Functions, nullptr, Identity, Ignored);

	OutHash = FString::Printf(TEXT("%016llx"), Info.Hash);
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("hash"), OutHash);
	TSharedRef<FJsonObject> ProviderObject = MakeShared<FJsonObject>();
	ProviderObject->SetStringField(TEXT("id"), Info.ProviderId.ToString());
	ProviderObject->SetNumberField(TEXT("version"), Info.ProviderVersion);
	ProviderObject->SetStringField(TEXT("signatureHash"), FString::Printf(TEXT("%016llx"), Info.SignatureHash));
	Root->SetObjectField(TEXT("provider"), ProviderObject);

	TArray<TSharedPtr<FJsonValue>> Facts;
	for (const FDirLabFactDef& Fact : Config.Facts)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("name"), Fact.Name.ToString());
		Object->SetStringField(TEXT("type"), TypeName(Fact.ToNodeLangType(), Enums));
		Object->SetBoolField(TEXT("persist"), Fact.bPersist);
		Object->SetNumberField(TEXT("ttl"), Fact.Ttl);
		Object->SetBoolField(TEXT("optional"), Fact.bOptional);
		Facts.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("facts"), Facts);

	TArray<TSharedPtr<FJsonValue>> EnumValues;
	for (const TPair<FName, TArray<FName>>& Enum : Enums)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("name"), Enum.Key.ToString());
		TArray<FString> Values;
		for (const FName Value : Enum.Value) Values.Add(Value.ToString());
		Object->SetArrayField(TEXT("values"), Strings(Values));
		EnumValues.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("enums"), EnumValues);

	TArray<TSharedPtr<FJsonValue>> FunctionValues;
	for (const FDirLabFunctionSignature& Function : Functions)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("name"), Function.Name.ToString());
		TArray<FString> Params;
		for (const FNodeLangTypeDesc& Param : Function.Params) Params.Add(TypeName(Param, Enums));
		Object->SetArrayField(TEXT("params"), Strings(Params));
		Object->SetStringField(TEXT("result"), TypeName(Function.Result, Enums));
		FunctionValues.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("functions"), FunctionValues);
	OutJson = Print(Root, true) + TEXT("\n");
	return true;
}

FString DirLabToolJson::GraphJson(const FDirLabScript& Script, const FString& File, const FDirLabDirectorConfig& Config)
{
	using namespace DirLabToolJsonPrivate;
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	// Versioned: the VS Code extension refuses a dump of another schema with a clear message.
	Root->SetStringField(TEXT("schema"), TEXT("dirlab.dump/1"));
	Root->SetStringField(TEXT("file"), File);
	Root->SetStringField(TEXT("name"), Script.Name.ToString());

	TArray<TSharedPtr<FJsonValue>> Nodes;
	TArray<TSharedPtr<FJsonValue>> Paths;
	for (const FDirLabNodeEntry& Node : Script.Nodes)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("title"), Node.Title.ToString());
		Object->SetNumberField(TEXT("line"), Node.SourceLine);
		Object->SetNumberField(TEXT("firstStep"), Node.FirstStep);
		Nodes.Add(MakeShared<FJsonValueObject>(Object));

		const FDirLabPathReport Report = DirLab::EnumeratePaths(Script, Node.Title);
		TSharedRef<FJsonObject> PathObject = MakeShared<FJsonObject>();
		PathObject->SetStringField(TEXT("node"), Node.Title.ToString());
		PathObject->SetBoolField(TEXT("hitLimit"), Report.bHitPathLimit);
		TArray<TSharedPtr<FJsonValue>> List;
		for (const FDirLabPath& Path : Report.Paths)
		{
			TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			TArray<FString> Ids;
			for (const FName Id : Path.LineIds) Ids.Add(Id.ToString());
			Item->SetArrayField(TEXT("lines"), Strings(Ids));
			Item->SetArrayField(TEXT("decisions"), Strings(Path.Decisions));
			Item->SetBoolField(TEXT("truncated"), Path.bTruncated);
			Item->SetBoolField(TEXT("looped"), Path.bLooped);
			List.Add(MakeShared<FJsonValueObject>(Item));
		}
		PathObject->SetArrayField(TEXT("paths"), List);
		TArray<FString> Unreached;
		for (const FName Id : Report.UnreachedLines) Unreached.Add(Id.ToString());
		PathObject->SetArrayField(TEXT("unreached"), Strings(Unreached));
		Paths.Add(MakeShared<FJsonValueObject>(PathObject));
	}
	Root->SetArrayField(TEXT("nodes"), Nodes);

	TArray<TSharedPtr<FJsonValue>> Steps;
	TSet<FString> Variables;
	for (int32 Index = 0; Index < Script.Steps.Num(); ++Index)
	{
		const FDirLabStep& Step = Script.Steps[Index];
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("index"), Index);
		Object->SetStringField(TEXT("type"), StaticEnum<EDirLabStepType>()->GetNameStringByValue(static_cast<int64>(Step.Type)));
		Object->SetNumberField(TEXT("line"), Step.SourceLine);
		Object->SetNumberField(TEXT("target"), Step.Index);
		Object->SetNumberField(TEXT("count"), Step.Count);
		Object->SetNumberField(TEXT("exit"), Step.Exit);
		Object->SetStringField(TEXT("name"), Step.Name.IsNone() ? FString() : Step.Name.ToString());
		Object->SetStringField(TEXT("expr"), Step.Expression.Source);
		if (Step.Type == EDirLabStepType::Set && !Step.Name.IsNone()) Variables.Add(Step.Name.ToString());
		Steps.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("steps"), Steps);

	TArray<TSharedPtr<FJsonValue>> Lines;
	for (const FDirLabLine& Line : Script.Lines)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), Line.Id.ToString());
		Object->SetStringField(TEXT("speaker"), Line.Speaker.IsNone() ? FString() : Line.Speaker.ToString());
		Object->SetStringField(TEXT("text"), Line.Text);
		Object->SetBoolField(TEXT("option"), Line.bIsOption);
		Object->SetNumberField(TEXT("line"), Line.SourceLine);
		Lines.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("lines"), Lines);

	TArray<TSharedPtr<FJsonValue>> Options;
	for (const FDirLabOption& Option : Script.Options)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("line"), Option.LineIndex);
		Object->SetStringField(TEXT("if"), Option.Condition.Source);
		Object->SetNumberField(TEXT("target"), Option.TargetStep);
		Options.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("options"), Options);

	// A VariantSelect step's Index/Count address this table, as a Choice's address options.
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

	TArray<FString> VariableList = Variables.Array();
	VariableList.Sort();
	Root->SetArrayField(TEXT("variables"), Strings(VariableList));
	TArray<TSharedPtr<FJsonValue>> Facts;
	const TArray<TPair<FName, TArray<FName>>> NoEnums;
	for (const FDirLabFactDef& Fact : Config.Facts)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("name"), Fact.Name.ToString());
		Object->SetStringField(TEXT("type"), TypeName(Fact.ToNodeLangType(), NoEnums));
		Facts.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("facts"), Facts);
	Root->SetArrayField(TEXT("paths"), Paths);
	return Print(Root, true) + TEXT("\n");
}
