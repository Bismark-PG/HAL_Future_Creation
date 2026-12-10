// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class HAL_Future_Creation : ModuleRules
{
	public HAL_Future_Creation(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "DeveloperSettings", "PhysicsCore", "UMG", "GameplayAbilities", "GameplayTags", "GameplayTasks", "GeometryFramework" });

		PrivateDependencyModuleNames.AddRange(new string[] { "Chaos", "ChaosCore", "Networking", "Sockets", "NetCore", "Slate", "SlateCore", "Niagara", "GeometryCore", "MovieScene", "MovieSceneTracks" });
		// Editor automation constructs transient render LODs and reads back the real RHI fixture.
		if (Target.bBuildEditor) { PrivateDependencyModuleNames.AddRange(new string[] { "RHI", "RenderCore", "AudioMixer" }); }
		
		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
