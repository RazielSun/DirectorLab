// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabEnvironment.h"

#include "DirLabFunctionProvider.h"

namespace DirLabEnvironmentPrivate
{
	void AddDiagnostic(TArray<FNodeLangDiagnostic>& Diags, const FString& Message)
	{
		FNodeLangDiagnostic& D = Diags.AddDefaulted_GetRef();
		D.Severity = ENodeLangSeverity::Error;
		D.File = TEXT("<environment>");
		D.Line = 1;
		D.ByteColumn = 1;
		D.Message = Message;
	}

	uint64 HashString(uint64 Hash, const FString& Text)
	{
		const FTCHARToUTF8 Utf8(*Text);
		for (int32 I = 0; I < Utf8.Length(); ++I) { Hash ^= static_cast<uint8>(Utf8.Get()[I]); Hash *= 1099511628211ull; }
		return Hash;
	}

	FString TypeText(const FNodeLangTypeDesc& Type)
	{
		return FString::Printf(TEXT("%d:%d:%d:%d"), static_cast<int32>(Type.Type), Type.EnumId, static_cast<int32>(Type.Element), Type.bOptional ? 1 : 0);
	}

	/** FName compares without case but prints the case it was first created with in this process (the editor and a
	 *  packaged game differ), so a hash over FName text hashes it lowercased, matching how the names compare. */
	FString NameKey(const FName Name)
	{
		return Name.ToString().ToLower();
	}

	uint64 SignatureHash(const IDirLabFunctionProvider& Provider)
	{
		uint64 Hash = 14695981039346656037ull;
		TArray<TPair<FName, TArray<FName>>> Enums;
		Provider.GetEnums(Enums);
		for (const TPair<FName, TArray<FName>>& Enum : Enums)
		{
			Hash = HashString(Hash, NameKey(Enum.Key));
			for (const FName Value : Enum.Value) Hash = HashString(Hash, NameKey(Value));
		}
		TArray<FDirLabFunctionSignature> Functions;
		Provider.GetFunctions(Functions);
		for (const FDirLabFunctionSignature& Function : Functions)
		{
			Hash = HashString(Hash, NameKey(Function.Name));
			for (const FNodeLangTypeDesc& Param : Function.Params) Hash = HashString(Hash, TypeText(Param));
			Hash = HashString(Hash, TypeText(Function.Result));
		}
		return Hash;
	}

	/** The built-in provider. Declares nothing: facts and has() need no provider, so a project without C++ imports
	 *  and runs. Never registered as a modular feature (registering it would count as "a provider changed"). */
	class FDirLabCoreFunctions final : public IDirLabFunctionProvider
	{
	public:
		virtual FName GetProviderId() const override { return TEXT("DirectorLab.Core"); }
		virtual int32 GetProviderVersion() const override { return 1; }
		virtual void GetEnums(TArray<TPair<FName, TArray<FName>>>& Out) const override {}
		virtual void GetFunctions(TArray<FDirLabFunctionSignature>& Out) const override {}
	};

	FNodeLangTypeDesc Remap(FNodeLangTypeDesc Type, int32 EnumBase)
	{
		const bool bEnum = Type.Type == ENodeLangExprType::Enum || (Type.Type == ENodeLangExprType::List && Type.Element == ENodeLangExprType::Enum);
		if (bEnum) Type.EnumId = static_cast<decltype(Type.EnumId)>(Type.EnumId + EnumBase);
		return Type;
	}

	FName Qualify(const FString& Namespace, FName Name)
	{
		return Namespace.IsEmpty() ? Name : FName(*(Namespace + TEXT(".") + Name.ToString()));
	}
}

const IDirLabFunctionProvider& DirLabCoreFunctionProvider()
{
	static const DirLabEnvironmentPrivate::FDirLabCoreFunctions Core;
	return Core;
}

void DirLabGatherFunctionProviders(TArray<const IDirLabFunctionProvider*>& Out)
{
	Out.Reset();
	IModularFeatures& Features = IModularFeatures::Get();
	{
		IModularFeatures::FScopedLockModularFeatureList Lock;
		for (const IDirLabFunctionProvider* Provider : Features.GetModularFeatureImplementations<IDirLabFunctionProvider>(IDirLabFunctionProvider::GetModularFeatureName()))
		{
			if (Provider) Out.Add(Provider);
		}
	}
	Out.Add(&DirLabCoreFunctionProvider());
	// A stable order whatever the module load order: function ids and the environment hash depend on it.
	Out.StableSort([](const IDirLabFunctionProvider& A, const IDirLabFunctionProvider& B) { return A.GetProviderId().LexicalLess(B.GetProviderId()); });
}

