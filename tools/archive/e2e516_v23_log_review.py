import hashlib,re,statistics,subprocess
from pathlib import Path
p=Path(r'D:\Download\Telegram Desktop\integrated-e2e516-test-v23.7z');print('sha256',hashlib.sha256(p.read_bytes()).hexdigest())
for name in ('logs/stdout.log','logs/stderr.log','config/########.log'):
 s=subprocess.check_output(['tar','-xOf',str(p),'integrated-e2e516-test-v23/'+name]).decode('utf-8','replace');lines=s.splitlines()
 print(name,'lines',len(lines));gpu=[x for x in lines if '[MATRIX_GPU]' in x]
 if gpu:
  ds=[{k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',x)} for x in gpu];fps=[x['frames']*1000/x['window_ms'] for x in ds if x.get('window_ms')]
  print('windows',len(ds),'fps_min_median_max',round(min(fps),2),round(statistics.median(fps),2),round(max(fps),2),'draws',sum(x['draws'] for x in ds),'drains',sum(x['drains'] for x in ds));print('\n'.join(gpu[-3:]))
 matches=[x for x in lines if re.search(r'exception|fatal|crash|error|conflict|fail|planetary battle|game shutdown|ProgramMain',x,re.I) and '[MATRIX_GPU]' not in x]
 print('matches',len(matches));print('\n'.join(matches[-12:]));print('last', '\n'.join(lines[-4:]))
