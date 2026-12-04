"""Re-link the preserved E608 Gov scenario against freshly rebuilt MSVC inputs."""
import argparse,hashlib,json,shutil,subprocess
from pathlib import Path
from matrixgame_windows_host_env import environment,compiler
ROOT=Path(__file__).resolve().parents[1];BASE=ROOT/'build/matrixgame/windows-reference-rebuild-20261123'
OLD=ROOT/'build/matrixgame/e2e608-ui-campaign/windows-difficulty3-economy-campaign0-winter1_1e-heavy-squad-caller-lease/1'
def sha(path):
 with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def main():
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--output',type=Path,default=BASE/'gov-frun-link-3')
 parser.add_argument('--engine',type=Path,default=BASE/'native-windows-run')
 parser.add_argument('--rangers',type=Path,default=BASE/'rangers-windows-2')
 parser.add_argument('--okgf',type=Path,default=BASE/'okgf-windows/okgf.lib')
 parser.add_argument('--deps-root',type=Path,default=BASE)
 parser.add_argument('--scenario',type=Path)
 parser.add_argument('--window-driver',type=Path)
 parser.add_argument('--campaign',action='store_true',help='link Rangers ProgramMain entry instead of Gov/FRun diagnostics')
 args=parser.parse_args();out=args.output.resolve();engine_build=args.engine.resolve();deps=args.deps_root.resolve()
 if (ROOT/'build').resolve() not in out.parents:parser.error('--output must be under build')
 if args.campaign and (args.scenario or args.window_driver):parser.error('campaign cannot use diagnostic entrypoints')
 if out.exists() and not args.campaign:raise RuntimeError('reference link output already exists')
 out.mkdir(parents=True,exist_ok=True);env=environment(out);env['VSLANG']='1033';result={'status':'INCOMPLETE','commands':[]}
 host=json.loads((args.rangers/'result.json').read_text(encoding='utf8'));assert host['status'].startswith('PASS')
 native=json.loads((engine_build/'result.json').read_text(encoding='utf8'));assert native['status'].startswith('PASS')
 def run(label,cmd):
  cmd=list(map(str,cmd));p=subprocess.run(cmd,cwd=ROOT,env=env,capture_output=True,text=True,encoding='utf8',errors='replace')
  (out/(label+'.log')).write_text(p.stdout+p.stderr,encoding='utf8');result['commands'].append({'label':label,'exit':p.returncode,'command':cmd});print(label,p.returncode,flush=True)
  if p.returncode:raise RuntimeError('see '+label+'.log')
 try:
  product=native.get('product_sources',False)
  scenario=args.scenario or (ROOT/'tests/e2e/matrixgame_campaign_repeat.cpp' if product else OLD/'campaign_frun.cpp')
  window_driver=args.window_driver or (ROOT/'tests/e2e/matrixgame_windows_reference_driver.cpp' if product else OLD/'campaign_sdk_main.cpp')
  tree=engine_build/('prepared-engine' if product else 'source')
  core=engine_build/'core'/('prepared-source' if product else 'source')
  engine=ROOT/'port/matrixgame/native-engine'
  if not args.campaign:
   (out/'hosted_map_build.hpp').write_text('inline constexpr char hosted_map_source_sha[]="'+sha(scenario)+'";\n',encoding='utf8')
  extra=[tree/'MatrixLib/3G',tree/'MatrixLib/Base',tree/'MatrixLib/Bitmap',tree/'MatrixGame/src',tree/'MatrixGame',
         tree/'MatrixGame/src/Logic',tree/'MatrixGame/src/Effects',core,deps/'deps/d3dx/build/native/include',
         ROOT/'port/matrixgame/third_party/directxmath/Inc',ROOT/'port/matrixgame/deko',out,ROOT/'tests',ROOT/'tools']
  if not product:extra.append(OLD)
  flags=['/I'+str(p) for p in extra]+host['flags']+['/DMATRIXGAME_CAMPAIGN_SQUAD=1','/DMATRIXGAME_CAMPAIGN_HEAVY_DESIGN=1',
          '/DMATRIXGAME_GOV_DIFFICULTY=3','/DMATRIXGAME_CAMPAIGN_DIFFICULTY=0']
  battle_sources=[ROOT/'tools/hostview/windows_battle_loop.cpp',tree/'MatrixGame/src/OriginalWindowsFrame.cpp']
  if args.campaign:
   sources=[ROOT/'tools/hostview/windows_campaign.cpp',ROOT/'tools/hostview/windows_battle_video.cpp',*battle_sources]
  else:
   sources=[scenario.resolve(),window_driver.resolve(),engine/'rangers_caller_presentation.cpp',tree/'MatrixGame/src/OriginalWindowsFrame.cpp',ROOT/'tests/matrixgame_rangers_reference_window.cpp']
   if product:
    sources.extend([ROOT/'tests/hostview/matrixgame_interactive.cpp',battle_sources[0]])
  result['compiled_entry_sources_sha256']={path.relative_to(ROOT).as_posix():sha(path) for path in sources}
  objects=[]
  for source in sources:
   obj=out/(source.stem+'.obj');run('compile-'+source.stem,[compiler(env),*flags,'/c',source,'/Fo'+str(obj)]);objects.append(obj)
  rc=shutil.which('rc.exe',path=env.get('PATH'));assert rc
  resource=out/'frame.rc';resource.write_text('1234 FONT "'+(ROOT/'upstream/matrixgame/MatrixGame/Rangers.ttf').as_posix()+'"\n',encoding='utf8')
  res=out/'frame.res';run('resource',[rc,'/nologo','/fo'+str(res),resource])
  objects += [ROOT/x['object'] for x in host['compiled']]
  libraries=[engine_build/name for name in ('matrixgame-native-rangers-interface.lib','matrixgame-native-rangers-run.lib',
      'matrixgame-native-cache.lib','matrixgame-native-vector-object.lib','matrixgame-material-combiner.lib',
      'matrixgame-native-navigation.lib','core/matrixgame-native-core.lib')]+[args.okgf.resolve(),
      deps/'deps/sdl2/SDL2-2.30.11/lib/x64/SDL2.lib',deps/'audio-libs/prefix/lib/vorbisfile.lib',
      deps/'audio-libs/prefix/lib/vorbis.lib',deps/'audio-libs/prefix/lib/ogg.lib',deps/'image-libs/png/libpng16_static.lib',
      deps/'image-libs/jpeg/jpeg-static.lib',deps/'image-libs/zlib/zs.lib',deps/'deps/d3dx/build/native/release/lib/x64/d3dx9.lib']
  assert all(p.is_file() for p in objects+libraries)
  result['linked_libraries_sha256']={
      str(path.relative_to(ROOT) if path.is_relative_to(ROOT) else path):sha(path) for path in libraries}
  if product:
   assert all(sha(ROOT/path)==expected for path,expected in native['archives'].items())
   assert all(sha(ROOT/item['object'])==item['sha256'] for item in host['compiled'])
  rsp=out/'link.rsp';rsp.write_text('\n'.join('"'+str(p)+'"' for p in [*objects,res,*libraries]),encoding='utf8')
  binary=out/('rangers-hostview.exe' if args.campaign else 'gov-frun.exe')
  manifest_flags=['/Brepro','/MANIFEST:EMBED','/MANIFESTINPUT:'+str(ROOT/'tools/hostview/windows_runtime.manifest')] if args.campaign else []
  pending=binary.with_name(binary.stem+'.pending.exe') if args.campaign else binary
  run('link',[compiler(env),'/nologo','/MT','@'+str(rsp),'/Fe'+str(pending),'/link','/INCREMENTAL:NO',*manifest_flags,
      'd3d9.lib','dxguid.lib','oleaut32.lib','ole32.lib','user32.lib','gdi32.lib','version.lib','winmm.lib',
      'setupapi.lib','imm32.lib','advapi32.lib','shell32.lib'])
  if args.campaign:
   pending.replace(binary)
  result['status']='PASS; Windows campaign linked; runtime NOT RUN' if args.campaign else 'PASS; Windows Gov/FRun executable linked; runtime NOT RUN'
 finally:(out/'result.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
if __name__=='__main__':main()
