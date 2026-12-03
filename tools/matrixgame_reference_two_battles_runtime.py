"""Run two natural Gov/FRun battles using one Windows process and campaign."""
import argparse,hashlib,json,os,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];BASE=ROOT/'build/matrixgame/windows-reference-rebuild-20261123'
def sha(path):
 with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def main():
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--output',type=Path,default=BASE/'gov-frun-two-runtime-1')
 parser.add_argument('--binary',type=Path,default=BASE/'gov-frun-two-link/gov-frun-two.exe')
 parser.add_argument('--game-root',type=Path,default=ROOT/'windows/Space Rangers HD A War Apart')
 parser.add_argument('--fixture',type=Path,default=BASE/'gov-frun-runtime-1/native-input')
 parser.add_argument('--timeout',type=int,default=300)
 parser.add_argument('--require-pad-checks',action='store_true',
                     help='Require gamepad dialogue, pause and camera evidence from both battles')
 args=parser.parse_args();out=args.output.resolve()
 if (ROOT/'build').resolve() not in out.parents or args.timeout<1:parser.error('use a new directory under build and positive timeout')
 if out.exists():raise RuntimeError('runtime output already exists')
 out.mkdir(parents=True);result={'status':'INCOMPLETE','scope':'two original Windows D3D9 Gov/FRun battles in one campaign; no Switch or UI autosave handler'}
 try:
  fixture=args.fixture.resolve();output=out/'output';output.mkdir()
  files=[fixture/'CFG/robots/data.txt',fixture/'CFG/robots/iface.txt',fixture/'DATA/robots.pkg']
  missing=[path for path in files if not path.is_file()]
  if missing:raise FileNotFoundError(f'missing battle inputs: {missing}')
  before={str(p):sha(p) for p in files}
  binary=args.binary.resolve(strict=True)
  env=dict(os.environ,SDL_AUDIODRIVER='dummy',SDL_VIDEODRIVER='windows')
  env['PATH']=str(BASE/'deps/sdl2/SDL2-2.30.11/lib/x64')+';'+str(BASE/'deps/d3dx/build/native/release/bin/x64')+';'+env.get('PATH','')
  command=[str(binary),str(output),str(args.game_root.resolve()),str(fixture)]
  result.update(command=command,binary_sha256=sha(binary),fixture_sha256=before)
  print('two-battle runtime started; see runtime.log',flush=True)
  with (out/'runtime.log').open('w',encoding='utf8') as log:
   process=subprocess.run(command,cwd=out,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=args.timeout)
  result['exit']=process.returncode;print('runtime exit',process.returncode,flush=True)
  if process.returncode:raise RuntimeError('reference process failed; see runtime.log')
  log=(out/'runtime.log').read_text(encoding='utf8',errors='replace')
  checkpoints=re.findall(r'GOV_FRUN battle_index=(\d+) (begin|completed)',log)
  if checkpoints!=[('1','begin'),('1','completed'),('2','begin'),('2','completed')]:
   raise RuntimeError(f'unexpected battle order: {checkpoints}')
  outcomes=re.findall(r'GOV_FRUN actual_outcome=(\d+) original_Gov_history=PASS actual_statistics=PASS',log)
  if len(outcomes)!=2 or log.count('CALLER_LEASE natural_return_window_owned=PASS battle_lease_released=PASS')!=2:
   raise RuntimeError('missing statistics or caller ownership after one of the battles')
  if 'original_campaign_UI_script_host_cleanup=PASS' not in log or 'device/timer leases empty' not in log:
   raise RuntimeError('campaign or presentation cleanup did not complete')
  if args.require_pad_checks:
   markers=('initial_dialog_confirmed_without_gameplay_click', 'menu_resume_and_right_stick_camera_movement',
            'direct_robot_movement_turn_aim_fire_and_exit',
            'outcome_and_statistics_confirmed_without_held_replay')
   for marker in markers:
    if log.count(f'BATTLE_PAD {marker}=PASS')!=2:
     raise RuntimeError(f'missing gamepad evidence in one of the battles: {marker}')
   result['battle_pad_verified']=True
  if any(sha(Path(path))!=digest for path,digest in before.items()):
   raise RuntimeError('battle fixture changed during runtime')
  result.update(completed_battles=2,outcomes=list(map(int,outcomes)),
                campaign_cleanup=True,fixture_unchanged=True)
  result['status']='PASS; two natural Windows D3D9 Gov/FRun battles in one process; Switch NOT RUN'
 finally:(out/'result.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
if __name__=='__main__':main()
