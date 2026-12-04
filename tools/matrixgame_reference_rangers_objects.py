"""Compile original Rangers and portable services for a new MSVC reference."""
import argparse,concurrent.futures,hashlib,json,subprocess
from pathlib import Path
from runtime_compat_overrides import prepare_runtime_overlay
from staged_game_data_cleanup import apply as dat_cleanup
from matrixgame_windows_host_env import environment,compiler
from source_patches import write_changed
ROOT=Path(__file__).resolve().parents[1];BASE=ROOT/'build/matrixgame/windows-reference-rebuild-20261123'
def sha(path):
 with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def main():
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--output',type=Path,default=BASE/'rangers-windows-2')
 source=parser.add_mutually_exclusive_group()
 source.add_argument('--host-report',type=Path)
 source.add_argument('--source-plan',type=Path,help='verified product source plan without a Linux build')
 parser.add_argument('--deps-root',type=Path,default=BASE)
 parser.add_argument('--matrixlib-source',type=Path,default=BASE/'native-windows/core/source')
 parser.add_argument('--jobs',type=int,default=4)
 args=parser.parse_args();out=args.output.resolve()
 if (ROOT/'build').resolve() not in out.parents or args.jobs<1:parser.error('use a new directory under build and positive jobs')
 if args.source_plan and args.jobs>2:parser.error('the Windows host uses at most two compile jobs')
 if out.exists() and not args.source_plan:raise RuntimeError('Rangers reference output already exists')
 out.mkdir(parents=True,exist_ok=True);env=environment(out);env['VSLANG']='1033';result={'status':'INCOMPLETE','compiled':[],'failures':[]}
 try:
  source_root=out/'source';source_root.mkdir(exist_ok=True)
  upstream=ROOT/'upstream/cpp/src'
  report_path=args.source_plan or args.host_report or ROOT/'port/switch/build/e2e5-host-game/reproducible/report.json'
  report=json.loads(report_path.read_text(encoding='utf8'))
  if args.source_plan or args.host_report:
   if report.get('target')!='host' or not report.get('source_preparation'):
    raise ValueError('host report must describe a checked product source build')
   result['host_report_sha256']=sha(report_path)
   source_dirs=report.get('source_directories')
   if source_dirs:
    overlay=(ROOT/source_dirs['rangers']).resolve()
    runtime_source=(ROOT/source_dirs['runtime']).resolve()
    if not all(path.is_relative_to(ROOT/'build') and path.is_dir() for path in (overlay,runtime_source)):
     raise ValueError('host source overlays must be under the repository build directory')
   else:
    overlay=report_path.resolve().parent/'rangers/source-overlay'
    runtime_source=report_path.resolve().parent/'rangers/runtime-preparation/source'
   product_header=runtime_source/'windows.hpp'
  else:
   overlay=ROOT/'port/switch/build/e2e5-host-game/reproducible/source-overlay'
   product_header=None
  headers={path.relative_to(tree):path for tree in (upstream,overlay) for path in tree.rglob('*.hpp')}
  for name,path in headers.items():write_changed(source_root/name,path.read_bytes())
  runtime=out/'runtime-overlay'
  if product_header and sha(product_header)!=report['source_preparation']['runtime']['files']['windows.hpp']:
   raise ValueError('host runtime header changed')
  prepare_runtime_overlay(ROOT/'upstream/cpp/runtime',runtime,portable_windows_host=True,product_windows_header=product_header)
  for path in runtime.glob('*.hpp'):write_changed(source_root/path.name,path.read_bytes())
  deps=args.deps_root.resolve();image=deps/'image-libs';image_source=deps/'source-deps-retry';audio=deps/'audio-libs/prefix'
  sdl=deps/'deps/sdl2/SDL2-2.30.11';jpeg=deps/'source-deps/libjpeg-turbo-3.1.0/src'
  for path in (sdl/'include').glob('*.h'):write_changed(out/'SDL2'/path.name,path.read_bytes())
  includes=[source_root,runtime,ROOT/'port/switch/platform',ROOT/'upstream/okgf/include',out,sdl/'include',audio/'include',
      image_source/'libpng-1.6.48',image/'png',jpeg,image/'jpeg',image_source/'zlib-1.3.2',image/'zlib',
      ROOT/'port/matrixgame/native',ROOT/'port/matrixgame/native-core',args.matrixlib_source.resolve(),ROOT/'port/matrixgame/native-engine']
  flags=['/nologo','/std:c++20','/EHsc','/utf-8','/MT','/O2','/UNDEBUG','/DNOMINMAX','/D_CRT_SECURE_NO_WARNINGS','/DSDL_MAIN_HANDLED']
  defines = report['defines'] if args.source_plan else [v[2:] for v in report['compile_flags'] if v.startswith('-D')]
  flags += ['/D'+value for value in defines]
  flags += ['/I'+str(p) for p in includes]
  units=[];source_hashes={}
  planned_units=report['units'] if args.source_plan else report['compiled_units']
  for unit in planned_units:
   if unit['original']=='tools/host_game_main.cpp' and not args.source_plan:continue
   original=unit['original'];source=ROOT/unit['effective'].replace('\\','/')
   assert source.is_file(),source;source_hashes[unit['effective']]=sha(source)
   if args.host_report and source_hashes[unit['effective']]!=report['compiled_sources_sha256'][unit['effective']]:
    raise ValueError(f'host source changed: {unit["effective"]}')
   if args.source_plan and source_hashes[unit['effective']]!=unit['sha256']:
    raise ValueError(f'prepared source changed: {unit["effective"]}')
   category='original' if original.startswith('upstream/') else 'platform'
   if category=='original':
    if source.name=='runtime.cpp':source=runtime/'runtime.cpp'
    content=source.read_text(encoding='utf8').replace('__attribute__((noinline))','__declspec(noinline)')
    if args.source_plan and source.name=='Robot.cpp':
     install='            if (GR_Main::DirectXVersion >= 0x00090000) {'
     windowed='                if (GR_Main::Direct3DPresentParameters.Windowed) {'
     if content.count(install)!=1 or content.count(windowed)!=1:
      raise ValueError('Windows Robot runtime integration anchors changed')
     content='namespace srhd_awa::hostview { bool InstallWindowsMatrixGame(); }\n'+content.replace(
         install,'            if (srhd_awa::hostview::InstallWindowsMatrixGame()) return;\n'+install
     ).replace(windowed,'                if (native_caller || GR_Main::Direct3DPresentParameters.Windowed) {')
    if args.source_plan and source.name=='fGov.cpp':
     before_snapshot='                if (!GlobalsV::MemorySnapshotActive) {\n                    aSaveLoad::SaveGameToMemorySnapshot();'
     observe_before_snapshot=('                if (!GlobalsV::MemorySnapshotActive) {\n'
                              '                    srhd_awa::hostview::ObserveWindowsGovernmentBattleStart();\n'
                              '                    aSaveLoad::SaveGameToMemorySnapshot();')
     after_result='            Stage = 26;\n            if (PendingTransition == 0) {'
     if content.count(before_snapshot)!=1 or content.count(after_result)!=1:
      raise ValueError('Windows government battle observation anchors changed')
     content=('namespace srhd_awa::hostview { void ObserveWindowsGovernmentBattleStart() noexcept; '
              'void ObserveWindowsGovernmentBattle(int) noexcept; }\n')+content.replace(
         before_snapshot,observe_before_snapshot).replace(
         after_result,'            srhd_awa::hostview::ObserveWindowsGovernmentBattle(PendingTransition);\n'+after_result)
    if source.name in ('EC_BlockPar.cpp','EC_Data.cpp') and 'resource_scope' not in content:content=dat_cleanup(content,source.name)
    dest=source_root/source.name;write_changed(dest,content.encode('utf8'));source=dest
   units.append((source,out/'objects'/category/(Path(original).stem+'.obj')))
  for name in ('rangers_bridge.cpp','engine_callbacks.cpp','rangers_host_callbacks.cpp','rangers_audio_session.cpp',
               'rangers_music_session.cpp','rangers_data_session.cpp','rangers_host_session.cpp','rangers_script_session.cpp',
               'rangers_world_shutdown.cpp','rangers_global_ui_session.cpp','rangers_ui_context.cpp','rangers_achievement_session.cpp',
               'rangers_campaign_session.cpp'):
   units.append((ROOT/'port/matrixgame/native'/name,out/'objects/native'/(Path(name).stem+'.obj')))
  result['flags']=flags;result['effective_inputs_sha256']=source_hashes
  if args.source_plan:
   result['source_plan_sha256']=sha(report_path)
   result['compiled_sources_sha256']={str(path.relative_to(ROOT)):sha(path) for path,_ in units}
  tool=compiler(env)
  compile_identity=hashlib.sha256(json.dumps([
      sha(tool),env.get('INCLUDE'),env.get('CL'),env.get('_CL_'),flags,
      sorted(path.relative_to(source_root).as_posix() for path in source_root.rglob('*.hpp'))
  ]).encode()).hexdigest() if args.source_plan else None
  try:
   previous={item['object']:item for item in json.loads((out/'result.json').read_bytes())['compiled']}
  except (FileNotFoundError,KeyError,json.JSONDecodeError):
   previous={}
  def compile_one(unit):
   source,obj=unit
   key=str(obj.relative_to(ROOT))
   old=previous.get(key,{})
   deps_file=obj.with_suffix('.json')
   if (compile_identity and old.get('compile_identity')==compile_identity
       and obj.is_file() and sha(obj)==old.get('sha256') and old.get('dependencies')
       and all(Path(name).is_file() and Path(name).stat().st_mtime_ns==stamp
               for name,stamp in old['dependencies'].items())):
    return {**old,'reused':True}
   obj.parent.mkdir(parents=True,exist_ok=True)
   cmd=[str(tool),*flags,'/c',str(source),'/Fo'+str(obj)]
   if compile_identity:
    deps_file.unlink(missing_ok=True)
    cmd+=['/sourceDependencies',str(deps_file)]
   p=subprocess.run(cmd,cwd=ROOT,env=env,capture_output=True,text=True,encoding='utf8',errors='replace')
   log=out/'logs'/obj.parent.name/(obj.stem+'.log');log.parent.mkdir(parents=True,exist_ok=True);log.write_text(p.stdout+p.stderr,encoding='utf8')
   item={'source':str(source.relative_to(ROOT)),'object':key,'exit':p.returncode,'log':str(log.relative_to(ROOT))}
   if p.returncode==0:
    item['sha256']=sha(obj)
    if compile_identity:
     data=json.loads(deps_file.read_text(encoding='utf-8-sig'))['Data']
     if not Path(data['Source']).samefile(source):
      raise ValueError(f'MSVC compiled a different source: {source}')
     item.update(compile_identity=compile_identity,reused=False,dependencies={
         str(Path(name)):Path(name).stat().st_mtime_ns for name in [data['Source'],*data['Includes']]})
   return item
  with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
   for index,item in enumerate(pool.map(compile_one,units),1):
    result['compiled'].append(item)
    if item['exit']:result['failures'].append(item);print('FAILED',item['source'],flush=True)
    if index%25==0:print('compiled',index,'/',len(units),'failures',len(result['failures']),flush=True)
  if result['failures']:raise RuntimeError('one or more translation units failed')
  result['status']='PASS; MSVC Rangers objects only; link and runtime NOT RUN'
 finally:(out/'result.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
if __name__=='__main__':main()
