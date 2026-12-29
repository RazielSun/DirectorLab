// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

using UnrealBuildTool;

public class DirectorLabEditor : ModuleRules
{
	public DirectorLabEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "DirectorLab", "DirectorLabCore", "UnrealNodeLang", "UnrealNodeLangCompiler", "UnrealNodeLangEditor", "UnrealEd", "AssetTools", "AssetRegistry", "Json", "LevelSequence", "MovieScene" });
	}
}
