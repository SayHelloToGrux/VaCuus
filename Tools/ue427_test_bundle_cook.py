"""Exercise UE 4.27 iterative bundle cooks in a disposable content-only project."""
import argparse
import hashlib
import json
import msvcrt
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", required=True, type=Path)
    parser.add_argument("--plugin", required=True, type=Path)
    parser.add_argument("--work", required=True, type=Path)
    args = parser.parse_args()
    args.work.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="BundleCook-", dir=str(args.work.resolve())))
    plugin = args.plugin.resolve()
    project = root / "BundleTest.uproject"
    project.write_text(json.dumps({
        "FileVersion": 3,
        "AdditionalPluginDirectories": [str(plugin.parent)],
        "Plugins": [{"Name": "VaCuus", "Enabled": True}, {"Name": "RiderLink", "Enabled": False}],
    }))
    config = root / "Config" / "DefaultGame.ini"
    config.parent.mkdir()
    (config.parent / "DefaultEngine.ini").write_text(
        "[AssetRegistry]\n" + "".join("+BlacklistPackagePathScanFilters=/VaCuus/" + path + "\n"
                                      for path in ("Bundles", "Demo", "Spike", "M_VaCuusWorldPanel")))
    settings = ("[/Script/UnrealEd.ProjectPackagingSettings]\n"
                '+DirectoriesToNeverCook=(Path="/VaCuus")\n')
    config.write_text(settings)
    loose = root / "Content" / "DevUI" / "probe.js"
    loose.parent.mkdir(parents=True)
    loose.write_bytes(b"// BUNDLE_REVISION_A")
    asset = root / "Content" / "Manual" / "DevUIBundle.uasset"
    asset.parent.mkdir()
    # The 4.27 marker is not shipped with the plugin (a second discoverable marker would make
    # UE5 cooks pack the DevUI tree twice). Author one in the disposable project instead.
    author_log = root / "00-author.log"
    subprocess.run([str(args.editor.resolve()), str(project),
                    "-ExecCmds=vacuus.Bundle.CreateAsset /Game/Manual/DevUIBundle;Quit",
                    "-nohmd", "-nosound", "-unattended", "-nopause", "-nosplash", "-RenderOffscreen",
                    "-abslog=" + str(author_log)], cwd=root, stdout=subprocess.DEVNULL, timeout=600)
    if not asset.exists():
        raise RuntimeError("Could not author the bundle marker: " + str(author_log))
    source_hash = hashlib.sha256(asset.read_bytes()).digest()
    cooked = root / "Saved/Cooked/WindowsNoEditor/BundleTest/Content/Manual/DevUIBundle.uexp"

    def cook(name, commandlet, *extra, expected_failure=False):
        log = root / (name + ".log")
        map_name = "/Game/Manual/DevUIBundle" if "-CookSinglePackageNoRefs" in extra else "/Engine/Maps/Entry"
        cmd = [str(args.editor.resolve()), str(project), commandlet, "-TargetPlatform=WindowsNoEditor",
               "-Map=" + map_name, "-SkipEditorContent", "-nohmd", "-nosound", "-unattended",
               "-nopause", "-nosplash", "-RenderOffscreen", "-CrashForUAT", "-abslog=" + str(log), *extra]
        result = subprocess.run(cmd, cwd=root, stdout=subprocess.DEVNULL, timeout=600)
        output = log.read_text(encoding="utf-8-sig", errors="replace")
        if expected_failure:
            if not result.returncode or "Cannot cook the DevUI bundle:" not in output:
                raise RuntimeError("Expected bundle pack failure: " + str(log))
            return output
        if result.returncode or "finished execution (result 0)" not in output or "LogWindows: Error:" in output:
            raise RuntimeError("Cook failed: " + str(log))
        return output

    def check(condition, message):
        if not condition:
            raise RuntimeError(message + " (" + str(root) + ")")

    first = cook("01-loose", "-run=Cook")
    check("DevUI cook snapshot:" not in first and not cooked.exists(), "Loose-only cook packed a bundle")
    unchanged_map = root / "Saved/Cooked/WindowsNoEditor/Engine/Content/Maps/Entry.umap"
    map_timestamp = unchanged_map.stat().st_mtime_ns
    loose.write_bytes(b"// BUNDLE_REVISION_A2")
    loose_only = cook("01-loose-iterate", "CookCommandlet", "-iterate")
    check("DevUI cook snapshot:" not in loose_only and unchanged_map.stat().st_mtime_ns == map_timestamp,
          "A loose-only edit fingerprinted the tree or rebuilt an unrelated map")
    config.write_text(settings + '+DirectoriesToAlwaysCook=(Path="/Game/Manual")\n')
    first = cook("02-manual", "-run=CookCommandlet")
    check(first.count("DevUI cook snapshot:") == 1 and loose.read_bytes() in cooked.read_bytes(),
          "Manually included bundle did not serialize a single snapshot")
    timestamp = cooked.stat().st_mtime_ns
    map_timestamp = unchanged_map.stat().st_mtime_ns
    unchanged = cook("03-unchanged", "CookCommandlet", "-iterate")
    check(unchanged.count("DevUI cook snapshot:") == 1 and cooked.stat().st_mtime_ns == timestamp,
          "Unchanged positional cook did not keep the package")
    receipts = list((root / "Saved/VaCuus/BundleCook/WindowsNoEditor").glob("*.txt"))
    check(len(receipts) == 1, "Expected one successful bundle receipt")
    receipts[0].unlink()
    loose.write_bytes(b"// BUNDLE_REVISION_B")
    missing = cook("04-missing", "-run=Cook", "-iterate", "-IgnoreIniSettingsOutOfDate")
    check(missing.count("DevUI cook snapshot:") == 1 and loose.read_bytes() in cooked.read_bytes(),
          "Missing fingerprint certified stale bytes")
    loose.write_bytes(b"// BUNDLE_REVISION_C")
    changed = cook("05-changed", "CookCommandlet", "-iterate", "-IgnoreIniSettingsOutOfDate")
    check(changed.count("DevUI cook snapshot:") == 1 and loose.read_bytes() in cooked.read_bytes(),
          "Changed fingerprint certified stale bytes")
    check(unchanged_map.stat().st_mtime_ns == map_timestamp,
          "Bundle invalidation rebuilt an unrelated map")
    timestamp = cooked.stat().st_mtime_ns
    cook("06-tracked", "-run=Cook", "-iterate")
    check(cooked.stat().st_mtime_ns == timestamp and loose.read_bytes() in cooked.read_bytes(),
          "Ordinary iteration did not retain the verified edit")
    receipt = receipts[0].read_bytes()
    previous_bytes = cooked.read_bytes()
    with loose.open("r+b") as locked:
        msvcrt.locking(locked.fileno(), msvcrt.LK_NBLCK, 1)
        try:
            cook("unreadable", "-run=Cook", "-iterate", "-IgnoreIniSettingsOutOfDate", expected_failure=True)
        finally:
            msvcrt.locking(locked.fileno(), msvcrt.LK_UNLCK, 1)
    check(cooked.read_bytes() == previous_bytes and receipts[0].read_bytes() == receipt,
          "Failed snapshot published cooked data or a fingerprint")
    full = cook("07-fullload", "-run=Cook", "-FullLoadAndSave", "-ConcurrentSave")
    check(full.count("DevUI cook snapshot:") == 1 and loose.read_bytes() in cooked.read_bytes(),
          "Concurrent FullLoadAndSave did not serialize the bundle snapshot")
    with (config.parent / "DefaultEngine.ini").open("a") as ini:
        ini.write("\n[SystemSettings]\nSavePackage.EnableNewSave=1\n")
    cook("08-newsave", "-run=Cook")
    baseline = cooked.read_bytes()
    check(loose.read_bytes() in baseline, "Alternate saver omitted the script")
    timestamp = cooked.stat().st_mtime_ns
    comparison = cook("09-diff", "-run=Cook", "-DIFFONLY", "-DIFFNORANDCOOK", "-CookSinglePackageNoRefs")
    check("SavePackage.EnableNewSave:1" in comparison and comparison.count("DevUI cook snapshot:") == 1 and
          cooked.stat().st_mtime_ns == timestamp and cooked.read_bytes() == baseline,
          "Diff-only cook changed its reference package or missed staging")
    check(not any("DevUIBundle" in line and "LogArchiveDiff:" in line for line in comparison.splitlines()),
          "Alternate saver compared different bundle bytes")
    check(source_hash == hashlib.sha256(asset.read_bytes()).digest(), "Cook modified the source asset")
    print("11 cook regressions passed in", root)


if __name__ == "__main__":
    main()
