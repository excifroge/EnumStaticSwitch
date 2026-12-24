// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

using UnrealBuildTool;

public class EnumStaticSwitchEditor : ModuleRules
{
	public EnumStaticSwitchEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Core", "CoreUObject", "Engine", "UnrealEd", "MaterialEditor", "EnumStaticSwitch",
			// Only used by the automation tests.
			"RenderCore", "RHI", "Slate", "SlateCore", "ToolMenus"
		});
	}
}
