"""Package an isolated, hardware-pending integrated Switch test build."""
import hashlib
import argparse
import json
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

from matrixgame_diagnostic_package import verify_nro

ROOT = Path(__file__).resolve().parents[1]
SDK = Path('C:/devkitPro')
ELF = ROOT / 'build/matrixgame/integrated-app-20261123/matrixgame-integrated-app.elf'
OUTPUT = ROOT / 'dist/integrated-test-20261123-1'
GIT = Path('C:/Program Files/Git/cmd/git.exe')

def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()

def call(args):
    return subprocess.run(list(map(str, args)), cwd=ROOT, check=True, capture_output=True, text=True, encoding='utf-8', errors='replace').stdout

def linked_archives(elf, sdk=SDK, executable_suffix=".exe"):
    # Preserve the actual CMake/Ninja link inputs, including dependency hashes.
    ninja = (elf.parent / 'build.ninja').read_text(encoding='utf-8')
    match = re.search(r'^build ' + re.escape(elf.name) + r':[^\n]*\n(?:(?!build ).*\n)*?  LINK_LIBRARIES = (.*)$', ninja, re.M)
    if not match:
        raise RuntimeError('ELF link inputs absent from build.ninja')
    link_line = match.group(1)
    archive_tool = sdk / ('devkitA64/bin/aarch64-none-elf-ar' + executable_suffix)
    compiler = sdk / ('devkitA64/bin/aarch64-none-elf-g++' + executable_suffix)
    roots = [sdk / 'libnx/lib', sdk / 'portlibs/switch/lib']
    archives = {}
    unresolved = []
    for token in shlex.split(link_line):
        if token.startswith('-l') and len(token) > 2:
            name = 'lib' + token[2:] + '.a'
            path = next((root / name for root in roots if (root / name).is_file()), None)
            if path is None:
                candidate = Path(call([compiler, '-print-file-name=' + name]).strip())
                path = candidate if candidate.is_absolute() and candidate.is_file() else None
            if path is None:
                unresolved.append(token)
                continue
        elif token.endswith('.a'):
            path = Path(token)
            if not path.is_absolute():
                path = elf.parent / path
        else:
            continue
        path = path.resolve()
        assert path.is_file(), path
        key = str(path)
        if key not in archives:
            archives[key] = {'sha256': sha(path), 'members': call([archive_tool, 't', path]).splitlines()}
    return {'link_libraries': link_line, 'archives': archives, 'unresolved_library_flags': sorted(set(unresolved)),
            'scope': 'explicit LINK_LIBRARIES; compiler/specs implicit libraries not enumerated'}

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--elf',type=Path,default=ELF)
    parser.add_argument('--output',type=Path,default=OUTPUT)
    parser.add_argument('--e2e516',action='store_true',help='require original E2E516 ProgramMain and native Robot initialization hook')
    parser.add_argument('--user-profile',default='integrated-test')
    parser.add_argument('--frame-trace',action='store_true')
    parser.add_argument('--title',default='Space Rangers HD Integrated TEST')
    parser.add_argument('--versioned-name',action='store_true',
                        help='package the numbered ELF and NRO with the matching hardware log directory')
    args=parser.parse_args()
    if not re.fullmatch(r'[A-Za-z0-9_-]+',args.user_profile):
        raise ValueError('Invalid isolated profile name')
    elf=args.elf.resolve();output=args.output.resolve()
    if not elf.is_relative_to((ROOT/'build').resolve()) or not output.is_relative_to((ROOT/'dist').resolve()):
        raise ValueError('ELF and output must stay in the workspace build and dist directories')
    if output.exists():
        raise RuntimeError('Output already exists; preserve the previous package')
    assert elf.is_file()
    version = re.fullmatch(r'srhd-v([1-9][0-9]*)', elf.stem) if args.versioned_name else None
    if args.versioned_name and (not args.e2e516 or not version):
        raise ValueError('Versioned packaging requires E2E516 and an ELF named srhd-vNN.elf')
    log_profile = f'integrated-e2e516-test-v{version[1]}' if version else args.user_profile
    build_number=int(version[1]) if version else 0
    battle_masks={
        35:(3967,895),36:(32639,3967),37:(130943,32639),38:(524159,130943),39:(2097023,524159),
        40:(4194175,2097023),41:(8388479,4194175),42:(16777087,8388479),43:(33554303,16777087),44:(67108735,33554303),
        45:(134217599,67108735),46:(268435327,134217599),47:(268435327,16777087),48:(536870783,268435327),
        49:(1073741695,536870783),50:(2147483519,1073741695),51:(4294967167,2147483519),
        52:(4294967167,2147483519),53:(8589934463,4294967167),54:(17179869055,8589934463),55:(34359738239,17179869055),
        56:(274877906815,34359738239),57:(2199023255423,274877906815),
        58:(8796093022079,2199023255423),61:(281474976710527,8796093022079),
        62:(1125899906842495,281474976710527),63:(9007199254740863,1125899906842495),
    }.get(build_number)
    cache=(elf.parent/'CMakeCache.txt').read_text(encoding='utf-8')
    assert 'MATRIXGAME_INTEGRATED_ISOLATED_TEST:BOOL=ON' in cache
    assert f'MATRIXGAME_INTEGRATED_OUTPUT_NAME:STRING={elf.stem}' in cache
    archive_match=re.search(r'^BRIDGE_RANGERS_HOST_ARCHIVE:FILEPATH=(.+)$',cache,re.M)
    assert archive_match, 'Rangers host archive absent from CMake cache'
    rangers_archive=Path(archive_match.group(1).strip()).resolve()
    assert rangers_archive.is_file() and rangers_archive.is_relative_to((ROOT/'build').resolve())
    readelf=SDK/'devkitA64/bin/aarch64-none-elf-readelf.exe'
    nm=SDK/'devkitA64/bin/aarch64-none-elf-nm.exe'
    notes=call([readelf,'-n',elf]);match=re.search(r'Build ID:\s*([0-9a-f]+)',notes,re.I)
    assert match, 'ELF has no GNU Build ID'
    undefined=call([nm,'--undefined-only',elf]).strip();assert not undefined,undefined
    symbols=call([nm,'-C','--defined-only',elf])
    if args.frame_trace:
        strings=call([SDK/'devkitA64/bin/aarch64-none-elf-strings.exe',elf])
        assert 'NATIVE_FRAME_TRACE' in strings and '__wrap___cxa_throw' in symbols
    if args.user_profile != 'integrated-test' or version:
        strings=call([SDK/'devkitA64/bin/aarch64-none-elf-strings.exe',elf])
        assert 'sdmc:/switch/space-rangers-hd-a-war-apart/'+args.user_profile in strings, 'profile not present in ELF'
        if version:
            assert 'sdmc:/switch/space-rangers-hd-a-war-apart/'+log_profile in strings, 'log profile not present in ELF'
    assert '__wrap_nwindowGetDefault' in symbols, 'integrated VI window wrapper absent'
    assert not re.search(r'\b__nx_win_init\b', symbols), 'libnx default-window startup conflicts with integrated VI owner'
    objdump=SDK/'devkitA64/bin/aarch64-none-elf-objdump.exe'
    presentation=call([objdump,'-d','--disassemble=_ZN7GR_Main19PresentScreenBufferEv',elf])
    assert 'PresentRgb565' in presentation, 'integrated frame presentation does not reach portable renderer'
    assert 'IDirect3D' not in presentation, 'integrated frame presentation unexpectedly calls Direct3D'
    required = ['Robot::FRun(', 'Globals::RunMainScreenStateLoop()', 'RunOriginalNativeLoop()',
                'NativeInitRuntime::SaveOriginalGameResult(']
    if args.e2e516:
        required += ['Rangers::ProgramMain()', '__wrap__ZN5Robot22InitializeRobotRuntimeEv',
                     'controller_ui::Process(']
        program=call([objdump,'-d','--disassemble=_ZN7Rangers11ProgramMainEv',elf])
        assert '__wrap__ZN5Robot22InitializeRobotRuntimeEv' in program, 'original ProgramMain bypasses native Robot hook'
    else:
        required += ['RangersIntegratedSession::RunInitialScreens()']
    for name in required:
        assert name in symbols,name
    head=call([GIT,'rev-parse','HEAD']).strip()
    dirty=call([GIT,'status','--short','--untracked-files=all','--ignore-submodules=all']).splitlines()
    submodules=call([GIT,'submodule','status','--recursive']).splitlines()
    paths=[
        'port/matrixgame/native-engine/rangers_switch_main.cpp',
        'port/matrixgame/native-engine/rangers_e2e516_main.cpp',
        'port/switch/app/original_game.cpp',
        'port/switch/app/storage_paths.hpp',
        'port/switch/app/original_game.hpp',
        'port/switch/app/switch_services.hpp',
        'port/matrixgame/native-engine/legacy_battle_profiles.hpp',
        'port/switch/platform/runtime_platform.cpp',
        'port/switch/platform/e2e5_cfg_bootstrap.hpp',
        'port/switch/platform/e2e515_perf.cpp',
        'port/switch/platform/e2e515_perf.hpp',
        'port/matrixgame/native-engine/native_frame_scope.hpp',
        'port/matrixgame/native-engine/native_frame_profiler.hpp',
        'port/matrixgame/native-engine/native_frame_report_window.hpp',
        'port/matrixgame/native-engine/native_profile_clock.hpp',
        'port/matrixgame/native-engine/native_profile.hpp',
        'port/matrixgame/native-engine/native_loop_switch.cpp',
        'tools/matrixgame_full_game_overrides.py',
        'tools/e2e516_cfg_copy_sdk.py',
        'tools/e2e516_native_window_overrides.py',
        'tools/e2e516_native_window_sdk.py',
        'port/matrixgame/native-engine/CMakeLists.txt',
        'port/matrixgame/native-engine/platform_switch.cpp',
        'port/matrixgame/native-engine/native_input_switch.cpp',
        'port/matrixgame/native-engine/native_stick_policy.hpp',
        'port/matrixgame/native-engine/native_rangers_canvas.cpp',
        'port/matrixgame/native-engine/rangers_canvas_pixels.hpp',
        'port/matrixgame/native-engine/rangers_canvas_state.hpp',
        'port/matrixgame/native-engine/rangers_input_queue.hpp',
        'port/matrixgame/native/rangers_ui_context.hpp',
        'port/matrixgame/native-engine/rangers_com_throw_trace.cpp',
        'port/matrixgame/native-engine/rangers_session_log.hpp',
        'port/matrixgame/native-engine/rangers_integrated_session.cpp',
        'port/matrixgame/native-engine/rangers_exception_boundary.hpp',
        'port/matrixgame/native-engine/native_rangers_interface.cpp',
        'port/matrixgame/native/rangers_ui_context.cpp',
        'port/matrixgame/native/rangers_screen_loop.cpp',
        'port/matrixgame/native/rangers_world_shutdown.cpp',
        str(rangers_archive.relative_to(ROOT)),
        'port/switch/platform/e2e5_save_inventory.hpp',
        'port/switch/platform/e2e515_item_references.hpp',
        'tools/matrixgame_save_buffer_ownership.py',
        'tools/matrixgame_snapshot_preparation.py',
        'tools/matrixgame_gov_autosave_guard.py',
        'tools/matrixgame_save_commit_wait.py',
        'port/switch/platform/save_queue.hpp',
        'port/switch/build/e2e-game-perf515/okgf-fast24-no-tls/libokgf.a',
        'port/switch/build/e2e-game-perf515/okgf-fast24-no-tls/vendor/softfloat/libokgf_softfloat.a',
    ]
    inputs={p:sha(ROOT/p) for p in paths}
    if version:
        inputs.update({p:sha(ROOT/p) for p in (
            'port/matrixgame/deko/material_combiner.cpp',
            'port/matrixgame/deko/material_combiner.hpp',
            'port/matrixgame/deko/fixed_vertex.cpp',
            'port/matrixgame/deko/fixed_vertex.hpp',
            'port/matrixgame/deko/material_fast_paths.hpp',
            'port/matrixgame/deko/packed_vertex.hpp',
            'port/matrixgame/deko/material.vert.glsl',
            'port/matrixgame/deko/material.frag.glsl',
            'port/matrixgame/deko/gamma.frag.glsl',
            'port/matrixgame/deko/material_program.cpp',
            'port/matrixgame/deko/material_program.hpp',
            'port/matrixgame/deko/material_uniform_packet.hpp',
            'port/matrixgame/deko/fragment_uniforms.hpp',
            'port/matrixgame/native-engine/native_command_state_cache.hpp',
            'port/matrixgame/deko/stencil_deko.hpp',
            'port/matrixgame/deko/stencil_state.hpp',
            'port/matrixgame/native-engine/native_cursor.hpp',
            'port/matrixgame/native-engine/native_device_state.cpp',
            'port/matrixgame/native-engine/native_device_state.hpp',
            'port/matrixgame/native-engine/native_texture.cpp',
            'port/matrixgame/native-engine/native_texture.hpp',
            'port/matrixgame/native-engine/native_surfaces.cpp',
            'port/matrixgame/native-engine/native_draw_upload.hpp',
            'port/matrixgame/native-engine/native_early_submission.hpp',
            'port/matrixgame/native-engine/native_gamma.hpp',
            'port/matrixgame/native-engine/native_geometry_cache.hpp',
            'port/matrixgame/native-engine/native_resident_geometry.hpp',
            'port/matrixgame/native-engine/native_input_switch.hpp',
            'tools/matrixgame_cursor_overrides.py',
            'tools/matrixgame_integrated_package.py',
        )})
    dependencies=linked_archives(elf)
    if build_number>=45:
        for path in ('port/matrixgame/native-engine/native_uniform_cache.hpp','port/matrixgame/native-engine/staging_draw.hpp'):
            inputs[path]=sha(ROOT/path)
    if build_number>=46:
        for path in ('port/matrixgame/native-engine/native_image_set_cache.hpp','port/matrixgame/native-engine/native_sampler_set_cache.hpp'):
            inputs[path]=sha(ROOT/path)
    if build_number>=47:
        path='port/matrixgame/native-engine/native_optimization_mask.hpp'
        inputs[path]=sha(ROOT/path)
    if build_number>=49:
        path='port/matrixgame/native-engine/native_target_owners.hpp'
        inputs[path]=sha(ROOT/path)
    if build_number>=50:
        for path in ('port/matrixgame/native-engine/native_vertex_marks.hpp','port/matrixgame/native-engine/native_vertex_scratch.hpp'):
            inputs[path]=sha(ROOT/path)
    icon=ROOT/'port/switch/assets/icon.jpg'
    call([sys.executable, ROOT/'tools/validate-switch-icon.py', icon])
    nacptool=SDK/'tools/bin/nacptool.exe';elf2nro=SDK/'tools/bin/elf2nro.exe'
    output.mkdir(parents=True)
    nacp=output/'control.nacp';nro=output/(elf.stem+'.nro' if version else 'srhd-integrated-test.nro')
    title=args.title
    call([nacptool,'--create',title,'SRHD AWA port','0.1.0-test',nacp])
    call([elf2nro,elf,nro,'--icon='+str(icon),'--nacp='+str(nacp)])
    validation=verify_nro(nro.read_bytes(),icon.read_bytes(),nacp.read_bytes(),title)
    readme=f'''# Space Rangers HD — интегрированный TEST\n\n**SDK-сборка; физический Switch не проверен. Это не релиз и не подтверждение играбельности.**\n\nBuild ID: `{match.group(1)}`\nSHA-256 NRO: `{sha(nro)}`\n\n1. Скопируйте `srhd-integrated-test.nro` в отдельную папку внутри `sdmc:/switch/`; основную версию не заменяйте.\n2. Используйте имеющиеся игровые ресурсы в `sdmc:/switch/space-rangers-hd-a-war-apart/game`. Коммерческие ресурсы в пакет не входят.\n3. Запустите через hbmenu в application mode. В главном меню начните новую тестовую кампанию; используются отдельные конфигурация и сохранения в `sdmc:/switch/space-rangers-hd-a-war-apart/integrated-test/`.\n4. Покиньте станцию, долетите до населённой планеты и выполните посадку. Откройте правительство и при наличии предложения выберите планетарную битву. При отсутствии предложения запишите достигнутую стадию.\n5. Доведите бой до штатного результата или сдачи и проверьте возврат к планете. При ошибке или зависании прекратите тест, выйдите штатными средствами консоли, если это возможно, и не продолжайте на важной кампании.\n6. Передайте каталог `sdmc:/switch/space-rangers-hd-a-war-apart/integrated-test/logs/`, если он создан, и сообщите Build ID, SHA-256, последний экран и действия, последнюю диагностическую фазу, результат и были ли ошибки. Если журналов нет, сообщите об этом.\n\nПерезагрузка runtime/mod пока не поддержана. Запись на SD, управление, работа GPU, возврат из боя и долгие сессии на физической консоли не проверены. Автоматическое восстановление отсоединённого снимка при аварийном выходе ещё не реализовано; используйте только тестовую кампанию.\n'''
    readme += '''\nПосле каждого запуска скопируйте журналы в отдельную папку на компьютере: файлы на SD дописываются между запусками. Рядом сохраните запись:\n\n```text\nДата и время:\nBuild ID:\nSHA-256 NRO:\nПоследний экран и достигнутая стадия:\nПоследняя диагностическая фаза из журнала:\nРезультат: PASS / FAIL / прервано / не определён\nДействия и описание ошибки:\n```\n\nЕсли приложение остановилось до создания журналов, укажите это и последний наблюдавшийся экран.\n'''
    readme=readme.replace('/integrated-test/logs/',f'/{log_profile}/logs/')
    readme=readme.replace('/integrated-test/',f'/{args.user_profile}/').replace('srhd-integrated-test.nro',nro.name)
    if version:
        shutil.copyfile(elf, output/elf.name)
        readme = f"""# Space Rangers HD v{version[1]} для Nintendo Switch

Скопируйте `{nro.name}` в отдельную папку на SD-карте. Запустите сборку через sphaira в режиме приложения. Используются установленные игровые ресурсы и тестовые сохранения из `{args.user_profile}`.

Build ID — `{match.group(1)}`.

За один прогон загрузите планетарный бой, возьмите робота под ручное управление, проверьте короткие и длинные движения прицела и завершите бой с возвратом в кампанию.

Журналы пишутся в `sdmc:/switch/space-rangers-hd-a-war-apart/{log_profile}/logs/`. После теста сохраните оба файла из этой папки. Строка `E2E516_BUILD` в stderr содержит номер сборки.

"""
        if battle_masks:
            default_mask,control_mask=battle_masks
            readme += f"""Обычный запуск использует маску GPU {default_mask}. Для отдельного сравнения файл `gpu-baseline.txt` с первым символом `1` в каталоге `{log_profile}` включает контрольную маску {control_mask}.

"""
        readme += "Сборка прошла линковку devkitA64. FPS и управление на физической Switch ожидают проверки.\n"
    (output/'README.ru.md').write_text(readme,encoding='utf-8')
    manifest={'status':'SDK PACKAGED; EXPERIMENTAL; HARDWARE_PENDING','head':head,'dirty':dirty,'submodules':submodules,
              'build_id':match.group(1),'elf_path':str(elf),'elf_sha256':sha(elf),'nro_sha256':sha(nro),
              'nacp_sha256':sha(nacp),'nro_validation':validation,'inputs_sha256':inputs,
              'link_dependencies':dependencies,
              'settings':{'isolated_test_root':True,'user_profile':args.user_profile,'game_resources_included':False,'runtime_reload':'NOT_IMPLEMENTED'},
              'evidence':{'undefined_symbols':0,'hardware':'NOT_RUN','full_windows_two_battles':'NOT_RUN'}}
    manifest['icon_sha256']=sha(icon)
    if version:
        manifest['settings']['log_profile']=log_profile
        manifest['packaged_elf']=elf.name
        manifest['packaged_nro']=nro.name
    if battle_masks:
        manifest['settings']['default_battle_mask'],manifest['settings']['control_battle_mask']=battle_masks
    (output/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    (output/'SHA256SUMS.txt').write_text(''.join(f'{sha(p)}  {p.name}\n' for p in sorted(output.iterdir()) if p.is_file() and p.name!='SHA256SUMS.txt'),encoding='utf-8')
    print(json.dumps({'nro':str(nro),'sha256':sha(nro),'build_id':match.group(1),'validation':validation},indent=2))

if __name__=='__main__':
    main()
