// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "Director/DirLabDirectorTestFixture.h"
#include "DirLabSubsystem.h"
#include "Support/DirLabTestUtils.h"

namespace FDirLabSaveSpecPrivate
{
	FDirLabFact Persistent(const TCHAR* Key, FName Scope = NAME_None)
	{
		FDirLabFact Fact;
		Fact.Key = Key;
		Fact.Scope = Scope;
		Fact.Value = FDirLabFactValue::MakeNumber(3.0);
		Fact.bPersist = true;
		return Fact;
	}

	const TCHAR* PoolConfig() { return TEXT("fact(name: only.this, type: number, persist: true)\nch = channel(slots: 1, queue: true)\npl = pool(select: random)\n"); }

	FString PoolScript()
	{
		FString Nodes;
		for (const TCHAR* Id : {TEXT("p1"), TEXT("p2"), TEXT("p3")})
		{
			Nodes += FDirLabDirectorFixture::Node(Id, TEXT("trigger: T, channel: ch, pool: pl"), FDirLabDirectorFixture::Lines(TEXT("A"), 1, Id));
		}
		return Nodes;
	}

	TArray<FString> Picks(FDirLabDirectorFixture& F, int32 Count)
	{
		TArray<FString> Out;
		for (int32 I = 0; I < Count; ++I)
		{
			const int32 Mark = F.Mark();
			F.Trigger(TEXT("T"));
			F.RunToIdle();
			for (const FString& Entry : F.TraceKinds(Mark)) if (Entry.StartsWith(TEXT("Start:"))) Out.Add(Entry);
		}
		return Out;
	}

	void ConfigureFacts(UDirLabSubsystem* Subsystem)
	{
		FDirLabDirectorConfig Config;
		auto Add = [&Config](const TCHAR* Name, EDirLabFactType Type, bool bPersist)
		{
			FDirLabFactDef& Fact = Config.Facts.AddDefaulted_GetRef();
			Fact.Name = Name;
			Fact.Type = Type;
			Fact.bPersist = bPersist;
		};
		Add(TEXT("b.key"), EDirLabFactType::Number, true);
		Add(TEXT("a.key"), EDirLabFactType::String, true);
		Add(TEXT("runtime.only"), EDirLabFactType::Bool, false);
		Add(TEXT("c.key"), EDirLabFactType::Bool, true);
		Add(TEXT("keep"), EDirLabFactType::Bool, true);
		Subsystem->GetFactStore()->Configure(Config);
	}
}

