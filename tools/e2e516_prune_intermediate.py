"""Remove only selected untested intermediate NROs; keep ELF and evidence."""
from pathlib import Path
import hashlib,json
root=Path(__file__).resolve().parents[1]
dist=(root/'dist').resolve(strict=True)
versions=(8,9,10,11,12,15,16,17,18,19,20,21,22)
keep=(1,2,3,4,5,6,7,14,23,24)
def sha(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
targets=[]
for v in keep:
 p=dist/f'integrated-e2e516-test-20261124-{v}'/'srhd-integrated-test.nro'
 assert p.is_file(),f'preserved build missing: {p}'
for v in versions:
 directory=dist/f'integrated-e2e516-test-20261124-{v}'
 assert not directory.is_symlink() and directory.resolve(strict=True).parent==dist
 p=directory/'srhd-integrated-test.nro'
 assert not p.is_symlink() and p.is_file() and p.resolve(strict=True).parent==directory.resolve()
 manifest=json.loads((directory/'manifest.json').read_text(encoding='utf-8'))
 digest=sha(p);assert digest==manifest['nro_sha256'],f'hash mismatch: {p}'
 targets.append((v,p,digest,p.stat().st_size))
report=root/'reports/e2e516-intermediate-cleanup-20261124.ru.md'
if report.exists():raise RuntimeError('cleanup report exists; preserve evidence')
lines=['# Удаление промежуточных NRO', '', 'Удаляются только перечисленные NRO из dist; ELF, manifest, README, журналы, отчёты и проверенные/текущие сборки сохраняются.', '', '| Версия | SHA-256 | Байты | Статус |','| --- | --- | ---: | --- |']
done=set()
def write():
 rows=[f'| v{v} | `{h}` | {size} | {"удалён" if v in done else "ожидает"} |' for v,p,h,size in targets]
 report.write_text('\n'.join(lines+rows)+'\n',encoding='utf-8')
write()
for v,p,h,size in targets:
 p.unlink();done.add(v);write();print('removed',v,size,flush=True)
print('removed_files',len(done),'bytes',sum(size for v,p,h,size in targets if v in done))
