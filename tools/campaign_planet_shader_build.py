"""Compile the campaign planet compute shader and embed its checked DKSH."""
import argparse
import hashlib
import json
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('--sdk', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
source = ROOT / 'port/matrixgame/deko/campaign_planet.comp.glsl'
output = args.output / 'campaign_planet.comp.dksh'
compiler = args.sdk / 'tools/bin/uam'
if not compiler.exists():
    compiler = compiler.with_suffix('.exe')
command = [str(compiler), '-s', 'comp', '-o', str(output), str(source)]
subprocess.run(command, check=True)
data = output.read_bytes()
magic, head, control, code, program, count = struct.unpack_from('<6I', data)
if not (magic == 0x48534b44 and 24 <= head <= program < control and code and control + code == len(data) and count == 1):
    raise ValueError('invalid campaign planet DKSH')
header = '#pragma once\n#include <array>\n#include <cstdint>\nnamespace srhd_awa::matrixgame::campaign_planet_compiled {\n'
header += f'inline constexpr std::array<std::uint8_t,{len(data)}> shader' + '{' + ','.join(map(str, data)) + '};\n}\n'
(args.output / 'campaign_planet_shader.hpp').write_text(header, encoding='utf-8')
(args.output / 'campaign-planet-shader-build.json').write_text(json.dumps({
    'command': command, 'source_sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
    'dksh_sha256': hashlib.sha256(data).hexdigest(), 'bytes': len(data)
}, indent=2) + '\n', encoding='utf-8')
