// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabEnvironment.h"
#include "DirLabFunctionProvider.h"
#include "DirLabSubsystem.h"
#include "Features/IModularFeatures.h"
#include "Support/DirLabTestUtils.h"

/*
 * Function providers compose (namespaces, the built-in one), the provider that declares a
 * function evaluates it, and a function nobody evaluates is a logged error instead of a silently false condition.
 */
namespace FDirLabProvidersSpecPrivate
{
	/** `<ns>.ping() -> bool` answering Answer, and `<ns>.missing() -> bool` that it declares but does not evaluate. */
	class FPingProvider final : public IDirLabFunctionProvider
	{
	public:
		FName Id;
		FString Namespace;
		bool bAnswer = true;
		mutable int32 Calls = 0;
		FPingProvider(FName InId, const FString& InNamespace, bool bInAnswer) : Id(InId), Namespace(InNamespace), bAnswer(bInAnswer) {}
		virtual FName GetProviderId() const override { return Id; }
		virtual int32 GetProviderVersion() const override { return 1; }
		virtual FString GetNamespace() const override { return Namespace; }
		virtual void GetEnums(TArray<TPair<FName, TArray<FName>>>& Out) const override {}
		virtual void GetFunctions(TArray<FDirLabFunctionSignature>& Out) const override
		{
			FDirLabFunctionSignature& Ping = Out.AddDefaulted_GetRef();
			Ping.Name = TEXT("ping");
			Ping.Result = FNodeLangTypeDesc::Of(ENodeLangExprType::Bool);
			FDirLabFunctionSignature& Missing = Out.AddDefaulted_GetRef();
			Missing.Name = TEXT("missing");
			Missing.Result = FNodeLangTypeDesc::Of(ENodeLangExprType::Bool);
		}
		virtual EDirLabFunctionResult EvaluateFunction(int32 FunctionIndex, const FDirLabFunctionCall& Call, FNodeLangExprValue& Out) const override
		{
			if (FunctionIndex != 0) return EDirLabFunctionResult::NotImplemented;
			++Calls;
			Out.Type = ENodeLangExprType::Bool;
			Out.B = bAnswer;
			return EDirLabFunctionResult::Ok;
		}
	};

	/** Only these providers are registered for the scope; the project's come back afterwards. */
	class FScope
	{
	public:
		FScope()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			Saved = Features.GetModularFeatureImplementations<IDirLabFunctionProvider>(IDirLabFunctionProvider::GetModularFeatureName());
			for (IDirLabFunctionProvider* Provider : Saved) Features.UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
		}
		~FScope()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			for (IDirLabFunctionProvider* Provider : Registered) Features.UnregisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
			for (IDirLabFunctionProvider* Provider : Saved) Features.RegisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), Provider);
		}
		void Register(IDirLabFunctionProvider& Provider) { IModularFeatures::Get().RegisterModularFeature(IDirLabFunctionProvider::GetModularFeatureName(), &Provider); Registered.Add(&Provider); }
	private:
		TArray<IDirLabFunctionProvider*> Saved;
		TArray<IDirLabFunctionProvider*> Registered;
	};

	FDirLabDirectorConfig Config()
	{
		return DirLabCompileDirectorConfig(DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab.config\nfact(name: ok, type: bool)\n")), TEXT("providers.director.ng")).Config;
	}

	FDirLabCompileResult When(const FDirLabDirectorConfig& InConfig, const FString& Expression)
	{
		return DirLabCompileScreenplay(DirLabTest::Utf8(FString::Printf(TEXT("#! nodelang 0.4 directorlab\nstart = node(when: \"%s\") \"\"\"\nA: Hi. #line:a\n\"\"\"\n"), *Expression)),
			TEXT("providers.dlg.ng"), InConfig);
	}

	UDirLabSubsystem* Runtime(const FDirLabDirectorConfig& InConfig)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		Subsystem->GetDirector()->SetConfig(InConfig);
		Subsystem->GetFactStore()->Configure(InConfig);
		return Subsystem;
	}

	bool IsTrueNow(UDirLabSubsystem* Subsystem, const FDirLabCompileResult& Compiled)
	{
		FNodeLangExprValue Value;
		int32 ErrorOffset = INDEX_NONE;
		return Subsystem->EvaluateExpression(Compiled.Script.Nodes[0].Rules.When, Compiled.EnvironmentRoles, nullptr, FDirLabRuleId(), Value, ErrorOffset) == ENodeLangEvalStatus::Ok
			&& Value.Type == ENodeLangExprType::Bool && Value.B;
	}
}

