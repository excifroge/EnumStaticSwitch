// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

using UnrealBuildTool;

public class EnumStaticSwitch : ModuleRules
{
	public EnumStaticSwitch(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "RHI" });
	}
}
