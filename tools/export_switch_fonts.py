"""Export the original MatrixGame font assets using the Windows D3DX oracles."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

from matrixgame_windows_host_env import compiler, environment


ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT / "port/matrixgame/native-engine"


def export(output: Path, d3dx: Path) -> None:
    include = d3dx / "build/native/include"
    library = d3dx / "build/native/release/lib/x86/d3dx9.lib"
    runtime = d3dx / "build/native/release/bin/x86/D3DX9_43.dll"
    rangers_font = ROOT / "upstream/matrixgame/MatrixGame/Rangers.ttf"
    for path in (include / "d3dx9core.h", library, runtime, rangers_font):
        if not path.is_file():
            raise FileNotFoundError(path)

    output.mkdir(parents=True, exist_ok=False)
    work = output / "work"
    env = environment(work, architecture="x86")
    cl = compiler(env, architecture="x86")
    shutil.copyfile(runtime, work / runtime.name)
    text = output / "text"
    text.mkdir()

    def run(name: str, *args: Path | str) -> None:
        log = work / f"{name}.log"
        with log.open("wb") as stream:
            result = subprocess.run(args, cwd=work, env=env, stdout=stream, stderr=subprocess.STDOUT)
        if result.returncode:
            raise RuntimeError(f"{name} failed with code {result.returncode}. See {log}")

    for name, oracle, implementation, assets in (
        ("debug-font", "matrixgame_native_font_windows.cpp", "native_debug_font.cpp",
         (output / "original-font.bin",)),
        ("ui-fonts", "matrixgame_text_font_export.cpp", "native_text.cpp", (rangers_font, text)),
    ):
        binary = work / f"{name}.exe"
        run(f"{name}-build", cl, "/nologo", "/utf-8", "/EHsc", "/std:c++20", "/MD", "/O2", "/UNDEBUG",
            f"/I{include}", f"/I{ENGINE}", ROOT / "tests" / oracle, ENGINE / implementation,
            f"/Fe{binary}", "/link", "d3d9.lib", "user32.lib", "gdi32.lib", library)
        run(f"{name}-runtime", binary, *assets)

    assets = [output / "original-font.bin", *(text / f"font{i}.bin" for i in range(4))]
    manifest = {
        "inputs_sha256": {str(path): hashlib.sha256(path.read_bytes()).hexdigest()
                          for path in (library, runtime, rangers_font)},
        "assets_sha256": {path.relative_to(output).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                          for path in assets},
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(output / "manifest.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--d3dx-root", type=Path, required=True, help="Extracted Microsoft.DXSDK.D3DX package")
    parser.add_argument("--output", type=Path, required=True, help="New directory for original font assets")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("The font oracles require Windows D3D9 and MSVC")
    export(args.output.resolve(), args.d3dx_root.resolve())
