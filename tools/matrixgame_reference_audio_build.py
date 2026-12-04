"""Build Ogg/Vorbis for the isolated MSVC reference environment."""
import argparse,hashlib,json,subprocess
from pathlib import Path
from matrixgame_windows_host_env import environment,compiler,CMAKE,NINJA
ROOT=Path(__file__).resolve().parents[1];BASE=ROOT/'build/matrixgame/windows-reference-rebuild-20261123'
def main():
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--output',type=Path,default=BASE/'audio-libs')
 args=parser.parse_args()
 output=args.output.resolve()
 if (ROOT/'build').resolve() not in output.parents:parser.error('output must be under build')
 output.mkdir(parents=True,exist_ok=True);env=environment(output);result={'status':'INCOMPLETE','commands':[]};prefix=output/'prefix'
 def run(label,cmd):
  cmd=list(map(str,cmd));p=subprocess.run(cmd,cwd=ROOT,env=env,capture_output=True,text=True,encoding='utf8',errors='replace',
     creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS)
  (output/(label+'.log')).write_text(p.stdout+p.stderr,encoding='utf8');result['commands'].append({'label':label,'exit':p.returncode,'command':cmd});print(label,p.returncode,flush=True)
  if p.returncode:raise RuntimeError('see '+label+'.log')
 base=[CMAKE,'-G','Ninja','-DCMAKE_MAKE_PROGRAM='+str(NINJA),'-DCMAKE_BUILD_TYPE=Release',
       '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release','-DCMAKE_C_FLAGS_RELEASE=/O2 /Ob2 /DNDEBUG',
       '-DCMAKE_POLICY_VERSION_MINIMUM=3.5','-DCMAKE_POLICY_DEFAULT_CMP0091=NEW',
       '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded',
       '-DCMAKE_C_COMPILER='+str(compiler(env)),
       '-DBUILD_SHARED_LIBS=OFF','-DBUILD_TESTING=OFF','-DINSTALL_DOCS=OFF','-DCMAKE_INSTALL_PREFIX='+str(prefix)]
 try:
  for name in ('ogg','vorbis'):
   src=BASE/('audio-sources/libogg-1.3.5' if name=='ogg' else 'audio-sources/libvorbis-1.3.7');build=output/name
   run(name+'-configure',[*base,'-S',src,'-B',build,'-DCMAKE_PREFIX_PATH='+str(prefix)])
   run(name+'-build',[CMAKE,'--build',build,'--target','install','--parallel','2'])
  libraries=list(prefix.rglob('*.lib'));assert len(libraries)>=3
  result['libraries']={str(p.relative_to(ROOT)):hashlib.file_digest(p.open('rb'),'sha256').hexdigest() for p in libraries}
  result['status']='PASS; MSVC x64 Ogg/Vorbis libraries; playback NOT RUN'
 finally:(output/'result.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
if __name__=='__main__':main()