bool DirLabCollectProviderDeclarations(TArray<TPair<FName, TArray<FName>>>& OutEnums, TArray<FDirLabFunctionSignature>& OutFunctions,
	TArray<FDirLabFunctionBinding>* OutBindings, FDirLabEnvironmentInfo& OutIdentity, TArray<FNodeLangDiagnostic>& Diags)
{
	using namespace DirLabEnvironmentPrivate;
	OutEnums.Reset();
	OutFunctions.Reset();
	if (OutBindings) OutBindings->Reset();
	TArray<const IDirLabFunctionProvider*> Providers;
	DirLabGatherFunctionProviders(Providers);
	bool bOk = true;
	// One id per provider: the id names the provider in assets, logs and the environment identity.
	for (int32 Index = 1; Index < Providers.Num(); ++Index)
	{
		if (Providers[Index]->GetProviderId() != Providers[Index - 1]->GetProviderId()) continue;
		AddDiagnostic(Diags, TEXT("duplicate function provider id: ") + Providers[Index]->GetProviderId().ToString());
		bOk = false;
	}
	TArray<const IDirLabFunctionProvider*> Contributing;
	TMap<FName, TArray<FString>> Owners;
	TArray<FName> OwnerOrder;
	auto Own = [&Owners, &OwnerOrder](FName Name, const IDirLabFunctionProvider& Provider)
	{
		TArray<FString>* Found = Owners.Find(Name);
		if (!Found) { OwnerOrder.Add(Name); Found = &Owners.Add(Name); }
		Found->AddUnique(Provider.GetProviderId().ToString());
	};
	for (const IDirLabFunctionProvider* Provider : Providers)
	{
		TArray<TPair<FName, TArray<FName>>> Enums;
		Provider->GetEnums(Enums);
		TArray<FDirLabFunctionSignature> Functions;
		Provider->GetFunctions(Functions);
		if (Enums.IsEmpty() && Functions.IsEmpty()) continue;
		Contributing.Add(Provider);
		const FString Namespace = Provider->GetNamespace();
		const int32 EnumBase = OutEnums.Num();
		for (TPair<FName, TArray<FName>>& Enum : Enums)
		{
			Enum.Key = Qualify(Namespace, Enum.Key);
			Own(Enum.Key, *Provider);
			OutEnums.Add(MoveTemp(Enum));
		}
		for (int32 Index = 0; Index < Functions.Num(); ++Index)
		{
			FDirLabFunctionSignature Function = Functions[Index];
			Function.Name = Qualify(Namespace, Function.Name);
			for (FNodeLangTypeDesc& Param : Function.Params) Param = Remap(Param, EnumBase);
			Function.Result = Remap(Function.Result, EnumBase);
			Own(Function.Name, *Provider);
			if (OutBindings)
			{
				FDirLabFunctionBinding& Binding = OutBindings->AddDefaulted_GetRef();
				Binding.Provider = Provider;
				Binding.Index = Index;
				Binding.Name = Function.Name;
			}
			OutFunctions.Add(MoveTemp(Function));
		}
	}
	// Two providers declaring the same name is a composition error that names both (one of them needs a namespace).
	for (const FName Name : OwnerOrder)
	{
		TArray<FString> Ids = Owners.FindChecked(Name);
		if (Ids.Num() < 2) continue;
		Ids.Sort();
		AddDiagnostic(Diags, FString::Printf(TEXT("'%s' is declared by more than one function provider: %s (give one of them a namespace)"),
			*Name.ToString(), *FString::Join(Ids, TEXT(", "))));
		bOk = false;
	}
	// The identity stored in assets. One contributing provider (the usual game provider): its own id, version and
	// signature hash, exactly as before providers were composed. None: the built-in one. Several: all of them.
	OutIdentity = FDirLabEnvironmentInfo();
	if (Contributing.Num() <= 1)
	{
		const IDirLabFunctionProvider& Only = Contributing.IsEmpty() ? DirLabCoreFunctionProvider() : *Contributing[0];
		OutIdentity.ProviderId = Only.GetProviderId();
		OutIdentity.ProviderVersion = Only.GetProviderVersion();
		OutIdentity.SignatureHash = SignatureHash(Only);
	}
	else
	{
		TArray<FString> Ids;
		uint64 Hash = 14695981039346656037ull;
		uint32 Version = 0;
		for (const IDirLabFunctionProvider* Provider : Contributing)
		{
			Ids.Add(Provider->GetProviderId().ToString());
			Hash = HashString(Hash, NameKey(Provider->GetProviderId()) + TEXT("@") + Provider->GetNamespace());
			Hash = HashString(Hash, FString::Printf(TEXT("%016llx"), SignatureHash(*Provider)));
			Version = HashCombine(Version, static_cast<uint32>(Provider->GetProviderVersion()));
		}
		OutIdentity.ProviderId = FName(*FString::Join(Ids, TEXT("+")));
		OutIdentity.ProviderVersion = static_cast<int32>(Version & 0x7fffffffu);
		OutIdentity.SignatureHash = Hash;
	}
	return bOk;
}

