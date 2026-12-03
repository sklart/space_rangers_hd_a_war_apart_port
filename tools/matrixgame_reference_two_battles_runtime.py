"""Run consecutive natural Gov/FRun battles in one Windows process and campaign."""
import argparse,hashlib,json,os,re,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];BASE=ROOT/'build/matrixgame/windows-reference-rebuild-20261123'
def sha(path):
 with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def read_resource_samples(log, battles=2):
 samples=[json.loads(line.split(' ',1)[1]) for line in log.splitlines() if line.startswith('BATTLE_RESOURCES ')]
 expected=[(index,phase) for index in range(1,battles+1) for phase in ('campaign_before','battle_ready','campaign_after')]
 expected.append((0,'shutdown'))
 if [(row['battle'],row['phase']) for row in samples]!=expected:
  raise RuntimeError('missing or out-of-order battle resource checkpoints')
 series_fields=('staging_buffer_bytes','campaign_planets','campaign_rangers','campaign_scripts')
 if battles>2 and any(field not in row for row in samples for field in series_fields):
  raise RuntimeError('extended battle series is missing staging or campaign object measurements')
 for row in samples:
  if row['playing_streams']>row['audio_streams'] or row['loaded_cache_textures']>row['cache_entries']:
   raise RuntimeError('inconsistent counts at a battle resource checkpoint')
 for first in range(0,3*battles,3):
  before,ready,after=samples[first:first+3]
  if not ready['loaded_cache_textures'] or not ready['audio_device_open']:
   raise RuntimeError('battle resource sample does not observe a live graphics cache and audio device')
  if any(after.get(key,0)!=before.get(key,0) for key in ('cache_entries','loaded_cache_textures','skin_leases','device_state_leases','staging_buffer_bytes')):
   raise RuntimeError('a battle retained graphics resources after returning to the government screen')
 released=('cache_entries','loaded_cache_textures','skin_leases','device_state_leases','audio_device_open',
           'prepared_effects','active_voices','audio_streams','playing_streams','staging_buffer_bytes',
           'campaign_planets','campaign_rangers','campaign_scripts')
 if any(samples[-1].get(field,0) for field in released):
  raise RuntimeError('graphics or audio resources remained after the campaign shut down')
 return samples

