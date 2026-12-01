"""Verify and package the integrated Switch executable."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import tempfile

from build import ROOT, digest
from matrixgame_diagnostic_package import verify_nro
from matrixgame_integrated_package import call, linked_archives


def package(metadata_path: Path, output: Path) -> None:
    metadata_path, output = metadata_path.resolve(), output.resolve()
    build_root = (ROOT / "build").resolve()
    dist = (ROOT / "dist").resolve()
    if not metadata_path.is_relative_to(build_root) or not any(
        output != root and output.is_relative_to(root) for root in (build_root, dist)
    ):
        raise ValueError("use repository build inputs and a dedicated build or dist output")
    if output.exists():
        raise FileExistsError(output)
    metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
    elf = Path(metadata["elf"]).resolve()
    if elf.parent != metadata_path.parent / "engine" or digest(elf) != metadata["elf_sha256"]:
        raise ValueError("ELF differs from the verified source build")
    report = Path(metadata["rangers_report"])
    if digest(report) != metadata["rangers_report_sha256"]:
        raise ValueError("Rangers source report differs from the linked build")
    version = metadata["version"]
    if not re.fullmatch(r"[A-Za-z0-9._-]{1,15}", version):
        raise ValueError("invalid application version")
    if output.is_relative_to(dist) and metadata["profile"] != "release":
        raise ValueError("diagnostic packages belong under build")

    sdk = Path(metadata["sdk"])
    suffix = ".exe" if os.name == "nt" else ""
    def compiler_tool(name):
        return sdk / "devkitA64/bin" / ("aarch64-none-elf-" + name + suffix)

    notes = call([compiler_tool("readelf"), "-nWhS", elf])
    build_id = re.search(r"Build ID:\s*([0-9a-f]+)", notes, re.I)
    if not build_id or "AArch64" not in notes or call([compiler_tool("nm"), "--undefined-only", elf]).strip():
        raise ValueError("integrated ELF architecture, build ID or symbol check failed")
    note = re.search(r"\.note\.gnu\.build-id\s+NOTE\s+([0-9a-f]+)", notes, re.I)
    symbols = call([compiler_tool("nm"), "--defined-only", elf])
    launch_id = re.search(r"^([0-9a-f]+)\s+\w\s+__srhd_build_id$", symbols, re.I | re.M)
    if not note or not launch_id or int(note.group(1), 16) != int(launch_id.group(1), 16):
        raise ValueError("application launch log does not reference the ELF build ID")
    entry = call([compiler_tool("objdump"), "-d", "--disassemble=main", elf])
    runtime = re.search(r"^\w+\s+[Tt]\s+(\S*RunOriginalGame[^\s]*)$", symbols, re.M)
    if not runtime or runtime.group(1) not in entry:
        raise ValueError("Switch application does not reach its original game runtime")
    path = call([compiler_tool("objdump"), "-d", "--disassemble=" + runtime.group(1), elf])
    if "_ZN7Rangers11ProgramMainEv" not in path:
        raise ValueError("original game runtime does not call Rangers::ProgramMain")
    game = call([compiler_tool("objdump"), "-d", "--disassemble=_ZN7Rangers11ProgramMainEv", elf])
    if "__wrap__ZN5Robot22InitializeRobotRuntimeEv" not in game:
        raise ValueError("native Robot installation not reached from Rangers::ProgramMain")
    dependencies = linked_archives(elf, sdk, suffix)
    if dependencies["unresolved_library_flags"]:
        raise ValueError("unresolved explicit libraries: " + ", ".join(dependencies["unresolved_library_flags"]))

    icon = ROOT / "port/switch/assets/icon.jpg"
    title = "Space Rangers HD"
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="package-", dir=output.parent) as temp:
        staging = Path(temp) / "switch"
        staging.mkdir()
        nacp = Path(temp) / "control.nacp"
        nro = staging / f"{title}.nro"
        elf_output = staging / f"{title}.elf"
        shutil.copyfile(elf, elf_output)
        if digest(elf_output) != metadata["elf_sha256"]:
            raise ValueError("ELF changed while staging package inputs")
        call([sdk / "tools/bin" / ("nacptool" + suffix), "--create", title, "SRHD AWA port", version, nacp])
        call([sdk / "tools/bin" / ("elf2nro" + suffix), elf_output, nro, "--icon=" + str(icon), "--nacp=" + str(nacp)])
        nacp_bytes = nacp.read_bytes()
        if nacp_bytes[0x3060:0x3070].split(b"\0", 1)[0] != version.encode("ascii"):
            raise ValueError("unexpected NACP display version")
        nro_bytes = nro.read_bytes()
        validation = verify_nro(nro_bytes, icon.read_bytes(), nacp_bytes, title)
        build_id_bytes = bytes.fromhex(build_id.group(1))
        note_offset = int(note.group(1), 16)
        if (len(build_id_bytes) != 20 or nro_bytes[0x40:0x54] != build_id_bytes or
                nro_bytes[note_offset + 16:note_offset + 36] != build_id_bytes):
            raise ValueError("NRO does not contain the matching runtime build ID")
        manifest = {
            **metadata, "build_id": build_id.group(1), "hardware": "HARDWARE PENDING",
            "nro_sha256": digest(nro), "icon_sha256": digest(icon), "nacp_sha256": digest(nacp),
            "nro_validation": validation, "link_dependencies": dependencies,
        }
        (staging / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        log_directory = "logs/" if metadata["profile"] == "release" else "profiles/testing/logs/"
        (staging / "README.txt").write_text(
            f"{title} {version}\nBuild ID {build_id.group(1)}\n\n"
            "HARDWARE PENDING\n"
            "Запуск через homebrew menu в режиме приложения.\n"
            "Ресурсы игры ожидаются в sdmc:/switch/space-rangers-hd-a-war-apart/game/.\n"
            f"Журналы записываются в {log_directory} относительно каталога порта.\n",
            encoding="utf-8",
        )
        (staging / "SHA256SUMS.txt").write_text(
            "".join(f"{digest(path)}  {path.name}\n" for path in sorted(staging.iterdir())),
            encoding="utf-8",
        )
        staging.rename(output)
    print(output / nro.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("switch",), default="switch")
    parser.add_argument("--build", type=Path, default=ROOT / "build/switch/release/source-build.json")
    parser.add_argument("--output", type=Path, default=ROOT / "dist/switch")
    args = parser.parse_args()
    package(args.build, args.output)