using namespace FDirLabProvidersSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabProvidersSpec, "DirectorLab.NLX.Providers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** A project without any C++ provider imports and runs scripts on facts. */
	TEST_METHOD(NoProviderImportsAndRuns)
	{
		FScope Scope;
		const FDirLabDirectorConfig C = Config();
		const FDirLabCompileResult Compiled = When(C, TEXT("not $ok"));
		ASSERT_THAT(IsTrue(Compiled.bOk, Compiled.Diagnostics.IsEmpty() ? TEXT("") : *Compiled.Diagnostics[0].Message));
		ASSERT_THAT(IsTrue(Compiled.EnvironmentInfo.ProviderId == FName(TEXT("DirectorLab.Core"))));
		ASSERT_THAT(IsTrue(IsTrueNow(Runtime(C), Compiled)));
	}

	/** Two namespaced providers (a bridge next to the game's) compose; each evaluates its own functions. */
	TEST_METHOD(NamespacedProvidersCompose)
	{
		FScope Scope;
		FPingProvider Anim(TEXT("AnimBridge"), TEXT("anim"), true);
		FPingProvider Cam(TEXT("CamBridge"), TEXT("cam"), false);
		Scope.Register(Anim);
		Scope.Register(Cam);
		const FDirLabDirectorConfig C = Config();
		const FDirLabCompileResult Compiled = When(C, TEXT("anim.ping() and not cam.ping()"));
		ASSERT_THAT(IsTrue(Compiled.bOk, Compiled.Diagnostics.IsEmpty() ? TEXT("") : *Compiled.Diagnostics[0].Message));
		ASSERT_THAT(IsTrue(Compiled.EnvironmentInfo.ProviderId == FName(TEXT("AnimBridge+CamBridge"))));
		ASSERT_THAT(IsTrue(IsTrueNow(Runtime(C), Compiled)));
		ASSERT_THAT(IsTrue(Anim.Calls == 1 && Cam.Calls == 1));
		ASSERT_THAT(IsFalse(When(C, TEXT("ping()")).bOk, TEXT("namespaced names only")));
	}

	/** One provider alone keeps the environment it had before composition (assets imported against it stay valid). */
	TEST_METHOD(SingleProviderIdentityUnchanged)
	{
		FScope Scope;
		FPingProvider Game(TEXT("Game"), FString(), true);
		Scope.Register(Game);
		FNodeLangEnvironment Environment;
		FDirLabEnvironmentInfo Info;
		TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Config(), Environment, Info, Diagnostics)));
		ASSERT_THAT(IsTrue(Info.ProviderId == FName(TEXT("Game")) && Info.ProviderVersion == 1));
	}

	/** A declared function that nobody evaluates logs an error once and the condition is false. */
	TEST_METHOD(UnevaluatedFunctionIsLoud)
	{
		FScope Scope;
		FPingProvider Game(TEXT("Game"), FString(), true);
		Scope.Register(Game);
		const FDirLabDirectorConfig C = Config();
		const FDirLabCompileResult Compiled = When(C, TEXT("missing()"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabSubsystem* Subsystem = Runtime(C);
		TestRunner->AddExpectedErrorPlain(TEXT("function 'missing' (provider Game) is not evaluated"), EAutomationExpectedErrorFlags::Contains, 1);
		TestRunner->AddExpectedMessage(TEXT("CallFailed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		ASSERT_THAT(IsFalse(IsTrueNow(Subsystem, Compiled)));
		ASSERT_THAT(IsFalse(IsTrueNow(Subsystem, Compiled), TEXT("still false, logged once")));
	}
};
#endif
