// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

using UnrealBuildTool;

public class DirectorLabTests : ModuleRules
{
	public DirectorLabTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bUseUnity = false;
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "Specs"));
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "DirectorLab", "DirectorLabCore", "UnrealNodeLang", "UnrealNodeLangCompiler", "CQTest", "Json", "Projects", "LevelSequence", "MovieScene", "DirectorLabUI", "UMG", "EngineSettings", "NetCore", "DirectorLabEditor", "AssetRegistry", "UnrealEd", "LevelEditor" });
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "..", "DirectorLabEditor", "Private"));
		// DirectorLab.Net.*: CQTest's PIE network component includes the Iris replication headers.
		SetupIrisSupport(Target);
	}
}