using namespace FDirLabSaveSpecPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabSaveSpec, "DirectorLab.Save", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(RoundTripFacts)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		ConfigureFacts(Subsystem);
		FString Error;
		Subsystem->SetFact(TEXT("b.key"), NAME_None, FDirLabFactValue::MakeNumber(2.0), -1.0f, true, Error);
		Subsystem->SetFact(TEXT("a.key"), TEXT("Commander"), FDirLabFactValue::MakeString(TEXT("calm")), -1.0f, true, Error);
		Subsystem->SetFact(TEXT("runtime.only"), NAME_None, FDirLabFactValue::MakeBool(true), -1.0f, false, Error);
		const FDirLabSaveState Saved = Subsystem->CaptureSaveState();
		ASSERT_THAT(AreEqual(2, Saved.PersistentFacts.Num()));
		ASSERT_THAT(AreEqual(FName(TEXT("a.key")), Saved.PersistentFacts[0].Key));
		Subsystem->GetFactStore()->Clear(TEXT("b.key"), NAME_None);
		Subsystem->SetFact(TEXT("c.key"), NAME_None, FDirLabFactValue::MakeBool(true), -1.0f, true, Error);
		ASSERT_THAT(IsTrue(Subsystem->ApplySaveState(Saved, Error)));
		ASSERT_THAT(IsNotNull(Subsystem->GetFactStore()->Find(TEXT("b.key"), NAME_None)));
		ASSERT_THAT(IsNull(Subsystem->GetFactStore()->Find(TEXT("c.key"), NAME_None)));
		ASSERT_THAT(IsNotNull(Subsystem->GetFactStore()->Find(TEXT("runtime.only"), NAME_None)));
		const FDirLabFact* Scoped = Subsystem->GetFactStore()->Find(TEXT("a.key"), TEXT("Commander"));
		ASSERT_THAT(IsNotNull(Scoped));
		ASSERT_THAT(AreEqual(FString(TEXT("calm")), Scoped->Value.String));
	}

	TEST_METHOD(FutureVersionRejectedNoMutation)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		ConfigureFacts(Subsystem);
		FString Error;
		Subsystem->SetFact(TEXT("keep"), NAME_None, FDirLabFactValue::MakeBool(true), -1.0f, true, Error);
		FDirLabSaveState Future;
		Future.Version = FDirLabSaveState::CurrentVersion + 1;
		Future.PersistentFacts.Add(Persistent(TEXT("new")));
		ASSERT_THAT(IsFalse(Subsystem->ApplySaveState(Future, Error)));
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("version"))));
		ASSERT_THAT(IsNotNull(Subsystem->GetFactStore()->Find(TEXT("keep"), NAME_None)));
		ASSERT_THAT(IsNull(Subsystem->GetFactStore()->Find(TEXT("new"), NAME_None)));
	}

	TEST_METHOD(MalformedAtomic)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		ConfigureFacts(Subsystem);
		FString Error;
		Subsystem->SetFact(TEXT("keep"), NAME_None, FDirLabFactValue::MakeBool(true), -1.0f, true, Error);
		FDirLabSaveState Bad;
		Bad.PersistentFacts.Add(Persistent(TEXT("good.one")));
		FDirLabFact Broken = Persistent(TEXT("broken"));
		Broken.Value = FDirLabFactValue::MakeNumber(std::numeric_limits<double>::quiet_NaN());
		Bad.PersistentFacts.Add(Broken);
		Bad.PersistentFacts.Add(Persistent(TEXT("good.two")));
		ASSERT_THAT(IsFalse(Subsystem->ApplySaveState(Bad, Error)));
		ASSERT_THAT(IsNotNull(Subsystem->GetFactStore()->Find(TEXT("keep"), NAME_None)));
		ASSERT_THAT(IsNull(Subsystem->GetFactStore()->Find(TEXT("good.one"), NAME_None)));
		FDirLabSaveState NegativeCooldown;
		NegativeCooldown.PersistentFacts.Add(Persistent(TEXT("good.three")));
		FDirLabCooldownRemainder& Entry = NegativeCooldown.SpeakerCooldowns.AddDefaulted_GetRef();
		Entry.Key = TEXT("Commander");
		Entry.Remaining = -1.0;
		ASSERT_THAT(IsFalse(Subsystem->ApplySaveState(NegativeCooldown, Error)));
		ASSERT_THAT(IsNull(Subsystem->GetFactStore()->Find(TEXT("good.three"), NAME_None)));
		FDirLabSaveState TooMany;
		TooMany.PersistentFacts.Init(Persistent(TEXT("many")), FDirLabSaveState::MaxEntries + 1);
		ASSERT_THAT(IsFalse(Subsystem->ApplySaveState(TooMany, Error)));
	}

	TEST_METHOD(UnknownIdentityRejected)
	{
		FDirLabDirectorFixture F(PoolConfig());
		ASSERT_THAT(IsTrue(F.AddScript(TEXT("s1"), PoolScript())));
		FString Error;
		FDirLabSaveState State;
		FDirLabRuleCounter& Counter = State.RuleCounters.AddDefaulted_GetRef();
		Counter.Identity = TEXT("/Test/gone.gone:nope");
		Counter.Plays = 1;
		ASSERT_THAT(IsFalse(F.Subsystem->ApplySaveState(State, Error, EDirLabSaveApply::Strict)));
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("unknown"))));
		FDirLabSaveState Known;
		FDirLabRuleCounter& Good = Known.RuleCounters.AddDefaulted_GetRef();
		Good.Identity = F.RuleId(TEXT("s1"), TEXT("p1"));
		Good.Plays = 2;
		ASSERT_THAT(IsTrue(F.Subsystem->ApplySaveState(Known, Error)));
		ASSERT_THAT(AreEqual(2, F.Director->GetPlays(Good.Identity)));
	}

	/** A deleted node and an undeclared fact are dropped from a lenient load; the known counter and fact still load. */
	TEST_METHOD(UnknownContentDroppedLeniently)
	{
		FDirLabDirectorFixture F(PoolConfig());
		ASSERT_THAT(IsTrue(F.AddScript(TEXT("s1"), PoolScript())));
		FDirLabSaveState State;
		FDirLabRuleCounter& Gone = State.RuleCounters.AddDefaulted_GetRef();
		Gone.Identity = TEXT("/Test/gone.gone:nope");
		Gone.Plays = 1;
		FDirLabRuleCounter& Good = State.RuleCounters.AddDefaulted_GetRef();
		Good.Identity = F.RuleId(TEXT("s1"), TEXT("p1"));
		Good.Plays = 3;
		FDirLabCooldownRemainder& GoneCooldown = State.RuleCooldowns.AddDefaulted_GetRef();
		GoneCooldown.Key = TEXT("/Test/gone.gone:nope");
		GoneCooldown.Remaining = 5.0;
		FDirLabFact& Undeclared = State.PersistentFacts.AddDefaulted_GetRef();
		Undeclared.Key = TEXT("removed.flag");
		Undeclared.Value = FDirLabFactValue::MakeBool(true);
		Undeclared.bPersist = true;
		FString Error;
		TArray<FString> Dropped;
		ASSERT_THAT(IsTrue(F.Subsystem->ApplySaveState(State, Error, EDirLabSaveApply::Lenient, &Dropped), *Error));
		ASSERT_THAT(AreEqual(3, Dropped.Num(), *FString::Join(Dropped, TEXT("; "))));
		ASSERT_THAT(AreEqual(3, F.Director->GetPlays(Good.Identity)));
		ASSERT_THAT(IsNull(F.Subsystem->GetFactStore()->Find(TEXT("removed.flag"), NAME_None)));
	}

	TEST_METHOD(MissingOldEntriesDefault)
	{
		FDirLabDirectorFixture F(PoolConfig());
		ASSERT_THAT(IsTrue(F.AddScript(TEXT("s1"), PoolScript())));
		Picks(F, 3);
		ASSERT_THAT(IsTrue(F.Director->GetPlays(F.RuleId(TEXT("s1"), TEXT("p1"))) + F.Director->GetPlays(F.RuleId(TEXT("s1"), TEXT("p2"))) + F.Director->GetPlays(F.RuleId(TEXT("s1"), TEXT("p3"))) == 3));
		FDirLabSaveState Old;
		Old.PersistentFacts.Add(Persistent(TEXT("only.this")));
		FString Error;
		ASSERT_THAT(IsTrue(F.Subsystem->ApplySaveState(Old, Error)));
		ASSERT_THAT(AreEqual(0, F.Director->GetPlays(F.RuleId(TEXT("s1"), TEXT("p1")))));
		const FDirLabSaveState After = F.Subsystem->CaptureSaveState();
		ASSERT_THAT(IsTrue(After.PoolHistory.IsEmpty()));
		ASSERT_THAT(IsTrue(After.RuleCooldowns.IsEmpty()));
		ASSERT_THAT(AreEqual(F.Config.Settings.Seed, F.Director->GetRandomStreamState()));
	}

	TEST_METHOD(RandomStreamContinues)
	{
		FDirLabDirectorFixture Uninterrupted(PoolConfig());
		ASSERT_THAT(IsTrue(Uninterrupted.AddScript(TEXT("s1"), PoolScript())));
		Picks(Uninterrupted, 4);
		const FDirLabSaveState Saved = Uninterrupted.Subsystem->CaptureSaveState();
		ASSERT_THAT(IsTrue(Saved.bHasRandomStreamState));
		ASSERT_THAT(IsTrue(Saved.RandomStreamState != Uninterrupted.Config.Settings.Seed));
		const TArray<FString> Expected = Picks(Uninterrupted, 6);
		FDirLabDirectorFixture Loaded(PoolConfig());
		ASSERT_THAT(IsTrue(Loaded.AddScript(TEXT("s1"), PoolScript())));
		FString Error;
		ASSERT_THAT(IsTrue(Loaded.Subsystem->ApplySaveState(Saved, Error)));
		ASSERT_THAT(AreEqual(FDirLabDirectorFixture::Join(Expected), FDirLabDirectorFixture::Join(Picks(Loaded, 6))));
	}
};
#endif
