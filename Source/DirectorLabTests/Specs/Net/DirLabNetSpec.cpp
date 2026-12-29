// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#if WITH_AUTOMATION_TESTS && WITH_EDITOR
#include "CQTest.h"
#include "Components/PIENetworkComponent.h"
#if ENABLE_PIE_NETWORK_TEST
#include "Blueprint/UserWidget.h"
#include "Components/MapTestSpawner.h"
#include "DirLabHost.h"
#include "DirLabSubsystem.h"
#include "DirLabUISubsystem.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameMapsSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"

/*
 * DirectorLab is network-safe but does not replicate the story. Modes on the host project's own
 * game mode (GlobalDefaultGameMode, the project's) and its default map:
 *  - dedicated server + 2 clients: no DirectorLab and no UI on the server, each client runs its own;
 *  - listen server + 1 client: the default stager touches only locally controlled players, never a remote player's pawn
 *    and no world-wide effect (AI hold, hide) in a networked world;
 *  - split-screen (2 local players): staging covers every local player; the choice and subtitle widgets belong to the
 *    first local player.
 * Every spec also prints the observed state per mode (AddInfo) for the risk baseline.
 */
namespace FDirLabNetSpecPrivate
{
	TSubclassOf<AGameModeBase> ProjectGameMode()
	{
		const FString Path = UGameMapsSettings::GetGlobalDefaultGameMode();
		UClass* Class = Path.IsEmpty() ? nullptr : LoadClass<AGameModeBase>(nullptr, *Path);
		return Class ? TSubclassOf<AGameModeBase>(Class) : TSubclassOf<AGameModeBase>(AGameModeBase::StaticClass());
	}

	FDirLabStagingRequest BlockingScene()
	{
		FDirLabStagingRequest Request;
		Request.Input = EDirLabInputStage::None;
		Request.Hud = EDirLabHudStage::None;
		Request.Ai = EDirLabAiStage::Hold;
		Request.bDamageOff = true;
		Request.bHideOthers = true;
		return Request;
	}

	void Players(UWorld* World, TArray<APlayerController*>& Local, TArray<APlayerController*>& Remote)
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (APlayerController* Controller = It->Get()) (Controller->IsLocalController() ? Local : Remote).Add(Controller);
		}
	}

	FString Describe(UWorld* World)
	{
		const UDirLabSubsystem* Dir = World->GetSubsystem<UDirLabSubsystem>();
		const UDirLabUISubsystem* UI = World->GetSubsystem<UDirLabUISubsystem>();
		TArray<APlayerController*> Local, Remote;
		Players(World, Local, Remote);
		const AActor* Listener = Dir && Dir->GetHost() ? Dir->GetHost()->GetListener() : nullptr;
		const UUserWidget* Choice = UI ? UI->GetChoiceWidget() : nullptr;
		return FString::Printf(TEXT("netmode %d: DirLabSubsystem %s (runtime %d, default host %d), UI subsystem %s (choice widget owner %s), local PCs %d, remote PCs %d, listener %s"),
			static_cast<int32>(World->GetNetMode()), Dir ? TEXT("yes") : TEXT("no"), Dir && Dir->IsRuntimeEnabled() ? 1 : 0, Dir && Dir->IsUsingDefaultHost() ? 1 : 0,
			UI ? TEXT("yes") : TEXT("no"), Choice ? *GetNameSafe(Choice->GetOwningPlayer()) : TEXT("-"), Local.Num(), Remote.Num(), *GetNameSafe(Listener));
	}

	bool AllHavePawns(UWorld* World, int32 Expected)
	{
		int32 Count = 0;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (It->Get() && It->Get()->GetPawn()) ++Count;
		}
		return Count >= Expected;
	}
}

using namespace FDirLabNetSpecPrivate;

