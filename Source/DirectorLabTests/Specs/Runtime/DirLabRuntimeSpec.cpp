// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabConversation.h"
#include "DirLabSettings.h"
#include "DirLabSubsystem.h"
#include "Engine/World.h"
#include "Support/DirLabTestUtils.h"

TEST_CLASS_WITH_FLAGS(FDirLabRuntimeSpec, "DirectorLab.Runtime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TEST_METHOD(RunLinear)
	{
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: One. #line:a\nA: Two. #line:b\nA: Three. #line:c\n"));
		ASSERT_THAT(IsTrue(Compiled.bOk));
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>();
		Subsystem->ConfigureForTest();
		UDirLabConversation* Conversation = Subsystem->StartScriptForTest(Compiled.Script, TEXT("start"));
		ASSERT_THAT(IsNotNull(Conversation));
		const float Expected = FMath::Max(1.6f, 4.0f * 0.055f) + 0.25f;
		ASSERT_THAT(IsNear(Expected, Conversation->GetLineView().Duration, 0.001f));
		for (int32 Index = 0; Index < 40 && !Conversation->IsFinished(); ++Index) Subsystem->AdvanceForTest(0.25f);
		ASSERT_THAT(AreEqual(3, Conversation->GetShownLines().Num()));
		ASSERT_THAT(IsTrue(Conversation->IsFinished()));
	}

	TEST_METHOD(PauseFreezes)
	{
		const FDirLabCompileResult Compiled = DirLabTest::Compile(TEXT("A: Freeze me. #line:a\n"));
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>(); Subsystem->ConfigureForTest();
		UDirLabConversation* Conversation = Subsystem->StartScriptForTest(Compiled.Script, TEXT("start"));
		Conversation->Pause(); Subsystem->AdvanceForTest(0.25f);
		ASSERT_THAT(IsNear(0.0f, Conversation->GetLineView().Elapsed, 0.0001f));
	}

	TEST_METHOD(TriggerFifoBounded)
	{
		UDirLabSubsystem* Subsystem = NewObject<UDirLabSubsystem>(); Subsystem->ConfigureForTest(64);
		for (int32 Index = 0; Index < 65; ++Index) Subsystem->EnqueueTrigger(TEXT("Test"));
		Subsystem->AdvanceForTest(0.0f);
		ASSERT_THAT(AreEqual(64, Subsystem->GetProcessedTriggerCountForTest()));
		ASSERT_THAT(AreEqual(1, Subsystem->GetDroppedTriggerCountForTest()));
	}

	TEST_METHOD(NoCreateInEditorWorld)
	{
		UWorld* World = NewObject<UWorld>(); World->WorldType = EWorldType::Editor;
		const UDirLabSubsystem* Subsystem = GetDefault<UDirLabSubsystem>();
		ASSERT_THAT(IsFalse(Subsystem->ShouldCreateSubsystem(World)));
	}
};
#endif
