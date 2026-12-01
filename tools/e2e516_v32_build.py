"""Build the Switch test ELF against a copied v31 Rangers object archive."""
from pathlib import Path
import hashlib
import argparse
import json
import os
import shutil
import subprocess
import zipfile

from e2e516_menu_shortcuts import apply as menu
from e2e516_switch_settings import apply as settings
from matrixgame_campaign_caller_overrides import apply as caller
from matrixgame_campaign_exception_overrides import apply as recovery
from matrixgame_legacy_wav_sdk_dependency import members
from matrixgame_windows_host_env import CMAKE


ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/matrixgame/integrated-app-20261123"
FROZEN = ROOT / "build/matrixgame/e2e516-battle-loading-20261128/liboriginal-rangers-host-battle-loading.a"
PORT = ROOT / "port/switch/build/e2e-game-perf515"


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--version", type=int, choices=range(32,64), default=32)
    parser.add_argument("--date", default="20261130")
    args=parser.parse_args()
    if len(args.date)!=8 or not args.date.isascii() or not args.date.isdecimal():
        parser.error("--date must use YYYYMMDD")
    version=args.version
    name=f"srhd-v{version}"
    work=ROOT / f"build/matrixgame/e2e516-v{version}-{args.date}"
    work.mkdir()
    env = dict(os.environ, DEVKITPRO="C:/devkitPro")

    def run(label, *command):
        with (work / f"{label}.log").open("w", encoding="utf-8") as log:
            subprocess.run(list(map(str, command)), cwd=ROOT, env=env, stdout=log,
                           stderr=subprocess.STDOUT, check=True)
        print(label, flush=True)

    source_zip = ROOT / "build/e2e516/hardware-e2e516-03651ce.zip"
    with zipfile.ZipFile(source_zip) as z:
        mapping = json.loads(z.read("effective-source-map.json"))
        expected = json.loads(z.read("source-sha256.json"))
    flags = json.loads((PORT / "compile-flags.txt").read_text(encoding="utf-8"))
    archive = work / FROZEN.name
    frozen_hash = sha(FROZEN)
    shutil.copyfile(FROZEN, archive)
    before = members(FROZEN)
    objects = []
    for filename in ("Robot.cpp", "fMainForm.cpp", "fGameMenu.cpp", "fCfgSettings.cpp"):
        relative = mapping["upstream/cpp/src/" + filename]
        source = ROOT / relative
        assert sha(source) == expected[relative], source
        text = source.read_text(encoding="utf-8")
        text = (caller(filename, recovery(filename, text)) if filename == "Robot.cpp" else
                settings(text) if filename == "fCfgSettings.cpp" else menu(filename, text))
        patched = work / filename
        patched.write_text(text, encoding="utf-8")
        obj = patched.with_suffix(".o")
        run(patched.stem, flags["compiler"], *flags["flags"], "-c", patched, "-o", obj)
        objects.append(obj)
    run("archive", "C:/devkitPro/devkitA64/bin/aarch64-none-elf-ar.exe", "rs", archive, *objects)
    after = members(archive)
    changed = sorted(name for name in before if before[name] != after[name])
    assert before.keys() == after.keys() and changed == sorted(obj.name for obj in objects)
    assert sha(FROZEN) == frozen_hash
    assert not (BUILD / (name + ".elf")).exists()
    run("configure", CMAKE, "-S", ROOT / "port/matrixgame/native-engine", "-B", BUILD,
        "-DMATRIXGAME_INTEGRATED_E2E516_STARTUP=ON", "-DMATRIXGAME_INTEGRATED_ISOLATED_TEST=ON",
        "-DMATRIXGAME_INTEGRATED_OPTIMIZATION_AB=OFF", "-DMATRIXGAME_INTEGRATED_OPTIMIZATION_PRESET=0",
        "-DMATRIXGAME_INTEGRATED_BATTLE_AB=ON", "-DMATRIXGAME_INTEGRATED_OUTPUT_NAME=" + name,
        "-DBRIDGE_RANGERS_HOST_ARCHIVE=" + str(archive))
    run("sdk-build", CMAKE, "--build", BUILD, "--target", "matrixgame-integrated-app", "-j", "5")
    (work / "build.json").write_text(json.dumps(
        {"changed_archive_members": changed, "baseline_archive_sha256": frozen_hash,
         "archive_sha256": sha(archive), "elf_sha256": sha(BUILD / (name + ".elf"))}, indent=2) + "\n")


if __name__ == "__main__":
    main()