NETWORK_TEST_CLASS(FDirLabNetDedicatedSpec, "DirectorLab.Net.DedicatedServer")
{
	FPIENetworkComponent<FBasePIENetworkComponentState> Network{ TestRunner, TestCommandBuilder, bInitializing };

	BEFORE_EACH()
	{
		FNetworkComponentBuilder<FBasePIENetworkComponentState>().AsDedicatedServer().WithClients(2).WithGameMode(ProjectGameMode()).Build(Network);
	}

	TEST_METHOD(ServerRunsNothingClientsRunTheirOwn)
	{
		Network
			.UntilClients(TEXT("client pawns"), [](FBasePIENetworkComponentState& Client) { return AllHavePawns(Client.World, 1); })
			.ThenServer(TEXT("server"), [this](FBasePIENetworkComponentState& Server)
			{
				AddInfo(TEXT("dedicated server: ") + Describe(Server.World));
				ASSERT_THAT(IsNull(Server.World->GetSubsystem<UDirLabUISubsystem>(), TEXT("no UI on a dedicated server")));
				ASSERT_THAT(IsNull(Server.World->GetSubsystem<UDirLabSubsystem>(), TEXT("DirectorLab does not run on a dedicated server")));
			})
			.ThenClients(TEXT("clients"), [this](FBasePIENetworkComponentState& Client)
			{
				AddInfo(FString::Printf(TEXT("client %d: "), Client.ClientIndex) + Describe(Client.World));
				const UDirLabSubsystem* Dir = Client.World->GetSubsystem<UDirLabSubsystem>();
				ASSERT_THAT(IsNotNull(Dir));
				TArray<APlayerController*> Local, Remote;
				Players(Client.World, Local, Remote);
				ASSERT_THAT(AreEqual(1, Local.Num()));
				ASSERT_THAT(IsTrue(Dir->GetHost() && Dir->GetHost()->GetListener() == Local[0]->GetPawn(), TEXT("the listener is this client's own pawn")));
			});
	}
};

NETWORK_TEST_CLASS(FDirLabNetListenSpec, "DirectorLab.Net.ListenServer")
{
	FPIENetworkComponent<FBasePIENetworkComponentState> Network{ TestRunner, TestCommandBuilder, bInitializing };

	BEFORE_EACH()
	{
		FNetworkComponentBuilder<FBasePIENetworkComponentState>().AsListenServer().WithClients(1).WithGameMode(ProjectGameMode()).Build(Network);
	}

	TEST_METHOD(StagingTouchesOnlyLocalPlayers)
	{
		Network
			.UntilServer(TEXT("both pawns on the server"), [](FBasePIENetworkComponentState& Server) { return AllHavePawns(Server.World, 2); })
			.UntilClients(TEXT("client pawn"), [](FBasePIENetworkComponentState& Client) { return AllHavePawns(Client.World, 1); })
			.ThenServer(TEXT("stage on the listen server"), [this](FBasePIENetworkComponentState& Server)
			{
				AddInfo(TEXT("listen server: ") + Describe(Server.World));
				UDirLabSubsystem* Dir = Server.World->GetSubsystem<UDirLabSubsystem>();
				ASSERT_THAT(IsNotNull(Dir));
				IDirLabHost* Host = Dir->GetHost();
				ASSERT_THAT(IsNotNull(Host));
				TArray<APlayerController*> Local, Remote;
				Players(Server.World, Local, Remote);
				ASSERT_THAT(IsTrue(Local.Num() == 1 && Remote.Num() == 1));
				APawn* RemotePawn = Remote[0]->GetPawn();
				ASSERT_THAT(IsNotNull(RemotePawn));
				FDirLabStagingHandle Handle;
				ASSERT_THAT(IsTrue(Host->ApplyStaging(BlockingScene(), Handle)));
				AddInfo(FString::Printf(TEXT("listen server staged: local move ignored %d, remote move ignored %d, remote pawn hidden %d, remote pawn damageable %d"),
					Local[0]->IsMoveInputIgnored() ? 1 : 0, Remote[0]->IsMoveInputIgnored() ? 1 : 0, RemotePawn->IsHidden() ? 1 : 0, RemotePawn->CanBeDamaged() ? 1 : 0));
				const bool bLocalStaged = Local[0]->IsMoveInputIgnored();
				const bool bRemoteUntouched = !Remote[0]->IsMoveInputIgnored() && !RemotePawn->IsHidden() && RemotePawn->CanBeDamaged();
				Host->ReleaseStaging(Handle);
				ASSERT_THAT(IsTrue(bLocalStaged, TEXT("the listen server's own player is staged")));
				ASSERT_THAT(IsTrue(bRemoteUntouched, TEXT("the remote player's controller and pawn are not touched")));
				ASSERT_THAT(IsFalse(Local[0]->IsMoveInputIgnored()));
			})
			.ThenClients(TEXT("stage on the client"), [this](FBasePIENetworkComponentState& Client)
			{
				AddInfo(TEXT("listen client: ") + Describe(Client.World));
				UDirLabSubsystem* Dir = Client.World->GetSubsystem<UDirLabSubsystem>();
				ASSERT_THAT(IsNotNull(Dir));
				IDirLabHost* Host = Dir->GetHost();
				ASSERT_THAT(IsNotNull(Host));
				TArray<APlayerController*> Local, Remote;
				Players(Client.World, Local, Remote);
				ASSERT_THAT(AreEqual(1, Local.Num()));
				FDirLabStagingHandle Handle;
				ASSERT_THAT(IsTrue(Host->ApplyStaging(BlockingScene(), Handle)));
				const bool bStaged = Local[0]->IsMoveInputIgnored();
				Host->ReleaseStaging(Handle);
				ASSERT_THAT(IsTrue(bStaged, TEXT("the client stages its own player")));
				ASSERT_THAT(IsFalse(Local[0]->IsMoveInputIgnored()));
			});
	}
};

