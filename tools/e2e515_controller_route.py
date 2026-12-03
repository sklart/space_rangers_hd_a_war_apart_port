"""Asset-backed original game route driven only by injected raw pad buttons."""
import argparse
from collections import deque
import errno
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import time
import uuid
import zlib

from e2e512_save_preview_probe import read_header

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'port/switch/build/e2e5-host-game/optimized'
OUTPUT = ROOT / 'build/e2e515/controller-route'


def quest_answer(value):
    value = value.strip()
    if not all(part.strip() for branch in value.split('|') for part in branch.split('=>', 1)):
        raise argparse.ArgumentTypeError('quest answer must be a row number or non-empty visible text prefixes')
    return int(value) if re.fullmatch(r'-?[0-9]+', value) else value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game-root', type=Path, required=True)
    parser.add_argument('--host-build', type=Path, help='Use an explicitly selected complete host build')
    parser.add_argument('--config-root', type=Path, required=True)
    parser.add_argument('--campaign', action='store_true', help='Continue via native focus, OSK and world generation')
    parser.add_argument('--intro-hold-seconds', type=float, default=0,
                        help='Keep the actual generated intro open before Continue (0..60); expose scrolled text before planet transition')
    parser.add_argument('--save', action='store_true', help='After takeoff, save from the original UI using Unicode OSK')
    parser.add_argument('--fail-save-once', action='store_true', help='Refuse the first UI save with a private occupied temp directory, then retry')
    parser.add_argument('--load-save', type=Path, help='Load a copied build fixture in a separate fresh process')
    parser.add_argument('--advance-turns', type=int, default=0)
    parser.add_argument('--normal-exit', action='store_true',
                        help='After a copied map-save or standalone arcade route, quit through native menus and verify process exit')
    parser.add_argument('--quit-main-menu', action='store_true',
                        help='Quit the initial main menu without loading or generating a world')
    parser.add_argument('--arcade-pad', action='store_true',
                        help='Open a standalone arena and check manual stick takeover, pause, resume and exit')
    parser.add_argument('--arcade-selector', action='store_true',
                        help='Also verify category changes and scrolling of the original arcade catalog')
    parser.add_argument('--arcade-weapons', action='store_true',
                        help='Also verify native weapon switching and held fire while steering and around pause')
    parser.add_argument('--quest-answers', type=quest_answer, nargs='+', metavar='ANSWER',
                        help='Use zero-based rows or answer prefixes separated by |, optionally conditioned as page text=>answer')
    parser.add_argument('--quest-follow-single', type=int, default=0, metavar='LIMIT',
                        help='After scripted answers, continue through at most LIMIT pages with one visible answer')
    parser.add_argument('--quest-group', type=int, choices=range(3),
                        help='Select a category in the original quest list')
    parser.add_argument('--quest-tabs', action='store_true',
                        help='Select the quest category with L/R rather than a focused tab button')
    parser.add_argument('--quest-list-entry', type=int,
                        help='Select a currently visible quest list row, zero-based from the top')
    parser.add_argument('--quest-outcome', choices=('success', 'failure'), default='success',
                        help='Expected result after the final quest answer')
    parser.add_argument('--exit-backtrace', action='store_true',
                        help='On normal-exit timeout, attach local gdb once before cleanup (requires ptrace permission)')
    parser.add_argument('--map-move',type=int,nargs=2,metavar=('X','Y'),
                        help='Issue a real map tap before advancing a loaded map fixture')
    parser.add_argument('--resave-name', help='After loading, write a new slot using host OSK')
    parser.add_argument('--expect-checkpoint', type=Path, help='Compare the loaded state to a prior route result')
    parser.add_argument('--label', help='Separate result folder under build/e2e515')
    parser.add_argument('--scene-cycles', type=int, default=0, help='After campaign takeoff, repeat real ship/menu/modal/return transitions with requested frame captures')
    parser.add_argument('--planet-cycles', type=int, default=0, help='After loading a copied docked save, visit equipment/goods/info/hangar/planet via real pad actions')
    parser.add_argument('--ship-inventory', action='store_true',
                        help='Move an installed device to cargo, re-equip it and cancel a second pickup via gamepad')
    parser.add_argument('--ship-inventory-scroll', action='store_true',
                        help='Fill the compact hold with installed equipment via gamepad and verify scrolling both directions')
    parser.add_argument('--hangar-service', action='store_true',
                        help='Seed hull wear and low fuel in a copied hangar fixture, then repair and refuel via gamepad')
    parser.add_argument('--ship-storage', action='store_true',
                        help='Seed a copied docked save and verify warehouse scrolling and transfer by gamepad')
    parser.add_argument('--trade-dialog', action='store_true', help='Open a real market quantity dialog from native focus, hold A, cancel and verify ownership')
    parser.add_argument('--trade-roundtrip', action='store_true', help='After Cancel, buy and sell one unit through the original quantity UI on a copied save')
    parser.add_argument('--interstellar', action='store_true', help='Take off, touch an observed reachable star, issue original jump, advance real turns and resave')
    parser.add_argument('--interstellar-pad', action='store_true',
                        help='Run the original flight route with star selection through L/R')
    parser.add_argument('--galaxy-pad', action='store_true',
                        help='Select neighbouring stars with L/R and clear the preview with Y on the original galaxy screen')
    parser.add_argument('--system-camera', action='store_true',
                        help='Pan the original system map and return the camera to the player ship with Minus')
    parser.add_argument('--system-targets', action='store_true',
                        help='Cycle original system-map objects, inspect the player ship and issue a planet landing order')
    parser.add_argument('--system-landing', action='store_true',
                        help='Continue through real turns after selecting a planet and verify its ID in a new save after landing')
    parser.add_argument('--system-docking', action='store_true',
                        help='Take off from the original station, select it via L/R, dock and reopen its hangar')
    parser.add_argument('--system-scan', action='store_true',
                        help='Scan a real local ship placed in range in memory and return to the system map via gamepad')
    parser.add_argument('--planet-departure', action='store_true',
                        help='Load a verified uninhabited planet save and take off via the original UI')
    args = parser.parse_args()
    if args.arcade_selector or args.arcade_weapons:
        args.arcade_pad = True
    if args.system_landing or args.system_docking:
        args.system_targets = True
    if args.system_landing and args.system_docking:
        parser.error('landing and docking require separate fixtures')
    if not 0 <= args.intro_hold_seconds <= 60 or (args.intro_hold_seconds and not args.campaign):
        parser.error('--intro-hold-seconds requires --campaign and a duration between 0 and 60')
    if args.trade_roundtrip:
        args.trade_dialog = True
    if args.ship_inventory_scroll:
        args.ship_inventory = True
    if args.interstellar_pad:
        args.interstellar = True
    if args.interstellar:
        if not args.load_save or args.advance_turns or args.trade_dialog or args.planet_cycles:
            parser.error('--interstellar requires --load-save and a separate flight route')
        args.resave_name = args.resave_name or 'Перелёт Ёж 515'
    if not 0 <= args.scene_cycles <= 10 or (args.scene_cycles and not args.campaign):
        parser.error('--scene-cycles requires --campaign and a count between 1 and 10')
    if not 0 <= args.planet_cycles <= 10 or (args.planet_cycles and not args.load_save):
        parser.error('--planet-cycles requires --load-save and a count between 1 and 10')
    if args.trade_dialog and not args.load_save:
        parser.error('--trade-dialog requires --load-save')
    if args.ship_inventory and (not args.load_save or args.planet_cycles or args.trade_dialog or args.interstellar or
                                args.advance_turns or args.resave_name or args.normal_exit):
        parser.error('--ship-inventory requires a separate --load-save route')
    if args.hangar_service and (not args.load_save or args.planet_cycles or args.trade_dialog or args.interstellar or
                                args.advance_turns or args.resave_name or args.normal_exit or args.ship_inventory or
                                args.expect_checkpoint or args.ship_storage):
        parser.error('--hangar-service requires a separate --load-save route')
    if args.ship_storage and (not args.load_save or args.planet_cycles or args.trade_dialog or args.interstellar or
                              args.advance_turns or args.resave_name or args.normal_exit or args.ship_inventory or
                              args.expect_checkpoint):
        parser.error('--ship-storage requires a separate --load-save route')
    if args.galaxy_pad and (not args.load_save or args.planet_cycles or args.trade_dialog or args.interstellar or
                            args.advance_turns or args.resave_name or args.normal_exit or args.ship_inventory or
                            args.ship_storage or args.hangar_service):
        parser.error('--galaxy-pad requires a separate --load-save route')
    if (args.system_camera or args.system_targets or args.system_scan) and (not args.load_save or args.planet_cycles or args.trade_dialog or args.interstellar or
                               args.advance_turns or args.resave_name or args.normal_exit or args.ship_inventory or
                               args.ship_storage or args.hangar_service or args.galaxy_pad):
        parser.error('system-map checks require a separate --load-save route')
    if sum((args.system_camera, args.system_targets, args.system_scan)) > 1:
        parser.error('camera, target and scanner checks require separate map routes')
    if args.planet_departure and (not args.load_save or not args.expect_checkpoint or args.system_targets or
                                  args.system_camera or args.galaxy_pad or args.planet_cycles or args.trade_dialog or
                                  args.advance_turns or args.interstellar or args.normal_exit or args.resave_name or
                                  args.ship_inventory or args.ship_storage or args.hangar_service or args.system_scan):
        parser.error('--planet-departure requires a separate --load-save and --expect-checkpoint route')
    if args.save and not args.campaign:
        parser.error('--save requires --campaign')
    if args.fail_save_once and not (args.save or args.resave_name):
        parser.error('--fail-save-once requires a save route')
    if args.load_save and (args.campaign or args.save):
        parser.error('--load-save is a separate fresh-process route')
    if args.normal_exit and not args.arcade_pad and (
            not args.load_save or args.resave_name or args.planet_cycles or args.trade_dialog or args.interstellar):
        parser.error('--normal-exit requires --arcade-pad or a copied map-save route without other panel/save scenarios')
    if args.quit_main_menu and (args.load_save or args.campaign or args.save or args.normal_exit or args.quest_answers or args.arcade_pad):
        parser.error('--quit-main-menu is a separate initial-menu route')
    if args.arcade_pad and (args.load_save or args.campaign or args.quest_answers):
        parser.error('--arcade-pad requires a standalone initial-menu route')
    if args.quest_answers and (args.load_save or args.campaign or
                               any(isinstance(row, int) and not 0 <= row < 1000 for row in args.quest_answers)):
        parser.error('--quest-answers requires a standalone route and nonnegative original row indices below 1000')
    if (args.quest_group is not None or args.quest_list_entry is not None or
            args.quest_outcome == 'failure' or args.quest_follow_single) and not args.quest_answers:
        parser.error('quest list selection requires --quest-answers')
    if not 0 <= args.quest_follow_single <= 20:
        parser.error('--quest-follow-single must be between 0 and 20')
    if args.quest_list_entry is not None and args.quest_list_entry < 0:
        parser.error('--quest-list-entry must be nonnegative')
    if args.quest_tabs and args.quest_group not in (1, 2):
        parser.error('--quest-tabs requires --quest-group 1 or 2')
    if args.exit_backtrace and (not (args.normal_exit or args.quit_main_menu) or not shutil.which('gdb')):
        parser.error('--exit-backtrace requires a native quit route and gdb in PATH')
    if (args.advance_turns or args.resave_name or args.expect_checkpoint) and not args.load_save:
        parser.error('turns/resave/checkpoint require --load-save')
    if not 0 <= args.advance_turns <= 10:
        parser.error('--advance-turns must be between 0 and 10')
    if args.map_move and (not args.load_save or not args.advance_turns or not
                         (0<=args.map_move[0]<1280 and 0<=args.map_move[1]<720)):
        parser.error('--map-move requires a loaded map, turn advancement and in-bounds coordinates')
    if args.resave_name and (any(c in args.resave_name for c in '<>"/\\:') or
                            not 1 <= len(args.resave_name.encode('utf-16-le')) // 2 <= 55):
        parser.error('invalid fixture save name')
    if args.label and not re.fullmatch(r'[a-zA-Z0-9_-]{1,40}', args.label):
        parser.error('invalid result folder label')
    global OUTPUT, BUILD
    if args.host_build:
        BUILD = args.host_build.resolve(strict=True)
    if args.campaign:
        OUTPUT = ROOT / 'build/e2e515/controller-campaign'
    if args.save:
        OUTPUT = ROOT / 'build/e2e515/controller-save'
    if args.load_save:
        OUTPUT = ROOT / 'build/e2e515/controller-reload'
    if args.quest_answers:
        OUTPUT = ROOT / 'build/console-experience/quest-route'
    if args.label:
        OUTPUT = ROOT / 'build/e2e515' / args.label
    stage = OUTPUT / 'runs' / uuid.uuid4().hex
    config = stage / 'user/config'
    config.mkdir(parents=True)
    original = {}
    for name in ('CFG.TXT', 'Lang.txt', 'newgame.txt'):
        source = args.config_root / name
        if not source.exists() and (name == 'Lang.txt' or (name == 'newgame.txt' and not args.campaign)):
            continue
        original[name] = hashlib.sha256(source.read_bytes()).hexdigest()
        shutil.copyfile(source, config / name)
    source_save = None
    source_digest = None
    if args.load_save:
        source_save = args.load_save.resolve(strict=True)
        if ((ROOT / 'build') not in source_save.parents or args.load_save.is_symlink() or
                not source_save.is_file() or source_save.suffix.lower() != '.sav'):
            raise ValueError('--load-save must be an isolated build fixture, never an original user save')
        source_digest = hashlib.sha256(source_save.read_bytes()).hexdigest()
        target = config / 'save' / source_save.name
        target.parent.mkdir(parents=True)
        shutil.copyfile(source_save, target)
        if hashlib.sha256(target.read_bytes()).hexdigest() != source_digest:
            raise RuntimeError('Copied save fixture hash mismatch')
    binary = (stage / 'original-game-host').resolve()
    shutil.copyfile(BUILD / 'original-game-host', binary)
    binary.chmod(0o755)
    env = os.environ.copy()
    # This driver must not run together with an inherited legacy key/click rig.
    for name in tuple(env):
        if name.startswith(('E2E5_HOST_', 'E2E511_HOST_', 'E2E513_HOST_', 'E2E59_HOST_')):
            del env[name]
    frames = stage / 'frames'
    frames.mkdir()
    switch_effective = json.loads((BUILD / 'report.json').read_text()).get('switch_effective',False)
    if switch_effective:
        env['E2E516_MAP_PROBE'] = '1'
        diagnostic_root = stage / 'sdmc:/switch/space-rangers-hd-a-war-apart'
        diagnostic_root.mkdir(parents=True, exist_ok=True)
        (diagnostic_root / 'perf-mode.txt').write_text('basic\n')
        (diagnostic_root / 'scene-mode.txt').write_text('on\n')
    env.update(E2E5_GAME_ROOT=str(args.game_root.resolve()), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', LD_LIBRARY_PATH=str((BUILD / 'okgf').resolve()),
               E2E515_HOST_PAD_MAILBOX='1', E2E515_FOCUS_TRACE='1',
               E2E511_HOST_FRAMES=str(frames.resolve()))
    if args.campaign:
        env['E2E515_HOST_ROUTE_OSK'] = '1'
    if args.quest_follow_single or (args.quest_answers and any(isinstance(answer, str) for answer in args.quest_answers)):
        env['E2E515_QUEST_TRACE'] = '1'
    if args.ship_inventory or args.ship_storage:
        env['E2E515_INVENTORY_TRACE'] = '1'
    if args.ship_storage:
        env['E2E515_STORAGE_FIXTURE'] = '1'
    if args.hangar_service:
        env['E2E515_HANGAR_SERVICE_FIXTURE'] = '1'
    if args.scene_cycles or args.planet_cycles or args.ship_inventory or args.ship_storage or args.hangar_service or args.trade_dialog or args.expect_checkpoint or args.galaxy_pad or args.system_camera or args.system_targets or args.system_scan or args.interstellar or args.advance_turns or args.quest_answers or args.arcade_pad:
        env['E2E515_HOST_FRAME_CAPTURE'] = '1'
    if args.arcade_pad:
        env['E2E515_ARCADE_TRACE'] = '1'
    if args.arcade_weapons:
        env['E2E515_ARCADE_WEAPON_TRACE'] = '1'
    if args.system_camera:
        env['E2E515_SYSTEM_CAMERA_TRACE'] = '1'
    if args.system_targets or args.system_scan:
        env['E2E515_SYSTEM_TARGET_TRACE'] = '1'
    if args.system_scan:
        env.update(E2E515_SYSTEM_SCAN_TRACE='1', E2E515_SCANNER_FIXTURE='1', E2E515_FLIGHT_ROUTE='1')
    if args.system_docking:
        env.update(E2E515_SYSTEM_DOCK_TRACE='1', E2E515_FLIGHT_ROUTE='1')
    if args.galaxy_pad:
        env['E2E515_GALAXY_SNAPSHOT'] = str((stage / 'galaxy.json').resolve())
    if args.interstellar or args.advance_turns:
        env.update(E2E515_FLIGHT_ROUTE='1', E2E515_GALAXY_SNAPSHOT=str((stage / 'galaxy.json').resolve()))
    if args.planet_departure:
        env['E2E515_FLIGHT_ROUTE'] = '1'
    if args.system_landing:
        landing_save_name = 'Посадка'
        env.update(E2E515_FLIGHT_ROUTE='1', E2E515_HOST_ROUTE_OSK='1', E2E515_HOST_SAVE_NAME=landing_save_name)
    if args.resave_name:
        env.update(E2E515_HOST_ROUTE_OSK='1', E2E515_HOST_SAVE_NAME=args.resave_name)
    if args.save or args.load_save:
        env['E2E515_SAVE_CHECKPOINTS'] = '1'
    log = stage / ('sdmc:/switch/space-rangers-hd-a-war-apart/logs/perf515-stage.log'
                   if switch_effective else 'sdmc:/switch/space-rangers-hd-a-war-apart/logs/e2e.log')
    game_log = config / '########.log'
    sequence = 0
    last_log = ''
    report = {'status': 'RUNNING', 'stage': str(stage), 'hardware_executed': False,
              'binary_sha256': hashlib.sha256(binary.read_bytes()).hexdigest(),
              'normal_shutdown_verified': False}
    if source_save:
        report.update(source_save_path=str(source_save), source_save_sha256=source_digest)
    result_path = stage / 'result.json'

    def publish_report():
        content = json.dumps(report, indent=2) + '\n'
        result_path.write_text(content)
        (OUTPUT / 'result.json').write_text(content)

    publish_report()
    with (tempfile.TemporaryDirectory(prefix='srhd-focus-') as focus_directory,
          (stage / 'stdout.log').open('wb') as out, (stage / 'stderr.log').open('wb') as err):
        # DrvFS can reject an atomic replacement while another process reads the old file.
        # Keep the live snapshot on the host temp filesystem and archive it after exit.
        focus_path = Path(focus_directory) / 'focus.txt'
        env['E2E515_FOCUS_SNAPSHOT'] = str(focus_path)
        process = subprocess.Popen([str(binary)], cwd=stage, env=env, stdout=out, stderr=err)

        def lines():
            nonlocal last_log
            try:
                if log.exists():
                    last_log = log.read_text(errors='replace')
            except OSError as error:
                # DrvFS may briefly return ENODATA while the game flushes this file.
                if error.errno != errno.ENODATA:
                    raise
            return last_log

        def game_messages():
            try:
                # The Switch-effective performance build routes the same game
                # messages into the stage log; ########.log remains "Start".
                return lines() if switch_effective else (game_log.read_text(errors='replace') if game_log.exists() else '')
            except OSError as error:
                if error.errno != errno.ENODATA:
                    raise
                return ''

        def manual_commits():
            return game_messages().count('E2E5 manual save committed path=')

        def checkpoints(prefix='E2E515_CHECKPOINT|'):
            try:
                text = (stage / 'stderr.log').read_text(errors='replace')
            except OSError as error:
                if error.errno != errno.ENODATA:
                    raise
                return []
            return [json.loads(line.split('|', 1)[1]) for line in text.splitlines()
                    if line.startswith(prefix) and line.endswith('}')]

        def restored_screen(text):
            records = list(re.finditer(r'screen dispatch id=(\d+) postload=', text))
            if not records or int(records[-1][1]) not in (4, 5, 6, 16, 34):
                return 0
            tail = text[records[-1].end():]
            ready = 'HOST map orders ready' if int(records[-1][1]) == 16 else 'screen Run first frame attempted'
            return int(records[-1][1]) if ready in tail else 0

        def wait(predicate, description, timeout=40):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                text = lines()
                if any(marker in text for marker in ('BOOT FAILED', 'input owner cancellation failed',
                                                      'input loop stack unwind mismatch', 'FAIL HOST')):
                    raise RuntimeError('Game failure while ' + description)
                if process.poll() is not None:
                    raise RuntimeError(f'Game exited {process.returncode} while {description}')
                if predicate(text):
                    return text
                time.sleep(.05)
            raise RuntimeError('Timeout: ' + description)

        def read_focus():
            try:
                return focus_path.read_text(encoding='utf-8')
            except FileNotFoundError:
                return ''

        def graph():
            text = read_focus()
            records = list(re.finditer(r'controller graph scope=(\d+) selected=(\d+) count=(\d+)', text))
            for match in reversed(records):
                tail = text[match.end():]
                if f'controller graph ready scope={match[1]}' in tail:
                    body = tail[:tail.index(f'controller graph ready scope={match[1]}')]
                    nodes = [(int(m[1]), tuple(map(int, m[2].split(','))), m[3]) for m in
                             re.finditer(r'controller node scope=' + match[1] + r' id=(\d+) box=([-\d,]+) name=(\S*)', body)]
                    if len(nodes) == int(match[3]):
                        return int(match[1]), int(match[2]), nodes
            return 0, 0, []

        def state():
            scope, selected, nodes = graph()
            return scope, selected, len(nodes)

        def raw(mask, duration=.17, touch=None, stick=None, expected_action=None):
            nonlocal sequence
            sequence += 1
            at = 0 if switch_effective else len(lines())
            temporary = stage / 'pad-input.tmp'
            axes = ''.join(f' {coordinates[0]} {coordinates[1]}' for coordinates in (touch, stick)
                           if coordinates is not None)
            temporary.write_text(f'{sequence} {mask}{axes}\n')
            temporary.replace(stage / 'pad-input.txt')
            if switch_effective:
                def acknowledged(text):
                    try:
                        return (stage/'pad-ack.txt').read_text().strip()==f'{sequence} {mask}'
                    except OSError as error:
                        if error.errno not in (errno.ENODATA,errno.ENOENT):raise
                        return False
                # Do not read the potentially multi-MiB asynchronous journal
                # while a navigation key is held; even reads can exceed repeat delay.
                deadline=time.monotonic()+10
                while not acknowledged(''):
                    if process.poll() is not None or time.monotonic()>deadline:
                        raise RuntimeError('raw HID consumption acknowledgement failed')
                    time.sleep(.005)
                time.sleep(duration)
                return
            wait(lambda text: f'HOST raw pad sequence={sequence} mask={mask}' in text, 'raw HID delivery')
            action = expected_action or {1: 'Confirm', 2: 'Cancel', 4: 'NavigateUp', 8: 'NavigateDown',
                      16: 'NavigateLeft', 32: 'NavigateRight',
                      64: 'OpenControllerSettings', 128: 'ToggleNavigationMode', 256: 'Inspect',
                      2048: 'PrevTab', 4096: 'NextTab', 8192: 'OpenContextAction',
                      16384: 'ToggleAutopilot' if args.arcade_pad else 'CenterCamera'}.get(mask)
            if action:
                wait(lambda text: f'action={action} edge=pressed' in text[at:],
                     'game polls raw button ' + action)
            time.sleep(duration)

        def pulse(mask, duration=.17, expected_action=None):
            raw(mask, duration, expected_action=expected_action)
            raw(0)

        def accept_exit_confirmation(parent):
            wait(lambda text: state()[0] != parent and state()[2] > 0,
                 'native exit confirmation')
            _, selected, nodes = graph()
            if len(nodes) != 2:
                raise RuntimeError('Expected the original OK/Cancel exit dialog')
            # Original TMessageBoxGI places Accept to the left of Cancel.
            target = min(nodes, key=lambda node: node[1][0])[0]
            if selected != target:
                pulse(16)
                wait(lambda text: state()[1] == target, 'focus original Accept button')

        def final_quit_confirmation(touch=None):
            # The final input may terminate the game before its release ACK.
            # Accept process termination here only; ordinary raw-pad checks
            # keep their existing strict delivery/consumption requirements.
            nonlocal sequence
            if not switch_effective:
                raise RuntimeError('--normal-exit requires the switch-effective host build')
            for mask in (1024 if touch else 1, 0):
                if process.poll() is not None:
                    break
                sequence += 1
                temporary = stage / 'pad-input.tmp'
                coordinates = f' {touch[0]} {touch[1]}' if touch and mask else ''
                temporary.write_text(f'{sequence} {mask}{coordinates}\n')
                temporary.replace(stage / 'pad-input.txt')
                if not mask:
                    # Quit has already stopped the input loop. Publish the
                    # release, but verify completion by process exit instead.
                    break
                deadline = time.monotonic() + 10
                while process.poll() is None:
                    ack = stage / 'pad-ack.txt'
                    try:
                        consumed = ack.read_text().strip() == f'{sequence} {mask}'
                    except OSError as error:
                        if error.errno not in (errno.ENOENT, errno.ENODATA):
                            raise
                        consumed = False
                    if consumed:
                        break
                    if time.monotonic() >= deadline:
                        raise RuntimeError('Final quit input was not consumed')
                    time.sleep(.005)
                if mask:
                    time.sleep(.17)
            try:
                process.wait(timeout=30)
            except subprocess.TimeoutExpired:
                if args.exit_backtrace:
                    trace = stage / 'exit-backtrace.log'
                    with trace.open('wb') as output:
                        try:
                            captured = subprocess.run(
                                ['gdb', '-q', '-nx', '-batch', '-p', str(process.pid),
                                 '-ex', 'set debuginfod enabled off',
                                 '-ex', 'thread apply all bt 24',
                                 '-ex', 'detach'],
                                stdout=output, stderr=subprocess.STDOUT, timeout=20)
                            report['exit_backtrace_returncode'] = captured.returncode
                        except subprocess.TimeoutExpired:
                            report['exit_backtrace_timeout'] = True
                    report['exit_backtrace_path'] = str(trace)
                raise
            if process.returncode != 0 or 'Game shutdown complete' not in game_messages():
                raise RuntimeError('Native shutdown did not finish successfully')

        def quit_main_menu_with_pad():
            select('Exit'); parent = state()[0]; pulse(1)
            accept_exit_confirmation(parent)
            started = time.monotonic()
            final_quit_confirmation()
            return round(time.monotonic() - started, 3)

        def capture(screen, label):
            samples = report.setdefault('scene_frames', [])
            sequence = len(samples) + 1
            temporary = frames / 'frame-request.tmp'
            temporary.write_text(f'{sequence} {screen}\n')
            temporary.replace(frames / 'frame-request.txt')
            metadata = frames / f'frame-{sequence}.json'
            wait(lambda text: metadata.exists(), 'presented frame capture ' + label)
            data = json.loads(metadata.read_text())
            if not data['complete'] or data['screen'] != screen:
                raise RuntimeError('Requested frame capture failed: ' + label)
            samples.append(dict(label=label, **data))
            focus_snapshot = ''

            def focus_snapshot_ready(_text):
                nonlocal focus_snapshot
                focus_snapshot = read_focus()
                return re.search(r'^controller graph ready scope=\d+\n\Z', focus_snapshot, re.MULTILINE)

            wait(focus_snapshot_ready, 'complete focus snapshot for ' + label, 10)
            (frames / f'frame-{sequence}.focus.txt').write_text(focus_snapshot, encoding='utf-8')

        def enter_system_map(restored):
            if restored == 16:
                return
            if restored != 4:
                raise RuntimeError('System-map route requires a hangar or star-system save')
            select('ButTakeOff')
            at = len(lines()); pulse(1)
            wait(lambda text: 'HOST map orders ready' in text[at:], 'takeoff into real orders mode', 180)

        def select(name, remaining=128, *, node_id=None):
            if remaining <= 0:
                raise RuntimeError('Focus route did not converge: ' + name)

            def matches(node):
                return node[0] == node_id if node_id is not None else node[2] == name

            wait(lambda _text: any(matches(node) for node in graph()[2]), 'focus target ' + name)
            scope, selected, nodes = graph()
            target = next(node[0] for node in nodes if matches(node))
            boxes = {node[0]: node[1] for node in nodes}

            def neighbor(origin, key):
                x, y, w, h = boxes[origin]
                horizontal, sign = key in (16, 32), -1 if key in (4, 16) else 1
                choices, wrapped = [], []
                for identity, (nx, ny, nw, nh) in boxes.items():
                    if identity == origin:
                        continue
                    dx, dy = 2 * nx + nw - (2 * x + w), 2 * ny + nh - (2 * y + h)
                    along, across = (dx if horizontal else dy) * sign, abs(dy if horizontal else dx)
                    if along > 0:
                        choices.append((along + across * 4, identity))
                    elif along < 0:
                        wrapped.append((along + across * 8, identity))
                candidates = choices or wrapped
                return min(candidates, key=lambda pair: pair[0])[1] if candidates else origin

            pending, seen = deque([(selected, [])]), {selected}
            path = None
            while pending:
                origin, steps = pending.popleft()
                if origin == target:
                    path = steps
                    break
                for key in (4, 8, 16, 32):
                    reached = neighbor(origin, key)
                    if reached not in seen:
                        seen.add(reached)
                        pending.append((reached, steps + [(key, reached)]))
            if path is None:
                raise RuntimeError('Native focus target unreachable: ' + name)
            # This is a navigation plan, not a mocked game result: observe every
            # actual focus change and fail if the game takes a different edge.
            if path:
                key, _ = path[0]
                # One graph edge per press. Do not intentionally hold navigation
                # while waiting on diagnostic log I/O: that permits real repeats.
                pulse(key, 0)
                def focus_moved(_text):
                    current_scope, current_selection, _ = graph()
                    return current_scope == scope and current_selection != selected

                wait(focus_moved, 'actual focus step to ' + name)
                # Opening panels and hover sequences can move/resize real hit
                # boxes. Replan from the newly published graph after every edge.
                return select(name, remaining - 1, node_id=node_id)

        def save_world(name, accept, cancel):
            select('PM_Logo')
            at = len(lines()); pulse(1)
            wait(lambda text: 'screen dispatch id=25 ' in text[at:] and
                 'screen Run first frame attempted' in text[text.rfind('screen dispatch id=25 '):],
                 'original in-game menu')
            select('Save')
            at = len(lines()); pulse(1)
            wait(lambda text: 'screen dispatch id=23 ' in text[at:] and
                 any(re.fullmatch(r'Slot\d+Edit', node[2]) for node in graph()[2]), 'original manual save UI')
            editable = [node for node in graph()[2] if re.fullmatch(r'Slot\d+Edit', node[2])]
            select(min(editable, key=lambda node: node[1][1])[2])
            pulse(1); wait(lambda text: accept in text, 'Unicode save name')
            pulse(1); wait(lambda text: cancel in text, 'save name retained on OSK cancel')
            select('ButSave')
            before = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in (config / 'save').glob('*.sav')}
            previous_commits = manual_commits()
            if args.fail_save_once:
                parent_scope = state()[0]
                occupied_temp = config / 'save/save.tmp'
                # This fresh run owns the empty directory. Never replace any file.
                occupied_temp.mkdir()
                pulse(1)
                wait(lambda text: state()[0] != parent_scope and state()[2] > 0 and
                     'occupied temp is not a readable regular file' in
                     game_messages(), 'original save error dialog', 90)
                if manual_commits() != previous_commits:
                    raise RuntimeError('Failed save was reported as committed')
                failed_slots = {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                                for p in (config / 'save').glob('*.sav')}
                if failed_slots != before:
                    raise RuntimeError('Failed save changed existing slots')
                occupied_temp.rmdir()
                pulse(1)
                wait(lambda text: state()[0] == parent_scope and
                     any(node[2] == 'ButSave' for node in graph()[2]),
                     'error dismissed back to active save UI')
                select('ButSave')
                report['save_failure_ui_retry'] = True
            pulse(1)
            wait(lambda _text: manual_commits() > previous_commits, 'physical manual save committed', 90)
            slots = {p.name: p for p in (config / 'save').glob('*.sav')}
            created = slots.keys() - before.keys()
            if len(created) != 1 or manual_commits() != previous_commits + 1:
                raise RuntimeError('Expected exactly one newly committed save generation')
            expected_save = slots[created.pop()]
            payload = expected_save.read_bytes()
            fields, _ = read_header(payload)
            if fields[2] != name:
                raise RuntimeError('Saved description differs from the name entered via OSK')
            after = {key: hashlib.sha256(path.read_bytes()).hexdigest() for key, path in slots.items()}
            preserved = all(after.get(name) == digest for name, digest in before.items())
            if not preserved:
                raise RuntimeError('Manual save changed another existing slot')
            saved = [row for row in checkpoints() if row['phase'] == 'save']
            if not saved:
                raise RuntimeError('Missing real serialized-world checkpoint')
            return dict(manual_save_path=str(expected_save), manual_save_bytes=len(payload),
                        manual_save_sha256=after[expected_save.name], manual_save_description=fields[2],
                        manual_save_filename_ascii=expected_save.name.isascii(),
                        original_slots_preserved=preserved, saved_checkpoint=saved[-1], new_process_reload_verified=False)

        def finish_standalone_quest():
            def answers_visible():
                return any(node[2].isascii() and node[2].isdigit() for node in graph()[2])

            def quest_page_answers():
                return re.findall(r'^quest answer id=(\d+) utf16=([0-9a-f]+)$', read_focus(), re.MULTILINE)

            def visible_quest_text(encoded):
                return re.sub(r'<[^>]*>', '', bytes.fromhex(encoded).decode('utf-16be', errors='replace'))

            def record_quest_answer(identity, page):
                selected = next((encoded for node, encoded in page if int(node) == identity), None)
                if selected:
                    report.setdefault('quest_confirmed_labels', []).append(visible_quest_text(selected).lstrip(' -\r\n\t'))

            def matching_answers(answer):
                snapshot = read_focus()
                encoded_page = re.search(r'^quest page utf16=([0-9a-f]*)$', snapshot, re.MULTILINE)
                page = ' '.join(visible_quest_text(encoded_page[1]).casefold().split()) if encoded_page else ''
                prefixes = []
                for branch in answer.casefold().split('|'):
                    condition, separator, label = branch.partition('=>')
                    if not separator or ' '.join(condition.split()) in page:
                        prefixes.append((label if separator else condition).strip())
                matches = []
                for identity, encoded in re.findall(r'^quest answer id=(\d+) utf16=([0-9a-f]+)$', snapshot, re.MULTILINE):
                    label = visible_quest_text(encoded).lstrip(' -\r\n\t')
                    if label.casefold().startswith(tuple(prefixes)):
                        matches.append(int(identity))
                return matches

            select('LoadQuest')
            at = len(lines())
            pulse(1)
            wait(lambda text: 'screen dispatch id=39 ' in text[at:] and
                 any(node[2] == 'ButStart' for node in graph()[2]), 'original standalone quest list')
            if args.quest_group is not None:
                tab_name = f'ButGroup{args.quest_group}'
                if args.quest_tabs:
                    pulse(4096 if args.quest_group == 1 else 2048, 0)

                    def target_tab_selected(_text):
                        _, selected, nodes = graph()
                        return any(node[0] == selected and node[2] == tab_name for node in nodes)

                    wait(target_tab_selected, 'quest category selected with L/R')
                else:
                    select(tab_name)
                    pulse(1)
                capture(39, 'quest-category')
            if args.quest_list_entry is not None:
                rows = sorted((node for node in graph()[2] if not node[2]), key=lambda node: node[1][1])
                if args.quest_list_entry >= len(rows):
                    raise RuntimeError('Requested quest list entry is outside the visible rows')
                select(f'quest list entry {args.quest_list_entry}', node_id=rows[args.quest_list_entry][0])
                pulse(1)
            select('ButStart')
            at = len(lines())
            pulse(1)
            wait(lambda text: 'screen dispatch id=7 ' in text[at:] and answers_visible(),
                 'original quest answers')
            capture(7, 'quest-start')
            for index, answer in enumerate(args.quest_answers):
                if isinstance(answer, str):
                    wait(lambda _text: bool(matching_answers(answer)), f'visible quest answer {answer!r}')
                    matches = matching_answers(answer)
                    rows = [node[2] for node in graph()[2] if node[0] in matches]
                    if len(rows) != 1:
                        raise RuntimeError(f'Quest answer prefix is ambiguous at step {index + 1}')
                    row = int(rows[0])
                else:
                    row = answer
                scope, selected, nodes = graph()
                for _ in range(1000):
                    name = next((node[2] for node in nodes if node[0] == selected), '')
                    if name == str(row):
                        break
                    key = 4 if name.isascii() and name.isdigit() and int(name) > row else 8
                    pulse(key, 0)
                    wait(lambda _text: state()[:2] != (scope, selected),
                         f'focus movement toward quest answer {row}', 5)
                    new_scope, new_selected, nodes = graph()
                    if new_scope != scope or new_selected == selected:
                        raise RuntimeError(f'Quest answer row {row} is unavailable at step {index + 1}')
                    selected = new_selected
                else:
                    raise RuntimeError(f'Quest answer navigation did not converge at step {index + 1}')
                if isinstance(answer, str) and matching_answers(answer) != [selected]:
                    raise RuntimeError(f'Quest answer changed before confirmation at step {index + 1}')
                selected_page = quest_page_answers()
                if args.quest_follow_single and index + 1 == len(args.quest_answers):
                    previous_page = selected_page
                at = len(lines())
                pulse(1)
                wait(lambda text: 'controller native action=Confirm target=' + format(selected, 'x') in text[at:],
                     'confirm original quest answer')
                record_quest_answer(selected, selected_page)
                if index + 1 < len(args.quest_answers):
                    observed = wait(lambda text: 'screen dispatch id=39 ' in text[at:] or answers_visible(),
                                    'next page of original quest answers')
                    if 'screen dispatch id=39 ' in observed[at:]:
                        raise RuntimeError(f'Quest returned to the list after {index + 1} of {len(args.quest_answers)} answers')
                    capture(7, f'quest-after-answer-{index + 1}')
            try:
                for index in range(args.quest_follow_single):
                    def next_single_page(text):
                        page = quest_page_answers()
                        return 'screen dispatch id=39 ' in text[at:] or (page and page != previous_page)

                    observed = wait(next_single_page, 'next original quest page or list')
                    if 'screen dispatch id=39 ' in observed[at:]:
                        break
                    page = quest_page_answers()
                    if len(page) != 1:
                        raise RuntimeError(f'Quest has {len(page)} visible answers after the scripted choices')
                    choice = int(page[0][0])
                    select('only available quest answer', node_id=choice)
                    if quest_page_answers() != page:
                        raise RuntimeError('Quest page changed before confirming its sole answer')
                    capture(7, f'quest-single-answer-{index + 1}')
                    previous_page = page
                    at = len(lines())
                    pulse(1)
                    wait(lambda text: 'controller native action=Confirm target=' + format(choice, 'x') in text[at:],
                         'confirm sole original quest answer')
                    record_quest_answer(choice, page)
                wait(lambda text: 'screen dispatch id=39 ' in text[at:] and
                     any(node[2] == 'ButStart' for node in graph()[2]), 'return from completed quest')
            except RuntimeError:
                screens = re.findall(r'screen dispatch id=(\d+) ', lines())
                if process.poll() is None and screens and screens[-1] == '7':
                    capture(7, 'quest-unfinished')
                raise
            completion = config / 'QuestComplate.dat'
            if args.quest_outcome == 'failure':
                if completion.exists():
                    raise RuntimeError('Unsuccessful quest unexpectedly wrote a completion record')
                report.update(status='PASS', quest_answers=args.quest_answers, quest_outcome='failure',
                              scope='original standalone quest through RawInput and return without success')
                return
            data = completion.read_bytes()
            checksum, count = struct.unpack_from('<Ii', data)
            if count <= 0 or count % 2 or len(data) != 8 + count * 4 or zlib.crc32(data[4:]) != checksum:
                raise RuntimeError('Invalid original quest completion record')
            entries = struct.unpack_from(f'<{count}i', data, 8)
            completed = [i for i, status in enumerate(entries[1::2]) if status == 1]
            if len(completed) != 1:
                raise RuntimeError('Original quest did not record exactly one success')
            report.update(status='PASS', quest_id=completed[0], quest_answers=args.quest_answers, quest_outcome='success',
                          quest_completion_sha256=hashlib.sha256(data).hexdigest(),
                          scope='original standalone quest through RawInput and persisted success')

        try:
            wait(lambda text: 'screen first presented id=1 ' in text and state()[2] > 0,
                 'main menu and native focus graph', 180)
            if args.quit_main_menu:
                parent = state()[0]
                exit_button = next(node for node in graph()[2] if node[2] == 'Exit')
                x, y, width, height = exit_button[1]
                raw(1024, 0, (x + width // 2, y + height // 2)); raw(0)
                wait(lambda text: state()[0] != parent and state()[2] == 2,
                     'native initial-menu quit confirmation')
                accept = min(graph()[2], key=lambda node: node[1][0])
                x, y, width, height = accept[1]
                started = time.monotonic()
                final_quit_confirmation((x + width // 2, y + height // 2))
                report.update(normal_shutdown_verified=True,
                              normal_shutdown_seconds=round(time.monotonic() - started, 3),
                              normal_shutdown_route='initial main menu -> quit -> accept',
                              status='PASS')
            elif args.arcade_pad:
                primary_fire = 65536
                secondary_fire = 131072
                analog_stick = 32768
                flight_stick = (18000, 24000)

                def arcade_state():
                    match = re.search(r'^arcade state view=(\d+) autopilot=([01]) paused=([01]) ticks=(\d+)$',
                                      read_focus(), re.MULTILINE)
                    return tuple(map(int, match.groups())) if match else None

                def arcade_weapons():
                    match = re.search(
                        r'^arcade weapons primary=(?P<primary>-?\d+) secondary=(?P<secondary>-?\d+) '
                        r'primary_tick=(?P<primary_tick>-?\d+) secondary_tick=(?P<secondary_tick>-?\d+) '
                        r'turning=(?P<turning>[01]) moving=(?P<moving>[01])$',
                        read_focus(), re.MULTILINE)
                    return {name: int(value) for name, value in match.groupdict().items()} if match else None

                def expect_arcade_weapons(predicate, description):
                    observed = None

                    def matches(_text):
                        nonlocal observed
                        observed = arcade_weapons()
                        return observed is not None and predicate(observed)

                    wait(matches, description)
                    return observed

                select('LoadAB'); at = len(lines()); pulse(1)
                wait(lambda text: 'screen dispatch id=40 ' in text[at:] and
                     any(node[2] == 'ButStart' for node in graph()[2]), 'original standalone arcade selector')
                capture(40, 'arcade-pad-selector')
                if args.arcade_selector:
                    def arcade_selector():
                        match = re.search(r'^arcade selector category=(\d+) selected=(-?\d+) entries=(\d+)$',
                                          read_focus(), re.MULTILINE)
                        return tuple(map(int, match.groups())) if match else None

                    def focused_arena():
                        _, selected, nodes = graph()
                        return next((int(node[2][5:]) for node in nodes if node[0] == selected and
                                     re.fullmatch(r'Arena\d+', node[2])), -1)

                    wait(lambda _text: arcade_selector(), 'first original arcade category')
                    initial_category = arcade_selector()
                    pulse(4096)
                    wait(lambda _text: (value := arcade_selector()) and value[0] == 1 - initial_category[0],
                         'R switches original arcade category')
                    pulse(2048)
                    wait(lambda _text: arcade_selector() == initial_category, 'L returns to first arcade category')
                    select('Arena0')
                    visible = [int(node[2][5:]) for node in graph()[2] if re.fullmatch(r'Arena\d+', node[2])]
                    last = max(visible) + 1
                    if last >= initial_category[2]:
                        raise RuntimeError('Arcade fixture needs an arena below the first visible page')
                    for index in range(1, last + 1):
                        pulse(8, 0)
                        wait(lambda _text: focused_arena() == index, 'D-pad advances in the arcade list')
                    if arcade_selector()[1] != initial_category[1]:
                        raise RuntimeError('Focused row changed the selected arena before confirmation')
                    capture(40, 'arcade-pad-list-scrolled')
                    pulse(1)
                    wait(lambda _text: (value := arcade_selector()) and value[1] == last,
                         'A confirms the focused arena')
                    for index in range(last - 1, -1, -1):
                        pulse(4, 0)
                        wait(lambda _text: focused_arena() == index, 'D-pad returns through the arcade list')
                    pulse(1)
                    wait(lambda _text: arcade_selector() == initial_category, 'original default arena restored for flight')
                    report['arcade_selector_verified'] = dict(category=initial_category[0], last_checked=last)
                select('ButStart'); pulse(1)
                wait(lambda _text: (value := arcade_state()) and value[:3] == (0, 0, 0),
                     'original arcade in manual flight', 120)
                capture(21, 'arcade-pad-ready')
                pulse(16384)
                wait(lambda _text: (value := arcade_state()) and value[:3] == (0, 1, 0), 'Minus engages autopilot')
                raw(analog_stick, .25, stick=flight_stick)
                raw(0)
                wait(lambda _text: (value := arcade_state()) and value[:3] == (0, 0, 0), 'left stick takes over from autopilot')
                capture(21, 'arcade-pad-manual')
                held_after_pause = 0
                if args.arcade_weapons:
                    initial_weapons = expect_arcade_weapons(bool, 'player ship weapon state')
                    if min(initial_weapons['primary'], initial_weapons['secondary']) < 0:
                        raise RuntimeError('Arcade fixture requires both primary and secondary weapons')
                    for button, weapon in ((2048, 'primary'), (4096, 'secondary')):
                        pulse(button, expected_action='Cycle' + weapon.capitalize() + 'Weapon')
                        selected_weapons = expect_arcade_weapons(
                            lambda value: value[weapon] >= 0 and value[weapon] != initial_weapons[weapon],
                            'original arcade cycles ' + weapon + ' weapon')
                    raw(analog_stick | primary_fire | secondary_fire, 0, stick=flight_stick)
                    first_fire = expect_arcade_weapons(
                        lambda value: value['turning'] and value['moving'] and
                        value['primary_tick'] > selected_weapons['primary_tick'] and
                        value['secondary_tick'] > selected_weapons['secondary_tick'],
                        'both weapons fire while steering')
                    held_fire = expect_arcade_weapons(
                        lambda value: value['turning'] and value['moving'] and
                        value['primary_tick'] > first_fire['primary_tick'],
                        'held primary trigger fires again while steering')
                    raw(512 | primary_fire, 0)
                    held_after_pause = primary_fire
                else:
                    pulse(512)
                wait(lambda _text: (value := arcade_state()) and value[2] == 1, 'Plus pauses arcade simulation')
                paused = arcade_state()[3]
                paused_weapons = expect_arcade_weapons(bool, 'paused weapon state') if args.arcade_weapons else None
                raw(analog_stick | held_after_pause, .3, stick=flight_stick)
                raw(held_after_pause)
                if arcade_state()[2:] != (1, paused):
                    raise RuntimeError('Arcade simulation advanced during pause with held steering')
                capture(21, 'arcade-pad-paused')
                raw(2 | held_after_pause)
                raw(held_after_pause)
                wait(lambda _text: (value := arcade_state()) and value[2] == 0 and value[3] > paused,
                     'B resumes arcade simulation')
                if args.arcade_weapons:
                    wait(lambda _text: (value := arcade_state()) and value[3] >= paused + 40,
                         'arcade clock advances with trigger held after resume')
                    if expect_arcade_weapons(bool, 'weapon state after resume')['primary_tick'] != paused_weapons['primary_tick']:
                        raise RuntimeError('Arcade fired a held trigger on resume before release')
                    raw(0)
                    raw(primary_fire, 0)
                    after_resume = expect_arcade_weapons(
                        lambda value: value['primary_tick'] > paused_weapons['primary_tick'],
                        'fresh press fires after resume')
                    raw(0)
                    report['arcade_weapons_verified'] = dict(initial=initial_weapons, selected=selected_weapons,
                                                            first_fire=first_fire, held_fire=held_fire,
                                                            paused=paused_weapons, after_resume=after_resume)
                parent = state()[0]
                pulse(2)
                wait(lambda _text: state()[0] != parent and state()[2] == 2, 'original arcade exit confirmation')
                accept = min(graph()[2], key=lambda node: node[1][0])
                select('accept arcade exit', node_id=accept[0]); at = len(lines()); pulse(1)
                wait(lambda text: 'screen dispatch id=40 ' in text[at:] and
                     any(node[2] == 'ButStart' for node in graph()[2]), 'arcade returns to selector after confirmation')
                capture(40, 'arcade-pad-returned')
                if args.normal_exit:
                    select('ButCancel'); at = len(lines()); pulse(1)
                    wait(lambda text: 'screen dispatch id=1 ' in text[at:] and
                         any(node[2] == 'Exit' for node in graph()[2]), 'native arcade selector returns to main menu')
                    report.update(normal_shutdown_seconds=quit_main_menu_with_pad(),
                                  normal_shutdown_verified=True,
                                  normal_shutdown_route='arena -> selector -> main menu -> quit -> accept')
                report.update(status='PASS', arcade_autopilot_takeover=True, arcade_pause_resume=True,
                              scope='standalone original arena, continuous stick takes control, pause, resume and exit via raw gamepad')
            elif args.quest_answers:
                finish_standalone_quest()
            elif args.load_save is None:
                cycles = []
                if not args.campaign:
                    for cycle in range(5):
                        old_scope = state()[0]
                        at = len(lines())
                        # A remains held across the original NewGame handler and context change.
                        pulse(1, .9)
                        wait(lambda text: 'screen dispatch id=33 ' in text[at:] and state()[0] != old_scope,
                             'new-game settings opened by A')
                        text = lines()[at:]
                        if 'screen dispatch id=3 ' in text or 'generation status=complete' in text:
                            raise RuntimeError('Held A leaked through to world generation')
                        confirms = text.count('controller native action=Confirm ')
                        if confirms != 1:
                            raise RuntimeError(f'Expected one native Confirm, observed {confirms}')
                        settings_scope = state()[0]
                        pulse(2)
                        wait(lambda text: state()[0] not in (old_scope, settings_scope) and
                             'screen dispatch id=1 ' in text[at:] and
                             'screen Run first frame attempted' in text[text.rfind('screen dispatch id=1 '):],
                             'B returns to main menu')
                        cycles.append({'cycle': cycle + 1, 'native_confirms': confirms,
                                       'held_A_did_not_start_generation': True})

                    def open_preferences():
                        parent = state()[0]
                        at = len(lines())
                        pulse(64)
                        wait(lambda text: state()[0] != parent and state()[2] > 0 and
                             'screen Run first frame attempted' in text[at:],
                             'native controller settings dialog')
                        return parent

                    parent = open_preferences()
                    pulse(8)  # deadzone
                    pulse(8)  # pointer speed
                    pulse(32)  # 600 -> 650
                    pulse(1)
                    settings_file = config / 'controller.ini'
                    wait(lambda text: settings_file.exists() and '650' in settings_file.read_text(),
                         'controller settings verified write')
                    wait(lambda text: state()[0] == parent, 'settings return to parent focus')
                    saved = settings_file.read_bytes()
                    parent = open_preferences()
                    pulse(32)  # pending Cursor
                    pulse(2)   # cancel retains Hybrid and persisted bytes
                    wait(lambda text: state()[0] == parent, 'settings cancel')
                    if settings_file.read_bytes() != saved:
                        raise RuntimeError('Cancel modified persisted controller settings')
                    parent = open_preferences()
                    pulse(32)  # Cursor
                    pulse(1)
                    wait(lambda text: state()[0] == parent and settings_file.read_text().split()[1] == '1',
                         'Cursor profile applied')
                    pulse(128)  # L3 recovers focus without a mouse.
                    at = len(lines())
                    pulse(1)
                    wait(lambda text: 'screen dispatch id=33 ' in text[at:], 'L3 restored native focus in Cursor profile')
                    pulse(2)
                    wait(lambda text: 'screen dispatch id=1 ' in text[at:] and
                         'screen Run first frame attempted' in text[text.rfind('screen dispatch id=1 '):],
                         'Cursor profile new-game cancellation')
                    parent = open_preferences()
                    pulse(256)  # reset pending values
                    pulse(1)
                    wait(lambda text: state()[0] == parent and settings_file.read_text().split() ==
                         ['1', '0', '5500', '600', '0', '0', '0', '0'], 'Reset defaults applied')
                    report.update(status='PASS', cycles=cycles,
                                  settings_apply_cancel_reset=True, cursor_focus_recovery=True,
                                  scope='raw pad only; five menu/new-game cycles and native settings dialog')
                if args.campaign:
                    report['status'] = 'RUNNING'
                    at = len(lines())
                    pulse(1)
                    wait(lambda text: 'screen dispatch id=33 ' in text[at:] and
                         'screen Run first frame attempted' in text[text.rfind('screen dispatch id=33 '):],
                         'campaign new-game settings')
                    select('PlayerName')
                    pulse(1)
                    wait(lambda text: 'HOST OSK fixture call=1 result=Accept' in text, 'player name OSK')
                    pulse(1)
                    wait(lambda text: 'HOST OSK fixture call=2 initial_matches=1 result=Cancel' in text,
                         'real TEdit retained Unicode player name on reopen')
                    report['player_name_unicode_reopen_cancel'] = True
                    select('Ok')
                    at = len(lines())
                    pulse(1)
                    wait(lambda text: 'screen dispatch id=3 ' in text[at:] and
                         'introduction status=continue-enabled' in text[at:], 'real world generation', 180)
                    report['world_generation_complete'] = True
                    if args.scene_cycles: capture(3, 'generation-ready')
                    if args.intro_hold_seconds:
                        deadline = time.monotonic() + args.intro_hold_seconds
                        while time.monotonic() < deadline:
                            if process.poll() is not None:
                                raise RuntimeError('Game exited while observing actual scrolling intro')
                            time.sleep(min(.1, max(0, deadline-time.monotonic())))
                        report['intro_observation_seconds'] = args.intro_hold_seconds
                        if args.scene_cycles: capture(3, 'generation-text-visible')
                    select('Ok')
                    at = len(lines())
                    pulse(1)
                    wait(lambda text: 'screen dispatch id=20 ' in text[at:], 'character introduction dialog')
                    ready_after = at
                    choices_taken = 0
                    for _ in range(8):
                        wait(lambda text: 'screen dispatch id=4 ' in text[at:] or
                             ('dialog choice ready' in text[ready_after:] and
                              any(node[2].startswith('DialogChoice') for node in graph()[2])),
                             'visible native character choice or hangar')
                        if 'screen dispatch id=4 ' in lines()[at:]:
                            break
                        available = [node for node in graph()[2] if node[2].startswith('DialogChoice')]
                        if args.scene_cycles and not choices_taken: capture(20, 'character-dialog')
                        select(min(available, key=lambda node: node[1][1])[2])
                        callbacks = lines().count('dialog choice callback complete')
                        ready_after = len(lines())
                        pulse(1)
                        wait(lambda text: text.count('dialog choice callback complete') > callbacks or
                             'screen dispatch id=4 ' in text[at:], 'original dialog choice callback')
                        choices_taken += 1
                    wait(lambda text: 'screen dispatch id=4 ' in text[at:] and
                         'screen Run first frame attempted' in text[text.rfind('screen dispatch id=4 '):],
                         'real hangar after character introduction')
                    report['native_dialog_choices'] = choices_taken
                    report['hangar_opened'] = True
                    if args.scene_cycles: capture(4, 'hangar')
                    select('ButTakeOff')
                    at = len(lines())
                    pulse(1)
                    wait(lambda text: 'screen dispatch id=16 ' in text[at:] and
                         'HOST map orders ready' in text[at:], 'real takeoff and star map', 90)
                    report.update(status='PASS', map_orders_ready=True,
                                  scope='raw pad campaign through Unicode OSK, generation, character choices, hangar and takeoff to map')
                    if args.scene_cycles:
                        report['status'] = 'RUNNING'
                        capture(16, 'map-initial')
                        for cycle in range(1, args.scene_cycles + 1):
                            select('PM_Ship'); at = len(lines()); pulse(1)
                            wait(lambda text: 'screen dispatch id=10 ' in text[at:] and
                                 'screen Run first frame attempted' in text[text.rfind('screen dispatch id=10 '):], 'ship overlay')
                            capture(10, f'cycle-{cycle}-ship')
                            select('Exit'); at = len(lines()); pulse(1)
                            wait(lambda text: 'screen dispatch id=16 ' in text[at:] and
                                 'HOST map orders ready' in text[at:], 'ship returns to map', 90)
                            capture(16, f'cycle-{cycle}-map-after-ship')
                            select('PM_Logo'); at = len(lines()); pulse(1)
                            wait(lambda text: 'screen dispatch id=25 ' in text[at:] and
                                 'screen Run first frame attempted' in text[text.rfind('screen dispatch id=25 '):], 'game menu')
                            select('Exit'); capture(25, f'cycle-{cycle}-menu-before-modal')
                            parent = state()[0]; pulse(1)
                            wait(lambda text: state()[0] != parent and state()[2] > 0, 'real exit confirmation')
                            capture(25, f'cycle-{cycle}-exit-confirmation')
                            pulse(2)
                            wait(lambda text: state()[0] == parent, 'cancel exit returns to same menu owner')
                            capture(25, f'cycle-{cycle}-menu-after-modal')
                            select('Resume'); at = len(lines()); pulse(1)
                            wait(lambda text: 'screen dispatch id=16 ' in text[at:] and
                                 'HOST map orders ready' in text[at:], 'menu returns to map', 90)
                            capture(16, f'cycle-{cycle}-map-after-menu')
                        report.update(status='PASS', scene_cycles=args.scene_cycles,
                                      scope='real campaign and repeated raw-pad ship/menu/exit-confirmation cancellation; frame analysis pending')
                    if args.save:
                        report['status'] = 'RUNNING'
                        report.update(save_world('Проба Ёж',
                            'HOST OSK fixture call=3 result=Accept',
                            'HOST OSK fixture call=4 initial_matches=1 result=Cancel'))
                        report.update(status='PASS', scope='raw pad campaign and original Unicode manual save after takeoff; reload pending')
            else:
                select('Load')
                at = len(lines())
                pulse(1)
                wait(lambda text: 'screen dispatch id=23 ' in text[at:] and
                     any(node[2] == 'Slot0' for node in graph()[2]), 'load UI copied slot')
                if args.planet_cycles: capture(23, 'load-manager')
                select('Slot0')
                pulse(1)
                select('ButLoad')
                at = len(lines())
                pulse(1)
                wait(lambda text: 'screen dispatch id=24 ' in text[at:] and restored_screen(text),
                     'fresh-process original load and gameplay', 90)
                wait(lambda text: any(row['phase'] == 'load' for row in checkpoints()), 'loaded world checkpoint')
                loaded = next(row for row in checkpoints() if row['phase'] == 'load')
                report.update(status='PASS', new_process_reload_verified=True,
                              loaded_copied_file=source_save.name, checkpoint_comparison_verified=False,
                              loaded_checkpoint=loaded, restored_screen=restored_screen(lines()),
                              scope='raw pad original load UI, copied save and fresh process')
                if args.expect_checkpoint:
                    expected = json.loads(args.expect_checkpoint.read_text())
                    if expected['manual_save_sha256'] != source_digest:
                        raise RuntimeError('Expected checkpoint belongs to a different save file')
                    previous = expected['saved_checkpoint']
                    diff = {key: [previous.get(key), value] for key, value in loaded.items()
                            if key != 'phase' and previous.get(key) != value}
                    report['checkpoint_diff'] = diff
                    if diff:
                        raise RuntimeError('Loaded world checkpoint differs from saved state')
                    report['checkpoint_comparison_verified'] = True
                    capture(report['restored_screen'], 'restored-save-screen')
                if args.planet_departure:
                    if report['restored_screen'] != 6 or not loaded['planet']:
                        raise RuntimeError('Planet departure requires a genuine uninhabited planet state')
                    select('ButTakeoff')
                    at = len(lines()); pulse(1)
                    wait(lambda text: 'screen dispatch id=16 ' in text[at:] and
                         bool(checkpoints('E2E515_FLIGHT|')), 'original takeoff from the landed planet', 120)
                    departure = checkpoints('E2E515_FLIGHT|')[-1]
                    if departure['planet'] or departure['star'] != loaded['star'] or departure['turn'] < loaded['turn']:
                        raise RuntimeError('Planet takeoff did not return to space in the same system')
                    capture(16, 'system-return-from-landed-planet')
                    report.update(planet_departure_verified=True, departure=departure,
                                  scope='fresh-process reload of the landed planet and original takeoff via raw gamepad')
                if args.ship_storage:
                    def storage_state():
                        match = re.search(r'ship storage first=(\d+) held_medicine=(\d+) cargo_medicine=(\d+)', read_focus())
                        return tuple(map(int, match.groups())) if match else None

                    def focused_storage():
                        _, selection, nodes = graph()
                        return any(node[0] == selection and node[2].startswith('Storage_') for node in nodes)

                    report['status'] = 'RUNNING'
                    if report['restored_screen'] != 4:
                        raise RuntimeError('Warehouse scenario requires a save restored to the hangar')
                    select('PM_Ship')
                    pulse(1)
                    wait(lambda _text: storage_state() is not None, 'docked ship equipment screen')
                    select('Storage_0i')
                    baseline = storage_state()[2]
                    capture(10, 'warehouse-first-window')
                    pulse(4096)
                    wait(lambda _text: storage_state() == (3, 0, baseline) and focused_storage(),
                         'R scrolls the warehouse and keeps focus there')
                    capture(10, 'warehouse-next-window')
                    pulse(2048)
                    wait(lambda _text: storage_state() == (0, 0, baseline) and focused_storage(),
                         'L returns to the first warehouse window')
                    pulse(4096)
                    wait(lambda _text: storage_state() == (3, 0, baseline), 'R reopens the next warehouse window')
                    select('Storage_18i')
                    pulse(1)
                    wait(lambda _text: (value := storage_state()) and value[0] == 3 and value[1] > 0 and
                         value[2] == baseline, 'original warehouse pickup')
                    quantity = storage_state()[1]
                    select('S_0z')
                    pulse(1)
                    if quantity > 1:
                        wait(lambda _text: ((value := storage_state()) and value[1:] == (0, baseline + quantity)) or
                             any(node[2] == 'Ok' for node in graph()[2]), 'warehouse transfer or original quantity dialog')
                        if storage_state() is None:
                            select('Ok')
                            pulse(1)
                    wait(lambda _text: (value := storage_state()) and value[1:] == (0, baseline + quantity),
                         'original transfer to ship cargo')
                    capture(10, 'warehouse-medicine-in-cargo')
                    pulse(2)
                    wait(lambda _text: storage_state() is None, 'return to the hangar')
                    capture(4, 'warehouse-back-in-hangar')
                    report.update(status='PASS', warehouse=dict(offsets=[0, 3, 0, 3], medicines_before=baseline,
                                  medicines_after=baseline + quantity, transferred_quantity=quantity),
                                  scope='original warehouse scrolling and transfer from a seeded copied docked save')
                if args.hangar_service:
                    def service_state(phase):
                        return next((row for row in checkpoints('E2E515_HANGAR|') if row['phase'] == phase), None)

                    report['status'] = 'RUNNING'
                    if report['restored_screen'] != 4:
                        raise RuntimeError('Hangar service probe requires a save restored to the hangar')
                    before = service_state('load')
                    if not before or not (before['hull'] < before['max_hull'] and before['fuel'] < before['max_fuel'] and
                                          before['repair_cost'] > 0 and before['refuel_cost'] > 0 and
                                          before['money'] >= before['repair_cost'] + before['refuel_cost']):
                        raise RuntimeError(f'Hangar fixture is not eligible for both paid services: {before}')
                    capture(4, 'hangar-service-before')
                    select('ButRepair')
                    pulse(1)
                    wait(lambda _text: service_state('hangar-repair'), 'original repair handler')
                    repaired = service_state('hangar-repair')
                    if (repaired['hull'] != before['max_hull'] or repaired['fuel'] != before['fuel'] or
                            repaired['money'] != before['money'] - before['repair_cost'] or repaired['refuel_cost'] <= 0):
                        raise RuntimeError(f'Repair did not restore hull and charge the quoted price: {repaired}')
                    capture(4, 'hangar-service-repaired')
                    select('ButRefuel')
                    pulse(1)
                    wait(lambda _text: service_state('hangar-refuel'), 'original refuel handler')
                    refueled = service_state('hangar-refuel')
                    if (refueled['fuel'] != repaired['max_fuel'] or refueled['hull'] != repaired['hull'] or
                            refueled['money'] != repaired['money'] - repaired['refuel_cost']):
                        raise RuntimeError(f'Refuel did not fill the tank and charge the quoted price: {refueled}')
                    wait(lambda _text: not any(node[2] in ('ButRepair', 'ButRefuel') for node in graph()[2]),
                         'service buttons leave focus when the hull and tank are full')
                    capture(4, 'hangar-service-refueled')
                    report.update(status='PASS', hangar_service=dict(before=before, repaired=repaired, refueled=refueled),
                                  scope='loaded host fixture with seeded hull wear and low fuel, original service handlers via raw gamepad')
                if args.ship_inventory:
                    def held_inventory_item():
                        match = re.search(r'ship inventory held_kind=(\d+) held_item=(\d+)', read_focus())
                        return tuple(map(int, match.groups())) if match else None

                    def ship_item_info():
                        match = re.search(r'ship item info visible=([01]) requested=([01]) key=(\d+)', read_focus())
                        return tuple(map(int, match.groups())) if match else (0, 0, 0)

                    def cargo_slots():
                        return {node[2] for node in graph()[2] if re.fullmatch(r'S_[0-5]z', node[2])}

                    def compact_hold_offset():
                        match = re.search(r'ship cargo first=(\d+)', read_focus())
                        return int(match[1]) if match else None

                    def confirm_inventory(name):
                        select(name)
                        pulse(1)

                    report['status'] = 'RUNNING'
                    if report['restored_screen'] == 4:
                        confirm_inventory('ButTakeOff')
                        wait(lambda text: any(node[2] == 'PM_Ship' for node in graph()[2]) and
                             'HOST map orders ready' in text, 'takeoff from copied hangar', 90)
                    elif report['restored_screen'] != 16:
                        raise RuntimeError('Ship inventory probe requires a hangar or star-system save')
                    confirm_inventory('PM_Ship')
                    wait(lambda _text: held_inventory_item() == (0, 0), 'real ship inventory')
                    capture(10, 'ship-inventory-original')
                    occupied = cargo_slots()
                    devices = [node[2] for node in graph()[2] if
                               re.fullmatch(r'S_(?:Radar|Scaner|RepairRobot)_0z', node[2])]
                    if not devices:
                        raise RuntimeError('Copied ship fixture needs an installed radar, scanner or repair robot')
                    device = sorted(devices)[0]
                    select(device)
                    pulse(2048)
                    _, selected, nodes = graph()
                    if compact_hold_offset() != 0 or not any(node[0] == selected and node[2] == device for node in nodes):
                        raise RuntimeError('L at the start of the hold changed scroll offset or selected equipment')
                    pulse(256)
                    wait(lambda _text: ship_item_info()[:2] == (1, 1), 'original equipment information')
                    info_key = ship_item_info()[2]
                    capture(10, 'ship-inventory-equipped-item-info')
                    if ship_item_info() != (1, 1, info_key):
                        raise RuntimeError('Equipment information did not persist for the focused device')
                    pulse(256)
                    wait(lambda _text: ship_item_info() == (0, 0, 0), 'X closes equipment information')
                    confirm_inventory(device)
                    wait(lambda _text: bool(held_inventory_item() and held_inventory_item()[0] == 2 and
                         held_inventory_item()[1]), 'original equipment pickup')
                    item_id = held_inventory_item()[1]
                    destinations = sorted(cargo_slots() - occupied)
                    if not destinations:
                        raise RuntimeError('Copied ship fixture needs a visible free cargo slot')
                    destination = destinations[0]
                    confirm_inventory(destination)
                    wait(lambda _text: held_inventory_item() == (0, 0) and destination in cargo_slots() and
                         all(node[2] != device for node in graph()[2]), 'device moved into cargo')
                    capture(10, 'ship-inventory-in-cargo')
                    select(destination)
                    pulse(256)
                    wait(lambda _text: ship_item_info() == (1, 1, info_key), 'same device information in cargo')
                    capture(10, 'ship-inventory-cargo-item-info')
                    confirm_inventory(destination)
                    wait(lambda _text: held_inventory_item() == (2, item_id), 'same device picked up from cargo')
                    confirm_inventory(device)
                    wait(lambda _text: held_inventory_item() == (0, 0) and destination not in cargo_slots() and
                         any(node[2] == device for node in graph()[2]), 'device reinstalled into its original slot')
                    confirm_inventory(device)
                    wait(lambda _text: held_inventory_item() == (2, item_id), 'same device picked up again')
                    pulse(2)
                    wait(lambda _text: held_inventory_item() == (0, 0) and
                         any(node[2] == device for node in graph()[2]), 'Cancel restores the original device')
                    capture(10, 'ship-inventory-restored')
                    if args.ship_inventory_scroll:
                        installed = sorted(node[2] for node in graph()[2] if re.fullmatch(
                            r'S_(?:Weapon|Radar|Scaner|RepairRobot|CargoHook|FuelTanks|Engine)_\d+z', node[2]))
                        transfers = []
                        for slot in installed:
                            if len(cargo_slots()) >= 6:
                                break
                            occupied = cargo_slots()
                            confirm_inventory(slot)
                            wait(lambda _text: bool(held_inventory_item() and held_inventory_item()[0] == 2 and
                                 held_inventory_item()[1]), f'pick up {slot} to fill the hold')
                            device_id = held_inventory_item()[1]
                            available = sorted(cargo_slots() - occupied)
                            if not available:
                                raise RuntimeError(f'No empty cargo cell for {slot}')
                            cell = available[0]
                            confirm_inventory(cell)
                            wait(lambda _text: held_inventory_item() == (0, 0) and cell in cargo_slots() and
                                 all(node[2] != slot for node in graph()[2]), f'move {slot} into the hold')
                            transfers.append(dict(item=device_id, slot=slot, cargo=cell))
                        if len(cargo_slots()) != 6:
                            raise RuntimeError('Fixture could not fill all six visible cargo slots')
                        capture(10, 'ship-cargo-first-window')
                        pulse(4096)
                        wait(lambda _text: compact_hold_offset() == 1, 'R advances the full cargo window')
                        capture(10, 'ship-cargo-next-window')
                        pulse(2048)
                        wait(lambda _text: compact_hold_offset() == 0, 'L returns to the first cargo window')
                        capture(10, 'ship-cargo-restored-window')
                        report['compact_hold_scroll'] = dict(transfers=transfers, offsets=[0, 1, 0])
                    pulse(2)
                    wait(lambda _text: held_inventory_item() is None, 'Cancel leaves the ship screen')
                    capture(16, 'ship-inventory-back-in-system')
                    report.update(status='PASS', equipment_roundtrip=dict(slot=device, cargo=destination, item=item_id),
                                  item_information_verified=True,
                                  scope='original item information, equipment removal, cargo transfer, reinstallation and Cancel via raw gamepad')
                if args.planet_cycles:
                    if report['restored_screen'] != 5:
                        raise RuntimeError('Planet tour requires an original inhabited-planet save')
                    report['status'] = 'RUNNING'
                    capture(5, 'planet-initial')
                    trace = []
                    route = [('PP_Shop', 8, 'equipment'), ('PP_Goods', 34, 'goods'),
                             ('PP_Info', 28, 'info'), ('PP_Hangar', 4, 'hangar'),
                             ('ButClose', 5, 'planet')]
                    for cycle in range(1, args.planet_cycles + 1):
                        for button, screen, name in route:
                            select(button); parent = state()[0]; pulse(1)
                            wait(lambda text, parent=parent: state()[0] != parent and state()[2] > 0,
                                 'planet panel transition to ' + name, 90)
                            # Re-entry does not always emit the dispatch marker.
                            # The requested present below verifies the real top
                            # registered owner, not an inferred log substring.
                            capture(screen, f'planet-cycle-{cycle}-{name}')
                            trace.append(dict(cycle=cycle, button=button, screen=screen))
                    report.update(status='PASS', planet_cycles=args.planet_cycles, planet_transitions=trace,
                                  scope='copied real planet save, raw-pad equipment/goods/info/hangar/planet transitions; image analysis pending')
                if args.trade_dialog:
                    if report['restored_screen'] != 5:
                        raise RuntimeError('Trade dialog probe requires an original inhabited-planet save')
                    report['status'] = 'RUNNING'
                    select('PP_Goods'); at = len(lines()); pulse(1)
                    wait(lambda text: 'screen dispatch id=34 ' in text[at:] and
                         'screen Run first frame attempted' in text[text.rfind('screen dispatch id=34 '):], 'real goods shop')
                    capture(34, 'goods-before-quantity')
                    available = [node[2] for node in graph()[2] if re.fullmatch(r'Tov[0-7]', node[2])]
                    if not available:
                        raise RuntimeError('Real market rows are absent from native focus graph')
                    select(sorted(available)[0]); parent = state()[0]; at = len(lines())
                    pulse(1, .9)
                    wait(lambda text: state()[0] != parent and
                         {'Close', 'Ok'}.issubset({node[2] for node in graph()[2]}),
                         'original quantity dialog; held A must not accept it')
                    if next(node[2] for node in graph()[2] if node[0] == state()[1]) != 'Ok':
                        raise RuntimeError('Quantity dialog did not focus its original acceptance button')
                    confirms = lines()[at:].count('controller native action=Confirm ')
                    if confirms != 1:
                        raise RuntimeError(f'Expected one goods Confirm across dialog change, observed {confirms}')
                    report['trade_native_confirms'] = confirms
                    capture(34, 'goods-quantity-dialog')
                    pulse(2); wait(lambda text: state()[0] == parent, 'quantity Cancel restores same goods owner')
                    capture(34, 'goods-after-cancel')
                    wait(lambda text: any(row['phase'] == 'trade-quantity-after' for row in checkpoints()),
                         'trade Cancel world checkpoint')
                    before = next(row for row in checkpoints() if row['phase'] == 'trade-quantity-before')
                    after = next(row for row in checkpoints() if row['phase'] == 'trade-quantity-after')
                    differences = {key: [before.get(key), value] for key, value in after.items()
                                   if key != 'phase' and before.get(key) != value}
                    report['trade_checkpoint_diff'] = differences
                    if differences:
                        raise RuntimeError('Quantity Cancel changed the recorded game state')
                    report.update(status='PASS', trade_quantity_cancel=True,
                                  scope='raw pad market row opens original quantity dialog, held A suppressed, B cancels')
                    if args.trade_roundtrip:
                        def trades():
                            return [json.loads(line.split('|', 1)[1]) for line in
                                    (stage / 'stderr.log').read_text(errors='replace').splitlines()
                                    if line.startswith('E2E515_TRADE|') and line.endswith('}')]

                        def quantity():
                            matches = list(re.finditer(r'controller quantity value=(\d+) minimum=(\d+) maximum=(\d+) limit=(\d+)', lines()))
                            return tuple(map(int, matches[-1].groups())) if matches else None

                        market_row = sorted(available)[0]
                        operations = []
                        for operation, row_name in [('buy', market_row), ('sell', 'Tov' + str(10 + int(market_row[3:])) )]:
                            select(row_name); parent = state()[0]; records = len(trades())
                            pulse(1)
                            wait(lambda text: state()[0] != parent and
                                 {'Close', 'Ok'}.issubset({node[2] for node in graph()[2]}), operation + ' quantity dialog')
                            raw(32, 0)
                            wait(lambda text: quantity() is not None and quantity()[0] == quantity()[2],
                                 operation + ' quantity reaches original maximum', 40)
                            raw(0)
                            pulse(32, 0)
                            if quantity()[0] != quantity()[2]:
                                raise RuntimeError('Quantity moved above its original maximum')
                            # Exercise the original minimum clamp via real repeated pad input.
                            raw(16, 0)
                            wait(lambda text: quantity() is not None and quantity()[0] == quantity()[1] == 0,
                                 operation + ' quantity reaches original minimum', 40)
                            raw(0)
                            pulse(16, 0)
                            if quantity()[0] != 0:
                                raise RuntimeError('Quantity moved below its original minimum')
                            pulse(32, 0)
                            if quantity()[0] != 1:
                                raise RuntimeError('Right pad step did not select exactly one unit')
                            capture(34, operation + '-one-unit')
                            pulse(1)
                            wait(lambda text: state()[0] == parent and len(trades()) >= records + 2,
                                 operation + ' transaction completes in original shop', 60)
                            before, after = trades()[records:records + 2]
                            changed = [(old, new) for old, new in zip(before['goods'], after['goods']) if old != new]
                            cargo_changes = [(old, new) for old, new in changed if old['cargo'] != new['cargo']]
                            if len(cargo_changes) != 1:
                                raise RuntimeError(operation + ' did not change exactly one cargo good')
                            old, new = cargo_changes[0]
                            direction = 1 if operation == 'buy' else -1
                            price = old[operation]
                            if (new['cargo'] != old['cargo'] + direction or
                                    new['stock'] != old['stock'] - direction or
                                    after['money'] != before['money'] - direction * price or
                                    after['free_space'] != before['free_space'] - direction):
                                raise RuntimeError(operation + ' money/cargo/stock/free-space conservation failed')
                            if any(a != b for a, b in zip(before['goods'], after['goods']) if a['id'] != old['id']):
                                raise RuntimeError(operation + ' changed unrelated goods')
                            if operations and old['id'] != operations[0]['good']:
                                raise RuntimeError('Sale selected a different good after purchase')
                            operations.append(dict(operation=operation, good=old['id'], quantity=1,
                                                   price=price, minimum_clamp_verified=True,
                                                   maximum_clamp_verified=True, before=before, after=after))
                            capture(34, operation + '-completed')
                        report.update(status='PASS', trade_roundtrip=operations,
                                      scope='copied save, original one-unit purchase and sale, numeric conservation; hardware pending')
                if args.system_scan:
                    report['status'] = 'RUNNING'
                    enter_system_map(report['restored_screen'])
                    scan_fixture = 'E2E515_SCAN_FIXTURE|'
                    wait(lambda _text: bool(checkpoints(scan_fixture)), 'prepared real ship within radar range')
                    target = checkpoints(scan_fixture)[-1]
                    report['scanner_fixture'] = target
                    select('PS_Scaner'); pulse(1)
                    wait(lambda _text: 'system scanner armed=1\n' in read_focus(), 'original scanner mode is armed')
                    seen = set()
                    for _ in range(24):
                        pulse(4096)
                        snapshot = read_focus()
                        match = re.search(r'^system target kind=1 id=(\d+) .* selected=1$', snapshot, re.MULTILINE)
                        if match:
                            chosen = int(match[1])
                            if chosen == target['id']:
                                break
                            if chosen in seen:
                                raise RuntimeError(f'Scanner skipped the fixture ship among {sorted(seen)}')
                            seen.add(chosen)
                    else:
                        raise RuntimeError('No fixture ship was selected with the scanner armed')
                    capture(16, 'system-scanner-target')
                    at = len(lines()); pulse(1)
                    wait(lambda text: 'screen dispatch id=12 ' in text[at:] and
                         f"system scanner result={target['id']}\n" in read_focus(),
                         'original scanner inspects the chosen ship', 120)
                    capture(12, 'system-scanner-result')
                    at = len(lines()); pulse(2)
                    wait(lambda text: 'screen dispatch id=16 ' in text[at:] and
                         'system scanner armed=0\n' in read_focus(), 'B returns from scanner to orders')
                    capture(16, 'system-scanner-return')
                    report.update(status='PASS', scanned_ship=target['id'],
                                  scope='original scanner arming, target selection, inspection and return by raw gamepad')
                if args.system_targets:
                    def target_state():
                        match = re.search(r'^system target kind=(\d+) id=(\d+) player=(\d+) order=(\d+) '
                                          r'landing=(\d+) selected=([01])$', read_focus(), re.MULTILINE)
                        return tuple(map(int, match.groups())) if match else None

                    def docking_state():
                        match = re.search(r'^system docking current=(\d+) target=(\d+)$',
                                          read_focus(), re.MULTILINE)
                        return tuple(map(int, match.groups())) if match else None

                    report['status'] = 'RUNNING'
                    if args.system_docking:
                        if report['restored_screen'] != 4:
                            raise RuntimeError('Docking requires a station hangar save')
                        wait(lambda _text: (value := docking_state()) and value[0], 'initial native docked station')
                        initial_station = docking_state()[0]
                    enter_system_map(report['restored_screen'])
                    wait(lambda _text: target_state(), 'original system-map object state')
                    before = target_state()
                    pulse(4096)
                    wait(lambda _text: (value := target_state()) and value[0] and value[-1],
                         'R exposes native object information')
                    first = target_state()
                    pulse(4096)
                    wait(lambda _text: (value := target_state()) and value[:2] != first[:2] and value[-1],
                         'R advances to another object')
                    second = target_state()
                    pulse(2048)
                    wait(lambda _text: target_state() == first, 'L returns to the previous native object')
                    capture(16, 'system-selected-object')

                    def find_system_target(predicate):
                        seen = set()
                        for _ in range(40):
                            current = target_state()
                            if current and current[-1] and predicate(current):
                                return current
                            if current and current[-1]:
                                if current[:2] in seen:
                                    break
                                seen.add(current[:2])
                            pulse(4096)
                        raise RuntimeError(f'No requested visible object among {sorted(seen)}')

                    own_ship = find_system_target(lambda value: value[0] == 1 and value[1] == value[2])
                    if own_ship[3:5] != before[3:5] or second[3:5] != before[3:5]:
                        raise RuntimeError('Cycling system-map objects changed the ship order')
                    at = len(lines()); pulse(8192)
                    wait(lambda text: 'screen dispatch id=10 ' in text[at:] and state()[2] > 0,
                         'Y invokes native ship inspection on the selected object')
                    capture(10, 'system-selected-ship-inspection')
                    at = len(lines()); pulse(2)
                    wait(lambda text: 'screen dispatch id=16 ' in text[at:] and target_state(),
                         'B returns from ship inspection to system map')
                    if args.system_docking:
                        find_system_target(lambda value: value[:2] == (1, initial_station))
                        capture(16, 'system-selected-station')
                        pulse(1)
                        wait(lambda _text: docking_state() == (0, initial_station) and
                             (value := target_state()) and value[3] == 2 and not value[-1],
                             'original docking order points to the chosen station')
                        report['docking_order_verified'] = initial_station
                        capture(16, 'system-station-docking-order')
                        at = len(lines())
                        select('PM_EndTurn'); pulse(1)
                        wait(lambda text: 'screen dispatch id=20 ' in text[at:] and
                             (value := docking_state()) and value[0] == initial_station,
                             'native station arrival with the selected station as DockedTo', 120)
                        capture(20, 'system-docked-at-station')
                        select('PR_Hangar')
                        at = len(lines()); pulse(1)
                        wait(lambda text: restored_screen(text[at:]) == 4 and
                             (value := docking_state()) and value[0] == initial_station,
                             'original hangar opens at the same station', 120)
                        capture(4, 'system-docked-station-hangar')
                        report.update(status='PASS', station_docking_verified=initial_station,
                                      scope='native station takeoff, selection, docking and hangar via raw gamepad')
                    else:
                        planet = find_system_target(lambda value: value[0] == 2)
                        capture(16, 'system-selected-planet')
                        pulse(1)
                        wait(lambda _text: (value := target_state()) and value[3:5] == (2, planet[1]) and not value[-1],
                             'A issues the original landing order for the selected planet')
                        capture(16, 'system-selected-planet-order')
                        report.update(system_targets=dict(first=first[:2], second=second[:2],
                                                          inspected_ship=own_ship[1], landing_planet=planet[1]),
                                      scope='original system-map object information, ship inspection and landing order via raw gamepad')
                        if args.system_landing:
                            def map_turns():
                                return checkpoints('E2E515_FLIGHT|')

                            wait(lambda _text: bool(map_turns()), 'initial world state before executing landing')
                            previous_turn = map_turns()[-1]['turn']
                            report['landing_order_turn'] = previous_turn
                            trace = report.setdefault('landing_intermediate_turns', [])
                            for _ in range(10):
                                at = len(lines())
                                select('PM_EndTurn'); pulse(1)
                                observed = wait(
                                    lambda text: restored_screen(text[at:]) in (5, 6) or
                                    ((turns := map_turns()) and turns[-1]['turn'] > previous_turn),
                                    'original turn advances or opens the landed planet', 120)
                                landed_screen = restored_screen(observed[at:])
                                if landed_screen in (5, 6):
                                    break
                                current = map_turns()[-1]
                                previous_turn = current['turn']
                                trace.append(current)
                            else:
                                raise RuntimeError('Original ship did not reach the selected planet in ten turns')
                            capture(landed_screen, 'system-landed-on-planet')
                            saved = save_world(landing_save_name,
                                               'HOST OSK save fixture call=1 result=Accept',
                                               'HOST OSK save fixture call=2 initial_matches=1 result=Cancel')
                            checkpoint = saved['saved_checkpoint']
                            if checkpoint['planet'] != planet[1] or checkpoint['ship'] != own_ship[1] or (
                                    checkpoint['turn'] <= loaded['turn'] or checkpoint['star'] != loaded['star']):
                                raise RuntimeError('The newly saved world does not match the ordered landing')
                            saved.pop('new_process_reload_verified')
                            report.update(saved, landed_screen=landed_screen, landing_arrival_turn=checkpoint['turn'],
                                          landing_verified=True,
                                          scope='original system-map selection, turns, planet arrival and persisted world via raw gamepad')
                        report['status'] = 'PASS'
                if args.system_camera:
                    def camera_state():
                        match = re.search(r'^system camera x=(-?\d+) y=(-?\d+) ship_x=(-?\d+) ship_y=(-?\d+) '
                                          r'order=(\d+) focus=([01])$', read_focus(), re.MULTILINE)
                        return tuple(map(int, match.groups())) if match else None

                    report['status'] = 'RUNNING'
                    enter_system_map(report['restored_screen'])
                    wait(lambda _text: camera_state(), 'initial original system camera')
                    before = camera_state()
                    at = len(lines())
                    raw(1024, .11, (640, 350))
                    raw(1024, .11, (850, 430))
                    raw(0)
                    wait(lambda text: 'HOST native map swipe moved=1 ship_order_preserved=1' in text[at:] and
                         (value := camera_state()) and value[:2] != before[:2] and value[-1] == 0,
                         'touch swipe moves camera while preserving the original ship order')
                    panned = camera_state()
                    capture(16, 'system-camera-panned')
                    pulse(16384)
                    wait(lambda _text: (value := camera_state()) and value[:2] == value[2:4] and
                         value[2:5] == before[2:5] and value[-1] == 0,
                         'Minus centers the camera without moving the ship or changing its order')
                    centered = camera_state()
                    capture(16, 'system-camera-centered')
                    report.update(status='PASS', system_camera=dict(before=before, panned=panned, centered=centered),
                                  scope='original system camera pan and gamepad recenter in pointer mode')
                if args.galaxy_pad:
                    def galaxy_state():
                        snapshot = stage / 'galaxy.json'
                        return json.loads(snapshot.read_text()) if snapshot.exists() else {}

                    report['status'] = 'RUNNING'
                    enter_system_map(report['restored_screen'])
                    select('PM_Gal')
                    pulse(1)
                    wait(lambda _text: bool(galaxy_state()), 'original galaxy map state')
                    start = galaxy_state()
                    if start['selected'] != start['star'] or not start['jump_disabled']:
                        raise RuntimeError('Galaxy fixture needs a player without an existing route')
                    capture(18, 'galaxy-pad-current-star')
                    pulse(4096)
                    wait(lambda _text: galaxy_state()['selected'] != start['star'], 'R selects another visible star')
                    target = galaxy_state()['selected']
                    if target not in {star['id'] for star in start['stars']}:
                        raise RuntimeError('Controller chose a star absent from the original visible galaxy')
                    capture(18, 'galaxy-pad-target')
                    pulse(2048)
                    wait(lambda _text: galaxy_state()['selected'] == start['star'], 'L returns to the preceding star')
                    pulse(4096)
                    wait(lambda _text: galaxy_state()['selected'] == target, 'R selects the same target again')
                    pulse(8192)
                    wait(lambda _text: (value := galaxy_state())['selected'] == start['star'] and value['jump_disabled'],
                         'Y clears unconfirmed route preview')
                    capture(18, 'galaxy-pad-cleared')
                    pulse(2)
                    wait(lambda _text: any(node[2] == 'PM_Gal' for node in graph()[2]) and
                         not any(node[2] == 'ButExit' for node in graph()[2]), 'B returns from the galaxy')
                    capture(16, 'galaxy-pad-back-in-system')
                    report.update(status='PASS', galaxy_pad=dict(current=start['star'], target=target),
                                  scope='original galaxy selection, reversible navigation and preview reset via raw gamepad')
                if args.interstellar:
                    report['status'] = 'RUNNING'
                    if report['restored_screen'] == 5:
                        select('PP_Hangar'); parent = state()[0]; pulse(1)
                        wait(lambda text: state()[0] != parent and any(node[2] == 'ButTakeOff' for node in graph()[2]),
                             'flight hangar')
                    elif not args.interstellar_pad or report['restored_screen'] != 4:
                        raise RuntimeError('Flight route requires an inhabited-planet or gamepad hangar fixture')
                    select('ButTakeOff'); at = len(lines()); pulse(1)
                    wait(lambda text: 'HOST map orders ready' in text[at:], 'takeoff completes into real orders mode', 180)
                    capture(16, 'flight-origin-map')
                    select('PM_Gal'); parent = state()[0]; pulse(1)
                    snapshot = stage / 'galaxy.json'
                    wait(lambda text: state()[0] != parent and snapshot.exists(), 'original galaxy map and projected stars', 120)
                    capture(18, 'flight-galaxy-targets')
                    galaxy = json.loads(snapshot.read_text())
                    candidates = [star for star in galaxy['stars'] if star['id'] != galaxy['star'] and
                                  0 < star['distance'] <= galaxy['jump_range'] and
                                  (args.interstellar_pad or (32 <= star['x'] < 1248 and 32 <= star['y'] < 608))]
                    if not candidates:
                        raise RuntimeError('Original fixture has no visible reachable star for this input route')
                    if args.interstellar_pad:
                        by_id = {star['id']: star for star in candidates}
                        visited = [galaxy['selected']]
                        for _ in range(len(galaxy['stars'])):
                            pulse(4096)
                            wait(lambda _text: json.loads(snapshot.read_text())['selected'] != visited[-1],
                                 'R advances through original visible stars')
                            selected = json.loads(snapshot.read_text())['selected']
                            if selected in visited:
                                raise RuntimeError('Galaxy selection wrapped before a reachable star was found')
                            visited.append(selected)
                            if selected in by_id:
                                target = by_id[selected]
                                break
                        else:
                            raise RuntimeError('Gamepad found no reachable star among the visible targets')
                        report['flight_pad_selection'] = visited
                    else:
                        target = min(candidates, key=lambda star: (star['distance'], star['id']))
                        raw(1024, .17, (target['x'], target['y'])); raw(0)
                        wait(lambda _text: json.loads(snapshot.read_text())['selected'] == target['id'],
                             'original touch selects requested star')
                    report.update(flight_origin=galaxy['star'], flight_target=target)
                    if json.loads(snapshot.read_text())['jump_disabled']:
                        raise RuntimeError('Original jump button remains disabled for selected star')
                    capture(18, 'flight-galaxy-selected')
                    def flights():
                        return [json.loads(line.split('|', 1)[1]) for line in
                                (stage / 'stderr.log').read_text(errors='replace').splitlines()
                                if line.startswith('E2E515_FLIGHT|') and line.endswith('}')]
                    count = len(flights())
                    select('ButJump'); pulse(1)
                    wait(lambda text: len(flights()) > count, 'original jump order returns to map', 180)
                    trace = flights()
                    for _ in range(30):
                        current = flights()[-1]
                        if current['star'] == target['id'] and not current['hyperspace']:
                            break
                        count = len(flights())
                        select('PM_EndTurn'); pulse(1)
                        wait(lambda text: len(flights()) > count, 'original flight turn returns to orders', 180)
                        trace = flights()
                    else:
                        raise RuntimeError('Original flight did not arrive in selected star within 30 real turns')
                    arrived = flights()[-1]
                    if arrived['star'] == galaxy['star'] or arrived['turn'] <= loaded['turn']:
                        raise RuntimeError('Flight did not change the actual player star and turn')
                    capture(16, 'flight-arrived-map')
                    report.update(interstellar_arrival_verified=True, flight_trace=trace,
                                  flight_arrived_turn=arrived['turn'])
                if args.advance_turns:
                    if report['restored_screen'] not in (4, 5, 6, 16):
                        raise RuntimeError('This turn scenario requires a docked/planet/map state')
                    map_mode = report['restored_screen'] == 16
                    def observed_map_turns():
                        return [json.loads(line.split('|',1)[1]) for line in
                                (stage/'stderr.log').read_text(errors='replace').splitlines()
                                if line.startswith('E2E515_FLIGHT|') and line.endswith('}')]
                    if map_mode:
                        capture(16,'command-map-before')
                        report['map_command_before'] = observed_map_turns()[-1]
                        if args.map_move:
                            at=len(lines())
                            raw(1024,touch=args.map_move);raw(0)
                            raw(1024,touch=args.map_move);raw(0)
                            wait(lambda text:'HOST native map tap committed' in text[at:] and
                                 re.search(r'event=map-state .*order=1 ',text[at:]),'original move order accepted')
                            capture(16,'command-map-move-accepted')
                            report['map_move_tap']=args.map_move
                    elif args.map_move:
                        raise RuntimeError('--map-move fixture did not restore the map')
                    for turn in range(loaded['turn'] + 1, loaded['turn'] + args.advance_turns + 1):
                        callbacks = lines().count('turn operation=end-turn-ui')
                        select('PM_EndTurn'); pulse(1)
                        if map_mode:
                            wait(lambda text: bool(observed_map_turns()) and observed_map_turns()[-1]['turn']==turn,
                                 f'actual map model reaches {turn}',90)
                            capture(16,'command-map-after-'+str(turn))
                        else:
                            wait(lambda text: f'hangar_end_turn_done turn={turn}' in text or
                                 text.count('turn operation=end-turn-ui') > callbacks,
                                 f'original end-turn handler reaches {turn}', 90)
                    report['turns_advanced'] = args.advance_turns
                    if map_mode:
                        report['map_command_after'] = observed_map_turns()[-1]
                        report['map_command_actual_turn_verified'] = True
                if args.resave_name:
                    report.update(save_world(args.resave_name,
                        'HOST OSK save fixture call=1 result=Accept',
                        'HOST OSK save fixture call=2 initial_matches=1 result=Cancel'))
                    if report['saved_checkpoint']['turn'] != report.get('flight_arrived_turn', loaded['turn']) + args.advance_turns:
                        raise RuntimeError('Saved turn does not match the requested actual turn advance')
                    report.update(status='PASS', scope='recovered real state, native end-turns and original manual resave UI')
                if args.normal_exit:
                    if report['restored_screen'] != 16:
                        raise RuntimeError('--normal-exit fixture did not restore the map')
                    select('PM_Logo'); at = len(lines()); pulse(1)
                    wait(lambda text: 'screen dispatch id=25 ' in text[at:] and
                         any(node[2] == 'Exit' for node in graph()[2]), 'original in-game menu')
                    select('Exit'); parent = state()[0]; pulse(1)
                    accept_exit_confirmation(parent)
                    at = len(lines()); pulse(1)
                    wait(lambda text: 'screen dispatch id=1 ' in text[at:] and
                         any(node[2] == 'Exit' for node in graph()[2]), 'native campaign exit to main menu', 90)
                    report.update(normal_shutdown_verified=True,
                                  normal_shutdown_seconds=quit_main_menu_with_pad(),
                                  normal_shutdown_route='map -> game menu -> accept -> main menu -> quit -> accept',
                                  status='PASS')
        except Exception as error:
            report.update(status='FAIL', error=str(error))
        finally:
            report['stopped_by_runner'] = process.poll() is None
            if report['stopped_by_runner']:
                process.kill()
            process.wait()
            report['returncode'] = process.returncode
            if focus_path.exists():
                shutil.copyfile(focus_path, stage / 'focus.txt')
    report['source_configs_unchanged'] = all(
        hashlib.sha256((args.config_root / name).read_bytes()).hexdigest() == digest
        for name, digest in original.items())
    if not report['source_configs_unchanged']:
        report.update(status='FAIL', error='Original configuration changed')
    if source_save:
        report['source_save_unchanged'] = hashlib.sha256(source_save.read_bytes()).hexdigest() == source_digest
        if not report['source_save_unchanged']:
            report.update(status='FAIL', error='Input save fixture changed')
    publish_report()
    print(json.dumps(report, indent=2), flush=True)
    if report['status'] != 'PASS':
        raise SystemExit(1)


if __name__ == '__main__':
    main()
