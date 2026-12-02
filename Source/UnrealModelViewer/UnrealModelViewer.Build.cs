// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealModelViewer : ModuleRules
{
	public UnrealModelViewer(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "InterchangeEngine" });

		PrivateDependencyModuleNames.AddRange(new string[] { "MeshDescription", "StaticMeshDescription" });

		RuntimeDependencies.Add(
			"$(TargetOutputDir)/ThirdPartyLicenses/ufbx-LICENSE.txt",
			"$(ModuleDir)/Private/ThirdParty/ufbx/LICENSE",
			StagedFileType.NonUFS);

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });
		
		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
