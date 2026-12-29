// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "DirLabSubsystem.h"
#include "DirLabDirectorComponent.generated.h"

/**
 * Runs DirectorLab for as long as it lives, for a project that sets UDirLabSettings::bActivateOnRequest.
 * Put it on the game mode (or any actor that lives as long as the story should): a mode that carries it runs the
 * director, a mode without it leaves the world dormant. BeginPlay activates with Activation (empty fields: the project
 * settings); EndPlay deactivates what this component activated. A project that decides later (a gameplay experience,
 * a menu) turns bActivateOnBeginPlay off and calls ActivateDirector itself.
 */
UCLASS(ClassGroup = DirectorLab, meta = (BlueprintSpawnableComponent))
class DIRECTORLAB_API UDirLabDirectorComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UDirLabDirectorComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** What BeginPlay activates. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DirectorLab")
	FDirLabActivation Activation;

	/** Off: nothing happens at BeginPlay; call ActivateDirector. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DirectorLab")
	bool bActivateOnBeginPlay = true;

	/** Activates DirectorLab in this component's world with InActivation. Already active (the map list, another
	 *  component): does nothing and does not take ownership. True when this component now owns an activation. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab")
	bool ActivateDirector(const FDirLabActivation& InActivation);

	/** Deactivates what ActivateDirector activated; EndPlay calls it. */
	UFUNCTION(BlueprintCallable, Category = "DirectorLab")
	void DeactivateDirector();

	/** True once this component activated DirectorLab and has not deactivated it. */
	UFUNCTION(BlueprintPure, Category = "DirectorLab")
	bool HasActivatedDirector() const { return bActivatedDirector; }

	//~ UActorComponent
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UDirLabSubsystem* FindDirector() const;

	bool bActivatedDirector = false;
};
