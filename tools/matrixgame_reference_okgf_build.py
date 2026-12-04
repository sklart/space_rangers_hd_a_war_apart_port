"""Build original OKGF as an isolated Windows x64 static library."""
import argparse,hashlib,json,shutil,subprocess
from pathlib import Path
from matrixgame_windows_host_env import environment,compiler,CMAKE,NINJA
from source_patches import clean_revision,prepare
from source_patches import write_changed
ROOT=Path(__file__).resolve().parents[1];BASE=ROOT/'build/matrixgame/windows-reference-rebuild-20261123'
def main():
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--output',type=Path,default=BASE/'okgf-windows')
 parser.add_argument('--product',action='store_true')
 parser.add_argument('--incremental',action='store_true')
 parser.add_argument('--deps-root',type=Path,default=BASE)
 parser.add_argument('--jobs',type=int,default=4)
 args=parser.parse_args();output=args.output.resolve()
 if args.jobs<1:parser.error('--jobs must be positive')
 if (ROOT/'build').resolve() not in output.parents:parser.error('--output must be under build')
 source=output/'prepared-source' if args.product else BASE/'okgf-source'
 if args.incremental and (not args.product or args.jobs>2):parser.error('incremental Windows host requires product sources and at most two compile jobs')
 if (output.exists() or source.exists()) and not args.incremental:raise RuntimeError('OKGF build already exists')
 output.mkdir(parents=True,exist_ok=True);env=environment(output);result={'status':'INCOMPLETE','commands':[]}
 def run(label,cmd):
  cmd=list(map(str,cmd));p=subprocess.run(cmd,cwd=ROOT,env=env,capture_output=True,text=True,encoding='utf8',errors='replace')
  (output/(label+'.log')).write_text(p.stdout+p.stderr,encoding='utf8');result['commands'].append({'label':label,'exit':p.returncode,'command':cmd});print(label,p.returncode,flush=True)
  if p.returncode:raise RuntimeError('see '+label+'.log')
 try:
  upstream=ROOT/'upstream/okgf'
  if args.product:
   git=shutil.which('git') or 'git'
   result['source_preparation']=prepare(upstream,source,ROOT/'patches/okgf/manifest.json',
                                        clean_revision(upstream,git),git,normalize_mirror=True)
  else:shutil.copytree(upstream,source,ignore=shutil.ignore_patterns('.git','build'))
  for name,before,after in (
      ('CMakeLists.txt','add_library(okgf SHARED','add_library(okgf STATIC'),
      ('src/platform_win32.c','IDxDiagProvider_Initialize(provider, &params)','provider->lpVtbl->Initialize(provider, &params)')):
   path=source/name
   text=path.read_text(encoding='utf8')
   if text.count(before)!=1:
    raise ValueError(f'expected one Windows build transformation in {name}')
   write_changed(path,text.replace(before,after,1).encode('utf-8'))
  deps=args.deps_root.resolve();img=deps/'image-libs';src=deps/'source-deps-retry';jpeg=deps/'source-deps/libjpeg-turbo-3.1.0/src'
  includes=' '.join(f'/I"{img / name}"' for name in ('jpeg','png','zlib'))
  flags='/experimental:c11atomics '+includes
  run('configure',[CMAKE,'-S',source,'-B',output,'-G','Ninja','-DCMAKE_MAKE_PROGRAM='+str(NINJA),
      '-DCMAKE_C_COMPILER='+str(compiler(env)),'-DCMAKE_BUILD_TYPE=Release','-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded',
      '-DOKGF_MATH_BACKEND=NATIVE','-DPNG_PNG_INCLUDE_DIR='+str(src/'libpng-1.6.48'),
      '-DPNG_LIBRARY='+str(img/'png/libpng16_static.lib'),'-DJPEG_INCLUDE_DIR='+str(jpeg),
      '-DJPEG_LIBRARY='+str(img/'jpeg/jpeg-static.lib'),'-DZLIB_INCLUDE_DIR='+str(src/'zlib-1.3.2'),
      '-DZLIB_LIBRARY='+str(img/'zlib/zs.lib'),'-DCMAKE_C_FLAGS='+flags])
  run('build',[CMAKE,'--build',output,'--parallel',args.jobs])
  library=output/'okgf.lib';assert library.is_file()
  with library.open('rb') as data:result['sha256']=hashlib.file_digest(data,'sha256').hexdigest()
  result['status']='PASS; original OKGF MSVC static library; runtime NOT RUN'
 finally:(output/'result.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
if __name__=='__main__':main()
