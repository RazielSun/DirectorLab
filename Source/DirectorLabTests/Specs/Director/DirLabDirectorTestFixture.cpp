// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Director/DirLabDirectorTestFixture.h"
#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "DirLabCore.h"
#include "Support/DirLabTestUtils.h"

FDirLabDirectorFixture::FDirLabDirectorFixture(const FString& ConfigBody, int32 Seed)
{
	const FString Source = TEXT("#! nodelang 0.4 directorlab.config\n")
		TEXT("director(min_line_seconds: 1, seconds_per_character: 0, line_padding: 0)\n")
		TEXT("fact(name: ok, type: bool)\n")
		TEXT("fact(name: never, type: bool)\n")
		TEXT("fact(name: hold, type: bool)\n") + ConfigBody + TEXT("\n");
	FDirLabConfigCompileResult Compiled = DirLabCompileDirectorConfig(DirLabTest::Utf8(Source), TEXT("fixture.director.ng"));
	bValid = Compiled.bOk;
	Config = MoveTemp(Compiled.Config);
	Config.Settings.Seed = Seed;
	Subsystem = NewObject<UDirLabSubsystem>();
	Subsystem->AddToRoot();
	Subsystem->ConfigureForTest();
	Director = Subsystem->GetDirector();
	Director->SetConfig(Config);
	Subsystem->GetFactStore()->Configure(Config);
}

FDirLabDirectorFixture::~FDirLabDirectorFixture()
{
	if (Subsystem) Subsystem->RemoveFromRoot();
}

FString FDirLabDirectorFixture::Node(const FString& Id, const FString& Args, const FString& Body)
{
	return FString::Printf(TEXT("%s = node(%s) \"\"\"\n%s\"\"\"\n"), *Id, *Args, *Body);
}

FString FDirLabDirectorFixture::Lines(const FString& Speaker, int32 Count, const FString& IdPrefix)
{
	FString Out;
	for (int32 I = 0; I < Count; ++I) Out += FString::Printf(TEXT("%s: Line %d. #line:%s%d\n"), *Speaker, I, *IdPrefix, I);
	return Out;
}

bool FDirLabDirectorFixture::AddScript(const FString& Name, const FString& Nodes)
{
	const FDirLabCompileResult Compiled = DirLabCompileScreenplay(
		DirLabTest::Utf8(TEXT("#! nodelang 0.4 directorlab\n") + Nodes), Name + TEXT(".dlg.ng"), Config);
	if (!Compiled.bOk) return false;
	Director->RegisterScript(FSoftObjectPath(FString::Printf(TEXT("/Test/%s.%s"), *Name, *Name)), Compiled.Script, nullptr);
	return true;
}

void FDirLabDirectorFixture::Trigger(FName Concept, const TMap<FName, FName>& RoleSpeakerIds, const FVector& Origin)
{
	FDirLabTriggerRequest Request;
	Request.Concept = Concept;
	Request.RoleSpeakerIds = RoleSpeakerIds;
	Request.Origin = Origin;
	Subsystem->EnqueueTrigger(Request);
}

void FDirLabDirectorFixture::Tick(float Dt, int32 Count)
{
	for (int32 I = 0; I < Count; ++I) Subsystem->AdvanceForTest(Dt);
}

void FDirLabDirectorFixture::SetFlag(const TCHAR* Name, bool bValue)
{
	Subsystem->SetValue(Name, FDirLabValue::Bool(bValue));
}

int32 FDirLabDirectorFixture::Mark() const
{
	TArray<FDirLabTraceEntry> Trace;
	Director->GetTrace(Trace);
	return Trace.Num() - 1;
}

TArray<FString> FDirLabDirectorFixture::TraceKinds(int32 FromMark) const
{
	TArray<FDirLabTraceEntry> Trace;
	Director->GetTrace(Trace);
	TArray<FString> Out;
	for (int32 I = 1 + FromMark; I < Trace.Num(); ++I)
	{
		const FDirLabTraceEntry& E = Trace[I];
		static const TCHAR* Names[] = {TEXT("Seed"), TEXT("Reject"), TEXT("Start"), TEXT("Interrupt"), TEXT("Queue"), TEXT("Refresh"), TEXT("Resume"), TEXT("Expire"), TEXT("End"), TEXT("Warn")};
		FString Text = Names[static_cast<int32>(E.Kind)];
		if (E.Rule.IsValid()) Text += TEXT(":") + E.Rule.Node.ToString();
		if (!E.Reason.IsNone()) Text += TEXT(":") + E.Reason.ToString();
		if (E.ScoreTotal > 0 || E.ScoreTrue >= 0) Text += FString::Printf(TEXT(" score=%d/%d"), E.ScoreTrue, E.ScoreTotal);
		Out.Add(Text);
	}
	return Out;
}

double FDirLabDirectorFixture::TimeOf(EDirLabTraceKind Kind, const FString& Node, int32 Occurrence) const
{
	TArray<FDirLabTraceEntry> Trace;
	Director->GetTrace(Trace);
	for (const FDirLabTraceEntry& E : Trace)
	{
		if (E.Kind == Kind && E.Rule.Node.ToString() == Node && Occurrence-- == 0) return E.Time;
	}
	return -1.0;
}
#endif
