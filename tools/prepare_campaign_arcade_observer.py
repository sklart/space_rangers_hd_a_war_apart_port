"""Relink the checked host with read-only observation of the original arcade timer."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--host-build', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
base = args.host_build.resolve(strict=True)
output = args.output.resolve()
if root / 'build' not in base.parents or root / 'build' not in output.parents:
    parser.error('use a checked host location and a new output directory under build/')
header = root / 'tests/campaign_arcade_observer.hpp'


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


report = json.loads((base / 'report.json').read_text(encoding='utf-8'))
assert sha(base / 'original-game-host') == report['binary_sha256']
source = root / report['source_map']['upstream/cpp/src/ab_MainForm.cpp']
assert sha(source) == report['compiled_sources_sha256'][source.relative_to(root).as_posix()]
marker = '    void TfAB::TimerTakt(GI_MessageLoop::PCallbackTimerGI Timer, std::intptr_t UserData) {'
original = source.read_text(encoding='utf-8')
assert original.count(marker) == 1
instrumented = f'#include "{header.as_posix()}"\n' + original.replace(marker, marker + '\n        e2e515_campaign_arcade::Observe(*this);')
objects = (base / 'link-objects.rsp').read_text(encoding='utf-8').splitlines()
unit_index, = (i for i, obj in enumerate(objects) if Path(obj).name == 'ab_MainForm.o')
library = base / 'okgf/libokgf.so'
compiler = report['compiler'].split()[0]
output.mkdir(parents=True, exist_ok=False)
with tempfile.TemporaryDirectory(prefix='srhd-campaign-arcade-') as name:
    stage = Path(name)
    generated = stage / source.name
    generated.write_text(instrumented, encoding='utf-8')
    unit = stage / 'ab_MainForm.o'
    subprocess.run([compiler, *report['compile_flags'], '-c', generated, '-o', unit], cwd=root, check=True)
    staged = []
    for i, obj in enumerate(objects):
        path = unit if i == unit_index else stage / f'{i:03d}.o'
        if i != unit_index:
            shutil.copyfile(obj, path)
        staged.append(str(path))
    response = stage / 'objects.rsp'
    response.write_text('\n'.join(staged) + '\n', encoding='utf-8')
    linked = stage / 'original-game-host'
    subprocess.run([compiler, '@' + str(response), '-Wl,--gc-sections', str(library),
                    '-Wl,-rpath,' + str(library.parent), '-lz', '-lpng', '-ljpeg', '-lvorbisfile',
                    '-lvorbis', '-logg', '-lSDL2', '-lm', '-pthread', '-o', linked], cwd=root, check=True)
    binary = output / linked.name
    shutil.copy2(linked, binary)
(output / 'okgf').symlink_to(base / 'okgf', target_is_directory=True)
provenance = {'base_host_binary_sha256': report['binary_sha256'], 'binary_sha256': sha(binary),
              'arcade_source_sha256': sha(source), 'observer_sha256': sha(header),
              'scope': 'original campaign arcade with read-only timer observer', 'hardware_executed': False}
(output / 'report.json').write_text(json.dumps({**report, **provenance}, indent=2) + '\n', encoding='utf-8')
print(json.dumps(provenance, indent=2))
