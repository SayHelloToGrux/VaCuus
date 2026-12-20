// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT

using UnrealBuildTool;

public class VaCuusCommonUI : ModuleRules
{
	public VaCuusCommonUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
#if !UE_5_0_OR_LATER
		// UE 4.27 defaults modules to C++14; the companion's code is C++17 like VaCuus itself.
		CppStandard = CppStandardVersion.Cpp17;
#endif

		PublicDependencyModuleNames.AddRange(new[] {
			"Core", "CoreUObject", "Engine", "InputCore", "SlateCore", "UMG",
			"CommonUI", "CommonInput", "VaCuus", "VaCuusRender"
		});
		PrivateDependencyModuleNames.Add("Slate");
	}
}
