using System.IO;
using UnrealBuildTool;

public class Vision : ModuleRules
{
	public Vision(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Make all subdirectories (Actors/, Components/, UI/, etc.) resolvable
		// from a simple #include "Actors/PianoKeyActor.h" style path.
		PublicIncludePaths.Add(ModuleDirectory);

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"MIDIDevice",
			"UMG",
			"Slate",
			"SlateCore",
			"XmlParser",
			"Niagara",
		});

		// The one switch for the maintainer's private experiments: the model trained on recordings of pianists, the
		// sounds fitted to recordings, and the panels that study them. Off unless Private/ENABLED exists, which Git
		// ignores and Tools/Private/Keep-Private.ps1 writes. A packaged game never has them, whatever the folder holds.
		string Switch = Path.Combine(ModuleDirectory, "..", "..", "Private", "ENABLED");
		bool bPrivate = Target.Type == TargetType.Editor && Target.Configuration != UnrealTargetConfiguration.Shipping && File.Exists(Switch);
		if (bPrivate) ExternalDependencies.Add(Switch);
		PublicDefinitions.Add("VISION_PRIVATE=" + (bPrivate ? "1" : "0"));

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "MeshDescription", "StaticMeshDescription", "MeshConversion", "AssetRegistry" });
		}

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore", "RenderCore", "RHI", "MediaAssets", "AudioMixer", "ImageCore", "Json", "JsonUtilities", "MoviePlayer",
		});

		// Windows draws the PDF pages in the sections panel.
		if (Target.Platform == UnrealTargetPlatform.Win64)
			PublicSystemLibraries.AddRange(new[] { "winmm.lib", "runtimeobject.lib", "shcore.lib", "shlwapi.lib" });

		if (!Target.bBuildEditor) StageLooseFiles(Target.Platform == UnrealTargetPlatform.Win64);
	}

	// What the packaged game reads from disk besides its cooked content. Content/Fonts, RecitalScenes and Performance/Sounds
	// are staged by Config/DefaultGame.ini. Tools/Release/check_package.py fails when something else gets in, or when one is missing.
	private void StageLooseFiles(bool bWindows)
	{
		string Root = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", ".."));

		// The sound program, its plug-in and its samples. Instrument/Build.ps1 makes them.
		Stage(bWindows ? "Instrument/Bin/PianoHost.exe" : "Instrument/Bin/PianoHost");
		string Plugin = Path.Combine(Root, "Instrument", "Bin", "Felt.vst3");
		if (Directory.Exists(Plugin))
		{
			foreach (string Item in Directory.EnumerateFiles(Plugin, "*", SearchOption.AllDirectories))
				Stage(Path.GetRelativePath(Root, Item).Replace('\\', '/'));
		}

		// The extras name Windows programs. Elsewhere none is offered yet.
		if (!bWindows) return;

		Stage("Launcher/Extras.txt");
		Stage("Launcher/Extras/check.py");
		foreach (string Lock in Directory.EnumerateFiles(Path.Combine(Root, "Launcher", "Extras"), "*.lock"))
			Stage("Launcher/Extras/" + Path.GetFileName(Lock));

		// What the accurate PDF reader runs. No training, no tests, and none of the small networks whose origin is not settled
		// (jumps, segno, turns, pulse): docs/origins.md.
		foreach (string Script in new[] { "alike", "beam_groups", "beam_sums", "bench", "clock", "clock_score", "clockread", "curves", "dashes", "doubling", "evidence",
			"experiments", "flag_count", "fuse", "heights", "joint_candidates", "jumps", "layout", "marks", "pdfpages", "pitch", "read_score", "regress", "rhythm", "second_look", "segno",
			"setup_reader", "severe_timing", "stemlines", "structural4", "sweep", "theory", "theory_repair", "turns", "twins", "words" })
			Stage("Tools/PdfScores/Reader/" + Script + ".py");
		foreach (string Item in new[] { "verify.py", "Reader/words.ps1", "Reader/clock-release.txt", "Reader/copisteria-9d7583f.zip", "Reader/LICENSE", "Reader/NOTICE", "Reader/clocksearch.dll" })
			Stage("Tools/PdfScores/" + Item);
		foreach (string Part in Directory.EnumerateFiles(Path.Combine(Root, "Tools", "PdfScores", "Reader", "weights")))
			Stage("Tools/PdfScores/Reader/weights/" + Path.GetFileName(Part));
		foreach (string Item in new[] { "Performance/pages.py", "Performance/score.py", "Performance/ocr.ps1", "Cinematic/align.py" })
			Stage("Tools/" + Item);
	}

	private void Stage(string Relative) { RuntimeDependencies.Add("$(ProjectDir)/" + Relative, StagedFileType.NonUFS); }
}

