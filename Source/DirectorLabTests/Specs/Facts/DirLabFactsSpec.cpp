// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "NodeLangExprCompiler.h"
#include "DirLabEnvironment.h"
#include "DirLabFactStore.h"
#include "DirLabSubsystem.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabFactsSpecPrivate
{
	FDirLabDirectorConfig Config()
	{
		FDirLabDirectorConfig Result;
		auto Add = [&](const TCHAR* Name, EDirLabFactType Type, double Ttl = -1.0, bool bPersist = false)
		{
			FDirLabFactDef& Fact = Result.Facts.AddDefaulted_GetRef();
			Fact.Name = Name; Fact.Type = Type; Fact.Ttl = Ttl; Fact.bPersist = bPersist;
		};
		Add(TEXT("Squad.Downed"), EDirLabFactType::Bool);
		Add(TEXT("Squadron.X"), EDirLabFactType::Bool);
		Add(TEXT("Temp"), EDirLabFactType::Bool, 5.0);
		Add(TEXT("Clock"), EDirLabFactType::Bool, 1.0);
		Add(TEXT("Key"), EDirLabFactType::Bool, -1.0, true);
		Add(TEXT("Mood"), EDirLabFactType::Bool);
		Add(TEXT("A"), EDirLabFactType::Number);
		Add(TEXT("x"), EDirLabFactType::Number);
		Add(TEXT("Current"), EDirLabFactType::String);
		Add(TEXT("Last"), EDirLabFactType::String);
		return Result;
	}

	void Configure(UDirLabFactStore* Store) { Store->Configure(Config()); }

	void Configure(UDirLabSubsystem* Subsystem)
	{
		const FDirLabDirectorConfig DirectorConfig = Config();
		Subsystem->ConfigureForTest();
		Subsystem->GetDirector()->SetConfig(DirectorConfig);
		Subsystem->GetFactStore()->Configure(DirectorConfig);
	}

	bool SetBool(UDirLabFactStore* Store, const TCHAR* Key, FName Scope = NAME_None, double Now = 0.0, float Ttl = -1.0f, bool bPersist = false)
	{
		FString Error;
		return Store->Set(Key, Scope, FDirLabFactValue::MakeBool(true), Now, Ttl, bPersist, Error);
	}

	bool Eval(const FString& Source, UDirLabSubsystem& Subsystem, const FDirLabTriggerRequest* Request = nullptr,
		TConstArrayView<FName> Roles = TConstArrayView<FName>())
	{
		FNodeLangEnvironment Environment; FDirLabEnvironmentInfo Info; TArray<FNodeLangDiagnostic> Diagnostics;
		if (!DirLabBuildEnvironment(Config(), Roles, Environment, Info, Diagnostics)) return false;
		FNodeLangExpr Expression; TArray<FNodeLangExprDiagnostic> ExprDiagnostics;
		if (!NodeLangCompileExpr(Source, Environment, Expression, ExprDiagnostics)) return false;
		FNodeLangExprValue Value; int32 ErrorOffset = INDEX_NONE;
		return Subsystem.EvaluateExpression(Expression, Roles, Request, FDirLabRuleId(), Value, ErrorOffset)
			== ENodeLangEvalStatus::Ok && Value.Type == ENodeLangExprType::Bool && Value.B;
	}
}

