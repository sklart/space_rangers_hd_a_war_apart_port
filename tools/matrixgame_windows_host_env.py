"""Capture MSVC environment in memory; never log unrelated environment values."""
import os
import shutil
import subprocess
from pathlib import Path


def visual_studio():
 configured = os.environ.get('VSINSTALLDIR')
 if configured:
  return Path(configured)
 if os.name == 'nt':
  installer = Path(os.environ.get('ProgramFiles(x86)', 'C:/Program Files (x86)')) / 'Microsoft Visual Studio/Installer'
  vswhere = installer / 'vswhere.exe'
  if vswhere.is_file():
   result = subprocess.run([str(vswhere), '-latest', '-products', '*', '-requires',
                            'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath'],
                           capture_output=True, text=True, errors='replace', check=True)
   installed = result.stdout.strip()
   if installed:
    return Path(installed)
 return Path('C:/Program Files/Microsoft Visual Studio/2022/Enterprise')


VS = visual_studio()
_cmake = VS / 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
_ninja = VS / 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe'
CMAKE = _cmake if _cmake.is_file() else Path(shutil.which('cmake') or _cmake)
NINJA = _ninja if _ninja.is_file() else Path(shutil.which('ninja') or _ninja)


def environment(directory, architecture='x64'):
 directory.mkdir(parents=True,exist_ok=True);script=directory/'capture-msvc-env.cmd'
 vcvars = VS/'VC/Auxiliary/Build'
 setup = f'"{vcvars / "vcvars64.bat"}"' if architecture == 'x64' else f'"{vcvars / "vcvarsall.bat"}" x64_x86'
 content='@echo off\ncall '+setup+' >nul\nif errorlevel 1 exit /b %errorlevel%\nset\n'
 if not script.exists():script.write_text(content,encoding='utf-8')
 else:assert script.read_text(encoding='utf-8')==content
 result=subprocess.run(['cmd.exe','/d','/c',str(script)],capture_output=True,text=True,errors='replace');assert result.returncode==0,'MSVC environment setup failed'
 env={key.upper():value for key,value in os.environ.items()}
 for line in result.stdout.splitlines():
  if '=' in line and not line.startswith('='):
   key,value=line.split('=',1);env[key.upper()]=value
 return env
def compiler(env, architecture='x64'):return VS/'VC/Tools/MSVC'/env['VCTOOLSVERSION'].strip('\\/')/'bin/Hostx64'/architecture/'cl.exe'
