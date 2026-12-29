// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabDirectorAsset.h"
#include "DirLabEnvironment.h"
#include "DirLabFunctionProvider.h"
#include "DirLabScriptAsset.h"
#include "DirLabSubsystem.h"
#include "Features/IModularFeatures.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabNLXSpecPrivate
{
	class FTestProvider final : public IDirLabFunctionProvider
	{
	public:
		FName Id = TEXT("Test");
		int32 Version = 1;
		bool bChangedSignature = false;

		virtual FName GetProviderId() const override { return Id; }
		virtual int32 GetProviderVersion() const override { return Version; }
		virtual void GetEnums(TArray<TPair<FName, TArray<FName>>>& Out) const override
		{
			Out.Emplace(TEXT("SquadOrder"), TArray<FName>{TEXT("Follow"), TEXT("Hold")});
		}
		virtual void GetFunctions(TArray<FDirLabFunctionSignature>& Out) const override
		{
			FDirLabFunctionSignature& Dist = Out.AddDefaulted_GetRef();
			Dist.Name = TEXT("dist");
			Dist.Params = {FNodeLangTypeDesc::Of(ENodeLangExprType::Ref), FNodeLangTypeDesc::Of(ENodeLangExprType::Ref)};
			Dist.Result = bChangedSignature ? FNodeLangTypeDesc::Of(ENodeLangExprType::Bool) : FNodeLangTypeDesc::Of(ENodeLangExprType::Number);
			FDirLabFunctionSignature& Order = Out.AddDefaulted_GetRef();
			Order.Name = TEXT("squad_order");
			Order.Result = FNodeLangTypeDesc::OfEnum(0);
		}
		/** The call fails, as a function does when a role has no actor. */
		virtual EDirLabFunctionResult EvaluateFunction(int32, const FDirLabFunctionCall&, FNodeLangExprValue&) const override { return EDirLabFunctionResult::Failed; }
	};

	class FScopedProviders
	{
	public:
		FScopedProviders()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			Saved = Features.GetModularFeatureImplementations<IDirLabFunctionProvider>(IDirLabFunctionProvider::GetModularFeatureName());
			for (IDirLabFunctionProvider* Provider : Saved) Features.UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
		}

		~FScopedProviders()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			for (IDirLabFunctionProvider* Provider : Registered) Features.UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
			for (IDirLabFunctionProvider* Provider : Saved) Features.RegisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
		}

		void Register(IDirLabFunctionProvider& Provider)
		{
			IModularFeatures::Get().RegisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), &Provider);
			Registered.Add(&Provider);
		}

		void Unregister(IDirLabFunctionProvider& Provider)
		{
			IModularFeatures::Get().UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), &Provider);
			Registered.Remove(&Provider);
		}

	private:
		TArray<IDirLabFunctionProvider*> Saved;
		TArray<IDirLabFunctionProvider*> Registered;
	};

	FDirLabDirectorConfig Config(const FString& Facts)
	{
		const FString Source = TEXT("#! nodelang 0.4 directorlab.config\n") + Facts;
		return DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("test.director.ng")).Config;
	}

	FDirLabCompileResult CompileWhen(const FDirLabDirectorConfig& Config, const FString& Expression, const FString& ExtraArgs = FString())
	{
		const FString Comma = ExtraArgs.IsEmpty() ? FString() : TEXT(", ") + ExtraArgs;
		const FString Source = FString::Printf(TEXT("#! nodelang 0.4 directorlab\nstart = node(when: \"%s\"%s) \"\"\"\nA: Hi. #line:a\n\"\"\"\n"), *Expression, *Comma);
		return DirLabCompileScreenplay(DirLabTest::Utf8(Source), TEXT("test.dlg.ng"), Config);
	}

	UDirLabSubsystem* Runtime(const FDirLabDirectorConfig& Config)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		Subsystem->GetDirector()->SetConfig(Config);
		Subsystem->GetFactStore()->Configure(Config);
		return Subsystem;
	}

	bool Evaluate(UDirLabSubsystem* Subsystem, const FNodeLangExpr& Expression, FNodeLangExprValue& Out)
	{
		int32 ErrorOffset = INDEX_NONE;
		return Subsystem->EvaluateExpression(Expression, {}, nullptr, FDirLabRuleId(), Out, ErrorOffset) == ENodeLangEvalStatus::Ok;
	}

	bool HasMessage(const FDirLabCompileResult& Result, const TCHAR* Text)
	{
		return Result.Diagnostics.ContainsByPredicate([Text](const FNodeLangDiagnostic& D) { return D.Message.Contains(Text); });
	}
}