using namespace FDirLabFactsSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabFactsSpec, "DirectorLab.Facts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(PrefixSegment)
	{
		UDirLabFactStore* Store = NewObject<UDirLabFactStore>();
		Configure(Store);
		SetBool(Store, TEXT("Squad.Downed"));
		ASSERT_THAT(IsTrue(Store->HasPrefix(TEXT("Squad"), NAME_None)));
		ASSERT_THAT(IsTrue(Store->HasPrefix(TEXT("Squad.Downed"), NAME_None)));
		ASSERT_THAT(IsFalse(Store->HasPrefix(TEXT("Squa"), NAME_None)));
		Store->Reset();
		Configure(Store);
		SetBool(Store, TEXT("Squadron.X"));
		ASSERT_THAT(IsFalse(Store->HasPrefix(TEXT("Squad"), NAME_None)));
	}

	TEST_METHOD(PrefixThroughExpression)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Configure(Subsystem);
		FString Error;
		Subsystem->SetFact(TEXT("Squad.Downed"), NAME_None, FDirLabFactValue::MakeBool(true), -1.0f, false, Error);
		ASSERT_THAT(IsTrue(Eval(TEXT("has('Squad')"), *Subsystem)));
		ASSERT_THAT(IsFalse(Eval(TEXT("has('Missing')"), *Subsystem)));
		ASSERT_THAT(IsTrue(Eval(TEXT("$Squad.Downed"), *Subsystem)));
	}

	/** Two string facts with equal text are equal even when the text is not a literal of the expression. */
	TEST_METHOD(StringFactsCompareByValue)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Configure(Subsystem);
		FString Error;
		Subsystem->SetFact(TEXT("Current"), NAME_None, FDirLabFactValue::MakeString(TEXT("relay")), -1.0f, false, Error);
		Subsystem->SetFact(TEXT("Last"), NAME_None, FDirLabFactValue::MakeString(TEXT("relay")), -1.0f, false, Error);
		ASSERT_THAT(IsTrue(Eval(TEXT("$Current == $Last"), *Subsystem)));
		ASSERT_THAT(IsTrue(Eval(TEXT("$Current == 'relay'"), *Subsystem)));
		ASSERT_THAT(IsFalse(Eval(TEXT("$Current == 'bridge'"), *Subsystem)));
		Subsystem->SetFact(TEXT("Last"), NAME_None, FDirLabFactValue::MakeString(TEXT("Relay")), -1.0f, false, Error);
		ASSERT_THAT(IsFalse(Eval(TEXT("$Current == $Last"), *Subsystem)));
		ASSERT_THAT(IsTrue(Eval(TEXT("$Current != $Last"), *Subsystem)));
	}

	TEST_METHOD(TtlExpiresOnGameClock)
	{
		UDirLabFactStore* Store = NewObject<UDirLabFactStore>();
		Configure(Store);
		SetBool(Store, TEXT("Temp"), NAME_None, 0.0, 5.0f);
		Store->Expire(4.9);
		ASSERT_THAT(IsNotNull(Store->Find(TEXT("Temp"), NAME_None)));
		Store->Expire(5.0);
		ASSERT_THAT(IsNull(Store->Find(TEXT("Temp"), NAME_None)));
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Configure(Subsystem);
		FString Error;
		Subsystem->SetFact(TEXT("Clock"), NAME_None, FDirLabFactValue::MakeBool(true), 1.0f, false, Error);
		Subsystem->AdvanceForTest(0.0f);
		ASSERT_THAT(IsNotNull(Subsystem->GetFactStore()->Find(TEXT("Clock"), NAME_None)));
		Subsystem->AdvanceForTest(0.5f);
		ASSERT_THAT(IsNotNull(Subsystem->GetFactStore()->Find(TEXT("Clock"), NAME_None)));
		Subsystem->AdvanceForTest(0.5f);
		ASSERT_THAT(IsNull(Subsystem->GetFactStore()->Find(TEXT("Clock"), NAME_None)));
	}

	TEST_METHOD(PersistTtlRejected)
	{
		UDirLabFactStore* Store = NewObject<UDirLabFactStore>();
		Configure(Store);
		FString Error;
		ASSERT_THAT(IsFalse(Store->Set(TEXT("Key"), NAME_None, FDirLabFactValue::MakeBool(true), 0.0, 5.0f, true, Error)));
		ASSERT_THAT(IsFalse(Error.IsEmpty()));
		ASSERT_THAT(IsNull(Store->Find(TEXT("Key"), NAME_None)));
		ASSERT_THAT(IsTrue(Store->Set(TEXT("Key"), NAME_None, FDirLabFactValue::MakeBool(true), 0.0, -1.0f, true, Error)));
	}

	TEST_METHOD(ScopeIsSpeakerId)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Configure(Subsystem);
		FString Error;
		Subsystem->SetFact(TEXT("Mood"), TEXT("Commander"), FDirLabFactValue::MakeBool(true), -1.0f, false, Error);
		ASSERT_THAT(IsNull(Subsystem->GetFactStore()->Find(TEXT("Mood"), NAME_None)));
		ASSERT_THAT(IsNotNull(Subsystem->GetFactStore()->Find(TEXT("Mood"), TEXT("Commander"))));
		FDirLabTriggerRequest Bound; Bound.RoleSpeakerIds.Add(TEXT("Speaker"), TEXT("Commander"));
		const FName Roles[] = {TEXT("Speaker")};
		ASSERT_THAT(IsTrue(Eval(TEXT("fact('Mood', Speaker)"), *Subsystem, &Bound, Roles)));
		FDirLabTriggerRequest Other; Other.RoleSpeakerIds.Add(TEXT("Speaker"), TEXT("Someone"));
		ASSERT_THAT(IsFalse(Eval(TEXT("fact('Mood', Speaker)"), *Subsystem, &Other, Roles)));
	}

	TEST_METHOD(NonFiniteRejected)
	{
		UDirLabFactStore* Store = NewObject<UDirLabFactStore>();
		Configure(Store);
		FString Error;
		const double Nan = std::numeric_limits<double>::quiet_NaN();
		const double Inf = std::numeric_limits<double>::infinity();
		ASSERT_THAT(IsFalse(Store->Set(TEXT("A"), NAME_None, FDirLabFactValue::MakeNumber(Nan), 0.0, -1.0f, false, Error)));
		ASSERT_THAT(IsFalse(Store->Set(TEXT("A"), NAME_None, FDirLabFactValue::MakeNumber(Inf), 0.0, -1.0f, false, Error)));
		ASSERT_THAT(IsFalse(Store->Set(TEXT("A"), NAME_None, FDirLabFactValue::MakeNumber(1.0), Nan, -1.0f, false, Error)));
		ASSERT_THAT(IsFalse(Store->Set(TEXT("A"), NAME_None, FDirLabFactValue::MakeNumber(1.0), 0.0, std::numeric_limits<float>::infinity(), false, Error)));
		ASSERT_THAT(AreEqual(0, Store->Num()));
	}

	TEST_METHOD(FunctionParseErrors)
	{
		FNodeLangEnvironment Environment; FDirLabEnvironmentInfo Info; TArray<FNodeLangDiagnostic> Diagnostics;
		ASSERT_THAT(IsTrue(DirLabBuildEnvironment(Config(), Environment, Info, Diagnostics)));
		auto Compiles = [&](const TCHAR* Source)
		{
			FNodeLangExpr Expression; TArray<FNodeLangExprDiagnostic> ExprDiagnostics;
			return NodeLangCompileExpr(Source, Environment, Expression, ExprDiagnostics);
		};
		ASSERT_THAT(IsFalse(Compiles(TEXT("fact()"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("has('a', 'b')"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("nope('a')"))));
		ASSERT_THAT(IsFalse(Compiles(TEXT("bare"))));
		ASSERT_THAT(IsTrue(Compiles(TEXT("$x > 1 and has('a')"))));
	}
};
#endif
