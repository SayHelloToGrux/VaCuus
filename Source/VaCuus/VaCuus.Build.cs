// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT

using UnrealBuildTool;
#if !UE_5_0_OR_LATER
using System;
using System.IO;
using Tools.DotNETCommon;
#endif

public class VaCuus : ModuleRules
{
	public VaCuus(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
#if !UE_5_0_OR_LATER
		// UE 4.27 defaults modules to C++14; the plugin's code is C++17 (UE5 builds it as C++20).
		CppStandard = CppStandardVersion.Cpp17;
		// UE5 adds a module's Internal/ folder to the include path of same-plugin dependents; 4.27 does not.
		PublicIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "Internal"));
#endif

		PublicDependencyModuleNames.AddRange(new string[] {
			// EMouseCursor::Type is part of the published interactive snapshot
			// (VaCuusInteractiveSnapshot.h) and lives in ApplicationCore. Engine
			// re-exports ApplicationCore only when bCompileAgainstApplicationCore is
			// set, so depend on it directly rather than inheriting it by luck.
			"ApplicationCore",
			"Core",
			"CoreUObject",
			"Engine",

			// FKey is part of the published input-event payload
			// (VaCuusInputEvent.h). Engine happens to re-export InputCore, but the
			// dependency is ours, so it is declared rather than inherited.
			"InputCore",
			"EnhancedInput",

			// PUBLIC, not private, and the reason is a header: VaCuusTextureRegistry.h
			// lives in Public/ and exposes FTextureRHIRef (the stable RHI reference the
			// render-thread mirror binds), and VaCuusSubsystem.h includes it for the two
			// UENUMs that carry default values on RegisterTexture. A PRIVATE dependency
			// does not propagate the include path to consumers, so a game module including
			// VaCuusSubsystem.h would fail to find RHIResources.h. Same rule, and the same
			// wording, as VaCuusRender.Build.cs already states for its own replayer header.
			"RHI"
		});

		PrivateDependencyModuleNames.AddRange(new string[] {
			"Json",
			// IPluginManager, for the plugin's own Content/DevUI document root (D19).
			// Runtime module, so a packaged game resolves the same root.
			"Projects",

			// The M5 style registry (VaCuusStyleSet.cpp) pushes its render-thread proxy
			// mirror via ENQUEUE_RENDER_COMMAND and fences unregistration on
			// FRenderCommandFence -- RenderCore -- with FRHICommandListImmediate in the
			// command signatures -- RHI, which is PUBLIC above since
			// VaCuusTextureRegistry.h exposes FTextureRHIRef. Engine happens to re-export
			// both, but the dependency is ours, so it is declared rather than inherited
			// (the InputCore rule above).
			"RenderCore",

			"GameplayTags",
			"VaCuusRml"
		});

		if (Target.bBuildEditor)
		{
			// ITargetPlatform::SupportsFeature, for the per-platform bulk-data flag
			// decision inside UVaCuusBundle::Serialize's cook branch -- editor targets
			// only, which is the only place a cook save can run. The pack/cook code
			// itself is WITH_EDITOR in this Runtime module (bundle-cook.md section 1):
			// the class a cooked game deserializes must live here, and the cooker runs
			// an editor target, so the packing code is present exactly where PreSave
			// needs it. VaCuusEditor contributes only the asset factory.
			PrivateDependencyModuleNames.Add("TargetPlatform");
#if !UE_5_0_OR_LATER
			PrivateDependencyModuleNames.Add("AssetRegistry");
#endif
		}

		// ------------------------------------------------------------------
		// PACKAGING THE UI DOCUMENTS (Task 14, item A).
		//
		// WHY IT IS HERE AND NOT IN Config/FilterPlugin.ini, which is where the plan expected
		// it. That file is read ONLY by `RunUAT BuildPlugin`, i.e. it decides the contents of
		// a redistributable plugin zip (Scripts/BuildPluginCommand.Automation.cs:472 loads it,
		// :453 reads the section), and the default filter that command builds first already
		// includes /Content/... (:465) -- so the DevUI documents were never missing from a
		// plugin zip, and nothing in CopyBuildToStagingDirectory or DeploymentContext consults
		// that file at all. Editing it would have changed nothing about a packaged game.
		//
		// THIS is what stages loose files into a COOKED GAME: UBT expands the wildcards below
		// at build time (Configuration/UEBuildBinary.cs:211-219) and writes the results into
		// the .target receipt, and CopyBuildToStagingDirectory hands that receipt to
		// DeploymentContext.StageRuntimeDependenciesFromReceipt
		// (CopyBuildToStagingDirectory.Automation.cs:1796, DeploymentContext.cs:1040-1056).
		// ProjectPackagingSettings' DirectoriesToAlwaysStageAsUFS cannot do it either: those
		// entries are resolved against the PROJECT's content root
		// (CopyBuildToStagingDirectory.Automation.cs:2054), never a plugin's.
		//
		// UFS, not NonUFS: FVaCuusFileInterface::Open goes through
		// FPlatformFileManager::Get().GetPlatformFile(), i.e. through the pak layer, and
		// IPlugin::GetContentDir() resolves the same way in a staged build as in the editor
		// (PluginManager.cpp's GetContentDir is FPaths::GetPath(FileName)/Content, and it is
		// in the Runtime `Projects` module). So a document inside the pak opens with no
		// special casing anywhere in VaCuus.
		//
		// EXTENSION-SCOPED RATHER THAN `Content/DevUI/...`, deliberately: RuntimeDependencies
		// bypasses the cooker, so sweeping a whole content directory is how a .uasset ends up
		// staged raw and unusable. Listing the loose formats VaCuus actually reads keeps that
		// impossible by construction. The image list is exactly what the recorder accepts
		// (VaCuusRecordingRenderInterface.cpp:469 -- PNG, JPEG and UEJPEG; every other format
		// is refused at the probe), and the font list is what RmlUi's FreeType interface
		// loads.
		//
		// KNOWN CAVEAT, AND IT IS SHARPER THAN A BUILD-ORDER NOTE: a document added to DevUI
		// can be missing from an ordinary package, silently. "Packaging builds first" is not
		// the protection it looks like.
		//
		// The wildcards below are expanded during MAKEFILE GENERATION, not on every build:
		// UEBuildTarget calls Binary.PrepareRuntimeDependencies once while constructing the
		// makefile (UEBuildTarget.cs:3139) and serialises the resulting receipt into the
		// WriteMetadata action's input file right there (UEBuildTarget.cs:3627), which is that
		// action's ONLY input. A build that reuses a cached makefile therefore re-emits the
		// receipt frozen at the last generation; it re-expands nothing.
		//
		// And a new .rml does not invalidate that cache. UBT's invalidation set is broad but
		// it is a set of BUILD INPUTS, never of content: directories that hold .cpp/.h, and
		// only when files are ADDED or REMOVED from them (TargetMakefile.cs:922-957 -- editing
		// a source file recompiles through the action graph without touching the makefile);
		// every module's .Build.cs, the .Target.cs, every .uplugin, Build.version and every
		// ini in the Engine/Game/Encryption/Crypto (plus, for an editor target, Editor)
		// hierarchies, all of which arrive as ExternalDependencies
		// (UEBuildTarget.cs:3455-3487) and are timestamp-compared at TargetMakefile.cs:971-982;
		// plus the platform SDK, the UHT markup set, the command line, BuildConfiguration.xml
		// and the UBT/UHT assemblies themselves. A plugin's Content directory is in none of
		// them. So a SECOND BuildCookRun, after a document was added since the first, can
		// legitimately reuse the makefile, re-emit the old receipt and stage every document
		// except the new one, with no warning anywhere.
		//
		// SO, WHEN A DOCUMENT IS ADDED: touch this file -- it is Module.RulesFile, i.e. an
		// ExternalDependency (UEBuildTarget.cs:3459), so its timestamp alone forces
		// regeneration -- or pass -Rebuild, which deletes the makefile outright
		// (TargetDescriptor.cs:132 -> BuildMode.cs:196-201 -> CleanMode.cs:181). A commit that
		// also adds or removes a .cpp/.h happens to do it for free, which is the likeliest
		// reason this has not bitten yet.
		// *.js / *.mjs joined 2026-08-01: the M4 demo's hud logic and every CLI bundle are
		// loose scripts the VFS reads exactly like documents -- the first packaged-game gate
		// run shipped a pak with every .rml staged and m4_hud_logic.js missing, a document
		// that boots with dead JS and one Error naming the path. (The M4 live-reload watcher
		// gained these extensions; this list is the staging twin and MUST track it -- as must
		// VaCuusBundleFormat::GetPackedExtensions(), the bundle pack's copy of this list.)
		//
		// Configured Shipping bundles ship without loose duplicates. UE 4.27 also
		// stages loose files if no bundle is configured. Non-Shipping packaged
		// builds stage BOTH: the bundle mounts first, so behavior matches Shipping, while
		// the loose files stay available for `vacuus.Bundle.Enable 0` A/B debugging -- and
		// the M==0 serving assertion in the packaged gate is what proves the bundle, not
		// the loose copies, actually served. The gate itself, and the extension list, now
		// live in StageDevUI below so a consuming plugin shares both rather than copying them.
		StageDevUI(this, Target, "$(PluginDir)/Content/DevUI");
	}

	/**
	 * The loose formats VaCuus reads, and the one list a consumer must not re-type.
	 *
	 * MUST TRACK VaCuusBundleFormat::GetPackedExtensions() and the live-reload watcher's
	 * whitelist, for the reason the block above records: these are the formats the VFS
	 * actually reads. The image list is exactly what the recorder accepts
	 * (VaCuusRecordingRenderInterface.cpp:295 -- PNG, JPEG and UEJPEG; every other format is
	 * refused at the probe), and the font list is what RmlUi's FreeType interface loads.
	 */
	private static readonly string[] DevUIStagedPatterns = new string[] {
		"*.rml", "*.rcss", "*.css", "*.js", "*.mjs", "*.png", "*.jpg", "*.jpeg", "*.svg", "*.json", "*.ttf", "*.otf"
	};

	/**
	 * Stages one DevUI tree for loose-file use. CALL THIS FROM A CONSUMING
	 * PLUGIN'S OWN .Build.cs:
	 *
	 *     VaCuus.StageDevUI(this, Target, "$(PluginDir)/Content/DevUI");
	 *
	 * A consuming module calls the helper so the globs expand against its own $(PluginDir).
	 * This shares VaCuus's extension list and Shipping gate without duplicating staging rules.
	 * ProjectPackagingSettings' DirectoriesToAlwaysStageAsUFS resolves against the PROJECT's
	 * content root (CopyBuildToStagingDirectory.Automation.cs:2054), so that setting does not
	 * automatically stage a consuming plugin's documents for loose-file development.
	 *
	 * UE5 Shipping serves the cooked bundle only. UE 4.27 follows that policy when the
	 * project's target-platform Game config names a bundle. The project still needs to
	 * arrange for the referenced asset to be cooked. Without a configured bundle, UE 4.27
	 * Shipping stages these supported loose formats as UFS and excludes Tests directories.
	 *
	 * THE MAKEFILE-CACHE TRAP APPLIES TO THE CALLER'S FILE, not this one: the wildcards are
	 * expanded during makefile GENERATION and frozen into the .target receipt, and a plugin's
	 * Content directory is not a UBT invalidation input. So when a document is ADDED, touch
	 * the .Build.cs that called this (it is that module's Module.RulesFile, i.e. an
	 * ExternalDependency -- UEBuildTarget.cs:3459) or pass -Rebuild. The long-form chain is in
	 * the comment above.
	 */
	public static void StageDevUI(ModuleRules Rules, ReadOnlyTargetRules Target, string DevUIDir)
	{
		// Target.Configuration is readable in rules code because rules run
		// per-target-per-configuration (ReadOnlyTargetRules.Configuration => Inner.Configuration,
		// ReadOnlyTargetRules.cs).
		if (Target.Configuration == UnrealTargetConfiguration.Shipping)
		{
#if !UE_5_0_OR_LATER
			// A plain config read is not a makefile input: without this, clearing or setting
			// BundleAssetPath reuses a receipt that staged (or omitted) the loose UI under the old
			// value. Every existing project Game ini that can carry the key invalidates the
			// makefile when edited (UEBuildTarget.cs:2003, TargetMakefile.cs:509-521). Only
			// existing files are listed: a missing dependency would invalidate every build, so a
			// platform Game ini created later needs a touch of DefaultGame.ini or -Rebuild.
			if (Target.ProjectFile != null)
			{
				string ConfigDir = Path.Combine(Target.ProjectFile.Directory.FullName, "Config");
				string IniPlatform = ConfigHierarchy.GetIniPlatformName(Target.Platform);
				foreach (string Ini in new string[] {
					Path.Combine(ConfigDir, "DefaultGame.ini"),
					Path.Combine(ConfigDir, IniPlatform, IniPlatform + "Game.ini") })
				{
					if (File.Exists(Ini))
					{
						Rules.ExternalDependencies.Add(Ini);
					}
				}
			}
			ConfigHierarchy GameConfig = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game,
				Target.ProjectFile != null ? Target.ProjectFile.Directory : null, Target.Platform);
			string BundleAssetPath;
			if (!GameConfig.GetString("VaCuus", "BundleAssetPath", out BundleAssetPath) ||
				string.IsNullOrWhiteSpace(BundleAssetPath))
			{
				StageLegacyShippingDevUI(Rules, Target, DevUIDir);
			}
#endif
			return;
		}

		foreach (string Pattern in DevUIStagedPatterns)
		{
			// `.../` before the pattern so subdirectories are included -- img/ and fonts/
			// today, and whatever a document references tomorrow. FileFilter resolves `...`
			// as "any depth" (EpicGames.Core/FileFilter.cs).
			Rules.RuntimeDependencies.Add(DevUIDir + "/.../" + Pattern, StagedFileType.UFS);
		}
	}