def main():
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--output',type=Path,default=BASE/'gov-frun-two-runtime-1')
 parser.add_argument('--binary',type=Path,default=BASE/'gov-frun-two-link/gov-frun-two.exe')
 parser.add_argument('--game-root',type=Path,default=ROOT/'windows/Space Rangers HD A War Apart')
 parser.add_argument('--fixture',type=Path,default=BASE/'gov-frun-runtime-1/native-input')
 parser.add_argument('--battles',type=int,choices=range(2,6),default=2)
 parser.add_argument('--timeout',type=int,default=600,help='Wall-clock limit for all battles in seconds')
 parser.add_argument('--require-pad-checks',action='store_true',
                     help='Require the gamepad and touch scenario checks in every battle')
 parser.add_argument('--require-turret-check',action='store_true',
                     help='Require real turret placement and resource deduction in every battle')
 parser.add_argument('--require-resource-checks',action='store_true',
                     help='Require before, during and after resource snapshots for every battle and final cleanup')
 parser.add_argument('--inspect-windows-heaps',action='store_true',
                     help='Measure Windows heap busy and committed bytes at each resource checkpoint')
 args=parser.parse_args();out=args.output.resolve()
 if (ROOT/'build').resolve() not in out.parents or args.timeout<1:parser.error('use a new directory under build and positive timeout')
 if args.inspect_windows_heaps:args.require_resource_checks=True
 if out.exists():raise RuntimeError('runtime output already exists')
 out.mkdir(parents=True);result={'status':'INCOMPLETE','requested_battles':args.battles,
                                'scope':'original Windows D3D9 Gov/FRun battles in one campaign; hardware and UI autosave not exercised'}
 try:
  fixture=args.fixture.resolve();output=out/'output';output.mkdir()
  files=[fixture/'CFG/robots/data.txt',fixture/'CFG/robots/iface.txt',fixture/'DATA/robots.pkg']
  missing=[path for path in files if not path.is_file()]
  if missing:raise FileNotFoundError(f'missing battle inputs: {missing}')
  before={str(p):sha(p) for p in files}
  binary=args.binary.resolve(strict=True)
  env=dict(os.environ,SDL_AUDIODRIVER='dummy',SDL_VIDEODRIVER='windows',SRHD_TEST_BATTLE_COUNT=str(args.battles))
  env.pop('SRHD_TEST_WINDOWS_HEAPS',None)
  env.pop('SRHD_TEST_TURRET_PLACEMENT',None)
  if args.require_turret_check:env['SRHD_TEST_TURRET_PLACEMENT']='1'
  if args.inspect_windows_heaps:env['SRHD_TEST_WINDOWS_HEAPS']='1'
  env['PATH']=str(BASE/'deps/sdl2/SDL2-2.30.11/lib/x64')+';'+str(BASE/'deps/d3dx/build/native/release/bin/x64')+';'+env.get('PATH','')
  command=[str(binary),str(output),str(args.game_root.resolve()),str(fixture)]
  result.update(command=command,binary_sha256=sha(binary),fixture_sha256=before)
  print(f'{args.battles}-battle runtime started; see runtime.log',flush=True)
  with (out/'runtime.log').open('w',encoding='utf8') as log:
   process=subprocess.run(command,cwd=out,env=env,stdout=log,stderr=subprocess.STDOUT,timeout=args.timeout)
  result['exit']=process.returncode;print('runtime exit',process.returncode,flush=True)
  if process.returncode:raise RuntimeError('reference process failed; see runtime.log')
  log=(out/'runtime.log').read_text(encoding='utf8',errors='replace')
  checkpoints=re.findall(r'GOV_FRUN battle_index=(\d+) (begin|completed)',log)
  if checkpoints!=[(str(index),phase) for index in range(1,args.battles+1) for phase in ('begin','completed')]:
   raise RuntimeError(f'unexpected battle order: {checkpoints}')
  outcomes=re.findall(r'GOV_FRUN actual_outcome=(\d+) original_Gov_history=PASS actual_statistics=PASS',log)
  if len(outcomes)!=args.battles or log.count('CALLER_LEASE natural_return_window_owned=PASS battle_lease_released=PASS')!=args.battles:
   raise RuntimeError('missing statistics or caller ownership after one of the battles')
  if 'original_campaign_UI_script_host_cleanup=PASS' not in log or 'device/timer leases empty' not in log:
   raise RuntimeError('campaign or presentation cleanup did not complete')
  if args.require_turret_check:
   if log.count('BATTLE_PAD turret_placement_and_cost=PASS')!=args.battles:
    raise RuntimeError('missing turret placement or resource evidence in one of the battles')
   result['turret_placement_verified']=True
  if args.require_resource_checks:
   result['resource_samples']=read_resource_samples(log,args.battles)
   result['battle_resource_cleanup_verified']=True
   if args.inspect_windows_heaps:
    if not all(row.get('windows_heaps_observed',0)>0 for row in result['resource_samples']):
     raise RuntimeError('Windows heap diagnostics observed no heaps in at least one checkpoint')
    result['windows_heap_measurements']=True
  if args.require_pad_checks:
   markers=('initial_dialog_confirmed_without_gameplay_click', 'menu_resume_and_right_stick_camera_movement',
            'direct_robot_movement_turn_aim_fire_and_exit',
            'squad_selection_and_move_order',
            'pending_order_canceled', 'squad_attack_order', 'robot_cycle_and_camera_center',
            'base_selection_and_construction', 'minimap_zoom_camera_and_move_order',
            'outcome_and_statistics_confirmed_without_held_replay')
   for marker in markers:
    if log.count(f'BATTLE_PAD {marker}=PASS')!=args.battles:
     raise RuntimeError(f'missing gamepad evidence in one of the battles: {marker}')
   for marker in ('base_tap_after_ui_focus', 'minimap_tap_without_intermediate_tick'):
    if log.count(f'BATTLE_TOUCH {marker}=PASS')!=args.battles:
     raise RuntimeError(f'missing touch evidence in one of the battles: {marker}')
   result['battle_pad_verified']=True
   result['battle_touch_verified']=True
  if any(sha(Path(path))!=digest for path,digest in before.items()):
   raise RuntimeError('battle fixture changed during runtime')
  result.update(completed_battles=args.battles,outcomes=list(map(int,outcomes)),
                campaign_cleanup=True,fixture_unchanged=True)
  result['status']=f'PASS; {args.battles} natural Windows D3D9 Gov/FRun battles in one process; Switch NOT RUN'
 finally:(out/'result.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
if __name__=='__main__':main()