TEST_CLASS_WITH_FLAGS(FDirLabSplitScreenSpec, "DirectorLab.Net.SplitScreen", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
{
	TUniquePtr<FMapTestSpawner> Spawner;

	BEFORE_EACH()
	{
		const FString Map = FPackageName::ObjectPathToPackageName(UGameMapsSettings::GetGameDefaultMap());
		Spawner = MakeUnique<FMapTestSpawner>(FPackageName::GetLongPackagePath(Map), FPackageName::GetShortName(Map));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
	}

	UWorld& World() { return Spawner->GetWorld(); }

	TEST_METHOD(EveryLocalPlayerIsStaged)
	{
		TestCommandBuilder
			.StartWhen(TEXT("first player"), [this] { return AllHavePawns(&World(), 1); }, FTimespan::FromSeconds(30))
			.Then(TEXT("standalone probe, second local player"), [this]
			{
				AddInfo(TEXT("standalone: ") + Describe(&World()));
				ASSERT_THAT(IsNotNull(UGameplayStatics::CreatePlayer(&World(), -1, true), TEXT("a second local player")));
			})
			.Until(TEXT("two local players with pawns"), [this] { return AllHavePawns(&World(), 2); }, FTimespan::FromSeconds(30))
			.Then(TEXT("stage"), [this]
			{
				AddInfo(TEXT("split-screen: ") + Describe(&World()));
				UDirLabSubsystem* Dir = World().GetSubsystem<UDirLabSubsystem>();
				ASSERT_THAT(IsTrue(Dir && Dir->GetHost()));
				TArray<APlayerController*> Local, Remote;
				Players(&World(), Local, Remote);
				ASSERT_THAT(AreEqual(2, Local.Num()));
				FDirLabStagingHandle Handle;
				ASSERT_THAT(IsTrue(Dir->GetHost()->ApplyStaging(BlockingScene(), Handle)));
				AddInfo(FString::Printf(TEXT("split-screen staged: player 0 move ignored %d, player 1 move ignored %d"), Local[0]->IsMoveInputIgnored() ? 1 : 0, Local[1]->IsMoveInputIgnored() ? 1 : 0));
				const bool bBoth = Local[0]->IsMoveInputIgnored() && Local[1]->IsMoveInputIgnored();
				Dir->GetHost()->ReleaseStaging(Handle);
				ASSERT_THAT(IsTrue(bBoth, TEXT("a scene stages every local player")));
				ASSERT_THAT(IsFalse(Local[0]->IsMoveInputIgnored() || Local[1]->IsMoveInputIgnored()));
				const UDirLabUISubsystem* UI = World().GetSubsystem<UDirLabUISubsystem>();
				const UUserWidget* Choice = UI ? UI->GetChoiceWidget() : nullptr;
				ASSERT_THAT(IsTrue(Choice && Choice->GetOwningPlayer() == UGameplayStatics::GetPlayerController(&World(), 0), TEXT("the choice widget belongs to the first local player")));
			});
	}
};

#endif // ENABLE_PIE_NETWORK_TEST
#endif