bool DirLabBuildEnvironment(const FDirLabDirectorConfig& Config, TConstArrayView<FName> Roles, FNodeLangEnvironment& Out,
	FDirLabEnvironmentInfo& OutInfo, TArray<FNodeLangDiagnostic>& Diags, TArray<FDirLabFunctionBinding>* OutBindings)
{
	using namespace DirLabEnvironmentPrivate;
	OutInfo = FDirLabEnvironmentInfo();
	TArray<TPair<FName, TArray<FName>>> Enums;
	TArray<FDirLabFunctionSignature> Functions;
	FDirLabEnvironmentInfo Identity;
	if (!DirLabCollectProviderDeclarations(Enums, Functions, OutBindings, Identity, Diags)) return false;
	Out.SetDollarNames(true);
	Out.SetWordCompareAliases(false);
	for (const FDirLabFactDef& Fact : Config.Facts) Out.AddName(FName(*FString::Printf(TEXT("$%s"), *Fact.Name.ToString())), Fact.ToNodeLangType(), Fact.bOptional);
	for (FName Role : Roles) Out.AddName(Role, FNodeLangTypeDesc::Of(ENodeLangExprType::Ref), false);
	for (const TPair<FName, TArray<FName>>& Enum : Enums) Out.AddEnum(Enum.Key, Enum.Value);
	for (const FDirLabFactDef& Fact : Config.Facts)
	{
		FNodeLangFunctionParam Key;
		Key.Type = FNodeLangTypeDesc::Of(ENodeLangExprType::String);
		Key.bLiteralString = true;
		Key.RequiredString = Fact.Name.ToString();
		FNodeLangFunctionParam Role;
		Role.Type = FNodeLangTypeDesc::Of(ENodeLangExprType::Ref);
		const FNodeLangFunctionParam Params[] = {Key, Role};
		Out.AddFunctionOverload(TEXT("fact"), Params, Fact.ToNodeLangType());
	}
	const FNodeLangTypeDesc HasParams[] = {FNodeLangTypeDesc::Of(ENodeLangExprType::String)};
	Out.AddFunction(TEXT("has"), HasParams, FNodeLangTypeDesc::Of(ENodeLangExprType::Bool));
	for (const FDirLabFunctionSignature& Function : Functions) Out.AddFunction(Function.Name, Function.Params, Function.Result);
	// A declaration the environment rejected or flagged (an invalid enum, a duplicate name or overload: a provider bug) fails
	// the import and the runtime loudly instead of surfacing later as an ambiguous call.
	if (Out.HasErrors())
	{
		for (const FString& Error : Out.GetErrors()) AddDiagnostic(Diags, TEXT("expression environment (provider ") + Identity.ProviderId.ToString() + TEXT("): ") + Error);
		return false;
	}
	OutInfo = Identity;
	OutInfo.Hash = Out.GetHash();
	return true;
}

bool DirLabBuildEnvironment(const FDirLabDirectorConfig& Config, FNodeLangEnvironment& Out, FDirLabEnvironmentInfo& OutInfo,
	TArray<FNodeLangDiagnostic>& Diags)
{
	return DirLabBuildEnvironment(Config, TConstArrayView<FName>(), Out, OutInfo, Diags, nullptr);
}

void DirLabCollectRoles(const FDirLabScript& Script, TArray<FName>& OutRoles)
{
	OutRoles.Reset();
	for (const FDirLabNodeEntry& Node : Script.Nodes)
	{
		for (FName Role : Node.Rules.Roles) OutRoles.AddUnique(Role);
	}
}