using namespace FDirLabNLXSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabNLXSpec, "DirectorLab.NLX", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(ProviderRegistration)
	{
		FScopedProviders Scope;
		FTestProvider Provider;
		Scope.Register(Provider);
		const FDirLabDirectorConfig Empty;
		FNodeLangEnvironment FirstEnvironment;
		FDirLabEnvironmentInfo First;
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Empty, FirstEnvironment, First, Diagnostics)));

		Provider.Version = 2;
		FNodeLangEnvironment VersionEnvironment;
		FDirLabEnvironmentInfo Version;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Empty, VersionEnvironment, Version, Diagnostics)));
		ASSERT_THAT(AreEqual(2, Version.ProviderVersion));
		ASSERT_THAT(IsTrue(First.Hash == Version.Hash && First.SignatureHash == Version.SignatureHash));

		Provider.bChangedSignature = true;
		FNodeLangEnvironment SignatureEnvironment;
		FDirLabEnvironmentInfo Signature;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Empty, SignatureEnvironment, Signature, Diagnostics)));
		ASSERT_THAT(IsTrue(First.Hash != Signature.Hash && First.SignatureHash != Signature.SignatureHash));
	}

	/** No provider registered is the built-in one (facts and has() only), not an error. */
	TEST_METHOD(MissingProvider)
	{
		FScopedProviders Scope;
		FNodeLangEnvironment Environment;
		FDirLabEnvironmentInfo Info;
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(FDirLabDirectorConfig(), Environment, Info, Diagnostics)));
		ASSERT_THAT(IsTrue(Diagnostics.IsEmpty() && Info.ProviderId == FName(TEXT("DirectorLab.Core"))));
	}

	/** Two providers may coexist; the same plain name from both is a composition error that names both. */
	TEST_METHOD(DuplicateProvidersSorted)
	{
		FScopedProviders Scope;
		FTestProvider Zulu; Zulu.Id = TEXT("Zulu");
		FTestProvider Alpha; Alpha.Id = TEXT("Alpha");
		Scope.Register(Zulu);
		Scope.Register(Alpha);
		FNodeLangEnvironment Environment;
		FDirLabEnvironmentInfo Info;
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsFalse(DirLabBuildEnvironment(FDirLabDirectorConfig(), Environment, Info, Diagnostics)));
		ASSERT_THAT(IsTrue(!Diagnostics.IsEmpty() && Diagnostics[0].Message.Contains(TEXT("Alpha, Zulu"))));
	}

	TEST_METHOD(UndeclaredFact)
	{
		const FDirLabCompileResult Result = CompileWhen(Config(TEXT("fact(name: alert, type: bool)\n")), TEXT("$alret"));
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(Result.Diagnostics.ContainsByPredicate([](const FNodeLangDiagnostic& D)
		{
			return D.File == TEXT("test.dlg.ng") && D.Line == 2 && D.ByteColumn == 21
				&& D.Message.Contains(TEXT("$alert"));
		})));
	}

	TEST_METHOD(OptionalFactReadsNone)
	{
		const FDirLabDirectorConfig C = Config(TEXT("fact(name: maybe, type: bool, optional: true)\n"));
		const FDirLabCompileResult Result = CompileWhen(C, TEXT("$maybe == none"));
		ASSERT_THAT(IsTrue(Result.bOk));
		FNodeLangExprValue Value;
		ASSERT_THAT(IsTrue(Evaluate(Runtime(C), Result.Script.Nodes[0].Rules.When, Value)));
		ASSERT_THAT(IsTrue(Value.Type == ENodeLangExprType::Bool && Value.B));
	}

	TEST_METHOD(MissingFactReadsZero)
	{
		const FDirLabDirectorConfig C = Config(TEXT("fact(name: count, type: number)\n"));
		const FDirLabCompileResult Result = CompileWhen(C, TEXT("$count == 0"));
		ASSERT_THAT(IsTrue(Result.bOk));
		UDirLabSubsystem* Subsystem = Runtime(C);
		FString Error;
		ASSERT_THAT(IsTrue(Subsystem->SetFact(TEXT("count"), NAME_None, FDirLabFactValue::MakeNumber(7), -1.0f, false, Error)));
		Subsystem->GetFactStore()->Clear(TEXT("count"), NAME_None);
		FNodeLangExprValue Value;
		ASSERT_THAT(IsTrue(Evaluate(Subsystem, Result.Script.Nodes[0].Rules.When, Value)));
		ASSERT_THAT(IsTrue(Value.Type == ENodeLangExprType::Bool && Value.B));
	}

	TEST_METHOD(EnumUnknownValue)
	{
		FScopedProviders Providers;
		FTestProvider Provider;
		Providers.Register(Provider);
		const FDirLabCompileResult Result = CompileWhen(Config(FString()), TEXT("squad_order() == SquadOrder.Bogus"));
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(HasMessage(Result, TEXT("Bogus"))));
	}

	TEST_METHOD(FunctionArity)
	{
		FScopedProviders Providers;
		FTestProvider Provider;
		Providers.Register(Provider);
		const FDirLabCompileResult Result = CompileWhen(Config(FString()), TEXT("dist(R) > 0"), TEXT("roles: \"R\""));
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(HasMessage(Result, TEXT("dist"))));
	}

	TEST_METHOD(FunctionArgType)
	{
		FScopedProviders Providers;
		FTestProvider Provider;
		Providers.Register(Provider);
		const FDirLabCompileResult Result = CompileWhen(Config(FString()), TEXT("dist(R, 3) > 0"), TEXT("roles: \"R\""));
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(HasMessage(Result, TEXT("dist"))));
	}

	TEST_METHOD(DynamicFactKeyRejected)
	{
		const FDirLabDirectorConfig C = Config(TEXT("fact(name: key, type: string)\nfact(name: flag, type: bool)\n"));
		const FDirLabCompileResult Result = CompileWhen(C, TEXT("fact($key, R)"), TEXT("roles: \"R\""));
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(HasMessage(Result, TEXT("fact"))));
	}

	TEST_METHOD(ProviderMismatchDisables)
	{
		FScopedProviders Scope;
		FTestProvider ImportedProvider;
		Scope.Register(ImportedProvider);
		const FDirLabDirectorConfig C = Config(FString());
		const FDirLabCompileResult Compiled = CompileWhen(C, TEXT("true"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabDirectorAsset* DirectorAsset = NewObject<UDirLabDirectorAsset>();
		DirectorAsset->Config = C;
		FNodeLangEnvironment DirectorEnvironment;
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(C, DirectorEnvironment, DirectorAsset->EnvironmentInfo, Diagnostics)));
		UDirLabScriptAsset* ScriptAsset = NewObject<UDirLabScriptAsset>();
		ScriptAsset->Script = Compiled.Script;
		ScriptAsset->EnvironmentInfo = Compiled.EnvironmentInfo;
		ScriptAsset->RebuildSnapshot();

		Scope.Unregister(ImportedProvider);
		FTestProvider RuntimeProvider;
		RuntimeProvider.Version = 2;
		Scope.Register(RuntimeProvider);
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		bool bReady = true;
		Subsystem->OnAssetsReady.AddLambda([&bReady](bool bOk) { bReady = bOk; });
		TestRunner->AddExpectedError(TEXT("reimport required"), EAutomationExpectedErrorFlags::Contains, 1);
		ASSERT_THAT(IsFalse(Subsystem->InstallAssets(DirectorAsset, {ScriptAsset}, 4)));
		ASSERT_THAT(IsFalse(bReady));
		ASSERT_THAT(IsFalse(Subsystem->IsRuntimeEnabled()));
	}

	TEST_METHOD(EvalErrorIsFalseAndTracedOnce)
	{
		FScopedProviders Providers;
		FTestProvider Provider;
		Providers.Register(Provider);
		const FDirLabDirectorConfig C = Config(FString());
		const FDirLabCompileResult Result = CompileWhen(C, TEXT("dist(R, R) > 0"), TEXT("roles: \"R\""));
		ASSERT_THAT(IsTrue(Result.bOk));
		UDirLabSubsystem* Subsystem = Runtime(C);
		FNodeLangExprValue Value;
		int32 ErrorOffset = INDEX_NONE;
		FDirLabRuleId Rule;
		Rule.Asset = FSoftObjectPath(TEXT("/Test/test.test"));
		Rule.Node = TEXT("start");
		ASSERT_THAT(IsFalse(Subsystem->EvaluateExpression(Result.Script.Nodes[0].Rules.When, Result.EnvironmentRoles, nullptr, Rule, Value, ErrorOffset) == ENodeLangEvalStatus::Ok));
		ASSERT_THAT(IsFalse(Subsystem->EvaluateExpression(Result.Script.Nodes[0].Rules.When, Result.EnvironmentRoles, nullptr, Rule, Value, ErrorOffset) == ENodeLangEvalStatus::Ok));
		TArray<FDirLabTraceEntry> Trace;
		Subsystem->GetDirector()->GetTrace(Trace);
		ASSERT_THAT(AreEqual(1, Trace.FilterByPredicate([](const FDirLabTraceEntry& E) { return E.Reason == TEXT("ExprError"); }).Num()));
	}

	TEST_METHOD(WordOperatorsHint)
	{
		const FDirLabCompileResult Result = CompileWhen(Config(TEXT("fact(name: alert, type: bool)\n")), TEXT("$alert && true"));
		ASSERT_THAT(IsFalse(Result.bOk));
		ASSERT_THAT(IsTrue(HasMessage(Result, TEXT("and"))));
	}
};
#endif
