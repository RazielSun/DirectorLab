// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

using UnrealBuildTool;

public class DirectorLab : ModuleRules
{
	public DirectorLab(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "DirectorLabCore", "DeveloperSettings", "UnrealNodeLang", "UnrealNodeLangCompiler" });
		PrivateDependencyModuleNames.AddRange(new string[] { "AssetRegistry", "LevelSequence", "MovieScene", "MovieSceneTracks", "Slate", "SlateCore", "AIModule", "GameplayTasks" });
	}
}
