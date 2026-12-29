// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS
#include "CQTest.h"
#include "DirLabDefaultHost.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Lifecycle/DirLabLifecycleTestFixture.h"

/*
 * The staging contract bridges build on (began / ended events, active stagings, IsActorStaged).
 * A scene stages only the local players taking part in it (split-screen).
 * The default stager restores invulnerability, AI and hiding when the last scene holding them ends, in any order.
 */
namespace FDirLabStagingContractPrivate
{
	FDirLabTriggerRequest WithRole(FName Role, AActor* Actor)
	{
		FDirLabTriggerRequest Request;
		Request.Roles.Add(Role, Actor);
		return Request;
	}
}

using namespace FDirLabStagingContractPrivate;

TEST_CLASS_WITH_FLAGS(FDirLabStagingContractSpec, "DirectorLab.Staging.Contract", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	/** Began before the scene starts, ended after the staging is released and before the scene's end; one id per pair. */
	TEST_METHOD(EventsPairWithTheScene)
	{
		FDirLabLifecycleTestFixture Fixture;
		AActor& Actor = Fixture.Spawner.SpawnActor<AActor>();
		TArray<FString> Order;
		int32 BeganId = 0, EndedId = -1;
		FDirLabStagingInfo Began;
		Fixture.Subsystem->OnStagingBegan.AddLambda([&](const FDirLabStagingInfo& Info) { Order.Add(TEXT("staging+")); BeganId = Info.StagingId; Began = Info; });
		Fixture.Subsystem->OnStagingEnded.AddLambda([&](const FDirLabStagingInfo& Info) { Order.Add(TEXT("staging-")); EndedId = Info.StagingId; });
		Fixture.Subsystem->OnConversationStarted.AddLambda([&](UDirLabConversation*) { Order.Add(TEXT("started")); });
		Fixture.Subsystem->OnConversationEnded.AddLambda([&](UDirLabConversation*, EDirLabEndReason) { Order.Add(TEXT("ended")); });
		UDirLabConversation* Scene = Fixture.Start(TEXT("A: One. #line:a\nA: Two. #line:b\n"), FString(), WithRole(TEXT("Hero"), &Actor));
		ASSERT_THAT(IsNotNull(Scene));
		ASSERT_THAT(IsTrue(BeganId != 0));
		ASSERT_THAT(IsTrue(Began.Profile == FName(TEXT("staged")) && Began.Conversation.Get() == Scene));
		ASSERT_THAT(IsTrue(Began.Request.Input == EDirLabInputStage::None && Began.Request.bDamageOff));
		ASSERT_THAT(AreEqual(1, Fixture.Subsystem->GetActiveStagings().Num()));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsActorStaged(&Actor), TEXT("a role actor is staged")));
		Scene->Stop();
		ASSERT_THAT(AreEqual(BeganId, EndedId));
		ASSERT_THAT(AreEqual(FString(TEXT("staging+|started|staging-|ended")), FString::Join(Order, TEXT("|"))));
		ASSERT_THAT(AreEqual(0, Fixture.Subsystem->GetActiveStagings().Num()));
		ASSERT_THAT(IsFalse(Fixture.Subsystem->IsActorStaged(&Actor)));
	}

	/** A conversation without a profile is never staged; a delayed one is staged when its delay ends. */
	TEST_METHOD(OnlyStagedScenesAnnounce)
	{
		FDirLabLifecycleTestFixture Fixture;
		int32 Began = 0;
		Fixture.Subsystem->OnStagingBegan.AddLambda([&Began](const FDirLabStagingInfo&) { ++Began; });
		const FDirLabCompileResult Plain = DirLabTest::Compile(TEXT("A: Bark. #line:a\n"));
		ASSERT_THAT(IsTrue(Plain.bOk));
		ASSERT_THAT(IsNotNull(Fixture.Subsystem->StartScriptForTest(Plain.Script, TEXT("start"))));
		ASSERT_THAT(AreEqual(0, Began));
		UDirLabConversation* Delayed = Fixture.Start(TEXT("A: Later. #line:b\n"), TEXT("delay: 1"));
		ASSERT_THAT(IsNotNull(Delayed));
		ASSERT_THAT(AreEqual(0, Began, TEXT("not while delayed")));
		Fixture.Subsystem->AdvanceForTest(1.5f);
		ASSERT_THAT(AreEqual(1, Began));
	}

	/** split-screen - the player whose pawn is a role is staged, the other keeps playing; a scene with no player
	 *  role stages the listener's player only (the one a sequence's camera cut is shown to). */
	TEST_METHOD(SplitScreenStagesOnlyThePlayersTakingPart)
	{
		FDirLabLifecycleTestFixture Fixture;
		APlayerController& First = Fixture.Spawner.SpawnActor<APlayerController>();
		ACharacter& FirstPawn = Fixture.Spawner.SpawnActor<ACharacter>();
		First.Possess(&FirstPawn);
		APlayerController& Second = Fixture.Spawner.SpawnActor<APlayerController>();
		ACharacter& SecondPawn = Fixture.Spawner.SpawnActor<ACharacter>();
		Second.Possess(&SecondPawn);
		Fixture.Subsystem->ReleaseHostForTest();
		Fixture.Subsystem->RegisterDefaultHost();
		UDirLabConversation* Talk = Fixture.Start(TEXT("A: You, over there. #line:a\n"), FString(), WithRole(TEXT("Hero"), &SecondPawn));
		ASSERT_THAT(IsNotNull(Talk));
		ASSERT_THAT(IsTrue(Second.IsMoveInputIgnored() && !First.IsMoveInputIgnored(), TEXT("only the player taking part")));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsLocalPlayerStaged(&Second) && !Fixture.Subsystem->IsLocalPlayerStaged(&First)));
		Talk->Stop();
		ASSERT_THAT(IsFalse(Second.IsMoveInputIgnored()));
		UDirLabConversation* Radio = Fixture.Start(TEXT("A: All units. #line:b\n"));
		ASSERT_THAT(IsNotNull(Radio));
		ASSERT_THAT(IsTrue(First.IsMoveInputIgnored() && !Second.IsMoveInputIgnored(), TEXT("no player role: the listener's player")));
		Radio->Stop();
		ASSERT_THAT(IsFalse(First.IsMoveInputIgnored() || Second.IsMoveInputIgnored()));
	}

	/** An offered role (the host's story cast) is staged only by a rule that lists it under roles:. */
	TEST_METHOD(AnOfferedRoleIsStagedOnlyWhenTheRuleNamesIt)
	{
		FDirLabLifecycleTestFixture Fixture;
		AActor& Speaker = Fixture.Spawner.SpawnActor<AActor>();
		AActor& Cast = Fixture.Spawner.SpawnActor<AActor>();
		FDirLabTriggerRequest Request = WithRole(TEXT("Speaker"), &Speaker);
		Request.Roles.Add(TEXT("Cast"), &Cast);
		Request.OfferedRoles.Add(TEXT("Cast"));
		UDirLabConversation* Plain = Fixture.Start(TEXT("Speaker: One. #line:a\n"), FString(), Request);
		ASSERT_THAT(IsNotNull(Plain));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsActorStaged(&Speaker)));
		ASSERT_THAT(IsFalse(Fixture.Subsystem->IsActorStaged(&Cast), TEXT("offered, not named: not staged")));
		Plain->Stop();
		UDirLabConversation* Named = Fixture.Start(TEXT("Cast: Two. #line:b\n"), TEXT("roles: [Speaker, Cast]"), Request);
		ASSERT_THAT(IsNotNull(Named));
		ASSERT_THAT(IsTrue(Fixture.Subsystem->IsActorStaged(&Cast), TEXT("named by the rule: staged")));
		Named->Stop();
	}

	/** Two scenes hide the same role and make the player invulnerable; the first to end restores nothing the
	 *  second still holds. */
	TEST_METHOD(DefaultStagerReleasesInAnyOrder)
	{
		FDirLabLifecycleTestFixture Fixture;
		APlayerController& Controller = Fixture.Spawner.SpawnActor<APlayerController>();
		ACharacter& Player = Fixture.Spawner.SpawnActor<ACharacter>();
		Controller.Possess(&Player);
		ACharacter& Extra = Fixture.Spawner.SpawnActor<ACharacter>();
		UDirLabDefaultHost* Host = NewObject<UDirLabDefaultHost>(Fixture.Subsystem);
		FDirLabStagingRequest Scene;
		Scene.bDamageOff = true;
		Scene.HideRoles.Add(TEXT("Extra"));
		Scene.RoleActors.Add(TEXT("Extra"), &Extra);
		FDirLabStagingHandle A, B;
		ASSERT_THAT(IsTrue(Host->ApplyStaging(Scene, A) && Host->ApplyStaging(Scene, B)));
		ASSERT_THAT(IsTrue(Extra.IsHidden() && !Player.CanBeDamaged()));
		Host->ReleaseStaging(A);
		ASSERT_THAT(IsTrue(Extra.IsHidden(), TEXT("the second scene still hides the role")));
		ASSERT_THAT(IsFalse(Player.CanBeDamaged(), TEXT("the second scene still holds damage off")));
		Host->ReleaseStaging(B);
		ASSERT_THAT(IsTrue(!Extra.IsHidden() && Player.CanBeDamaged()));
		// Something the game changed itself is never "restored" by a scene.
		Extra.SetActorHiddenInGame(true);
		FDirLabStagingHandle C;
		ASSERT_THAT(IsTrue(Host->ApplyStaging(Scene, C)));
		Host->ReleaseStaging(C);
		ASSERT_THAT(IsTrue(Extra.IsHidden(), TEXT("hidden by the game, stays hidden")));
	}
};
#endif