#if !UE_5_0_OR_LATER
	private static void StageLegacyShippingDevUI(ModuleRules Rules, ReadOnlyTargetRules Target, string DevUIDir)
	{
		// Resolve the source root before filtering, since runtime dependency globs
		// cannot express an exclusion for Tests at any depth.
		string SourceDir = DevUIDir;
		if (DevUIDir.StartsWith("$(", StringComparison.Ordinal))
		{
			int End = DevUIDir.IndexOf(')');
			if (End < 0)
			{
				throw new BuildException("Invalid DevUI directory: {0}", DevUIDir);
			}
			string Variable = DevUIDir.Substring(2, End - 2);
			string BaseDir;
			switch (Variable)
			{
				case "PluginDir":
					BaseDir = Rules.PluginDirectory;
					break;
				case "ModuleDir":
					BaseDir = Rules.ModuleDirectory;
					break;
				case "ProjectDir":
					BaseDir = Target.ProjectFile != null ? Target.ProjectFile.Directory.FullName : Rules.EngineDirectory;
					break;
				case "EngineDir":
					BaseDir = Rules.EngineDirectory;
					break;
				default:
					BaseDir = Environment.GetEnvironmentVariable(Variable);
					break;
			}
			if (string.IsNullOrEmpty(BaseDir))
			{
				throw new BuildException("DevUI directory variable '{0}' is not defined", Variable);
			}
			SourceDir = BaseDir + DevUIDir.Substring(End + 1);
		}
		var Directory = new DirectoryReference(SourceDir);
		if (!DirectoryReference.Exists(Directory))
		{
			return;
		}

		var Filter = new FileFilter();
		foreach (string Pattern in DevUIStagedPatterns)
		{
			Filter.Include(".../" + Pattern);
		}
		Filter.Exclude(".../Tests/...");
		foreach (FileReference File in Filter.ApplyToDirectory(Directory, true))
		{
			Rules.RuntimeDependencies.Add(File.FullName, StagedFileType.UFS);
		}
	}
#endif
}
