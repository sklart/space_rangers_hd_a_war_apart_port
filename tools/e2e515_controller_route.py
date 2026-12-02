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
import time
import uuid
import zlib

from e2e512_save_preview_probe import read_header

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'port/switch/build/e2e5-host-game/optimized'
OUTPUT = ROOT / 'build/e2e515/controller-route'


def quest_answer(value):
    value = value.strip()
    if not value:
        raise argparse.ArgumentTypeError('quest answer must be a row number or a visible text prefix')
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
                        help='After a copied map-save route, leave campaign and quit through native menus; verify process exit')
    parser.add_argument('--quit-main-menu', action='store_true',
                        help='Quit the initial main menu without loading or generating a world')
    parser.add_argument('--quest-answers', type=quest_answer, nargs='+', metavar='ANSWER',
                        help='Complete an original quest via zero-based rows or visible answer text prefixes')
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
    parser.add_argument('--trade-dialog', action='store_true', help='Open a real market quantity dialog from native focus, hold A, cancel and verify ownership')
    parser.add_argument('--trade-roundtrip', action='store_true', help='After Cancel, buy and sell one unit through the original quantity UI on a copied save')
    parser.add_argument('--interstellar', action='store_true', help='Take off, touch an observed reachable star, issue original jump, advance real turns and resave')
    args = parser.parse_args()
    if not 0 <= args.intro_hold_seconds <= 60 or (args.intro_hold_seconds and not args.campaign):
        parser.error('--intro-hold-seconds requires --campaign and a duration between 0 and 60')
    if args.trade_roundtrip:
        args.trade_dialog = True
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
    if args.save and not args.campaign:
        parser.error('--save requires --campaign')
    if args.fail_save_once and not (args.save or args.resave_name):
        parser.error('--fail-save-once requires a save route')
    if args.load_save and (args.campaign or args.save):
        parser.error('--load-save is a separate fresh-process route')
    if args.normal_exit and (not args.load_save or args.resave_name or args.planet_cycles or args.trade_dialog or args.interstellar):
        parser.error('--normal-exit requires a copied map-save route without other panel/save scenarios')
    if args.quit_main_menu and (args.load_save or args.campaign or args.save or args.normal_exit or args.quest_answers):
        parser.error('--quit-main-menu is a separate initial-menu route')
    if args.quest_answers and (args.load_save or args.campaign or
                               any(isinstance(row, int) and not 0 <= row < 1000 for row in args.quest_answers)):
        parser.error('--quest-answers requires a standalone route and nonnegative original row indices below 1000')
    if (args.quest_group is not None or args.quest_list_entry is not None or
            args.quest_outcome == 'failure') and not args.quest_answers:
        parser.error('quest list selection requires --quest-answers')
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
               E2E515_FOCUS_SNAPSHOT=str((stage / 'focus.txt').resolve()),
               E2E511_HOST_FRAMES=str(frames.resolve()))
    if args.campaign:
        env['E2E515_HOST_ROUTE_OSK'] = '1'
    if args.quest_answers and any(isinstance(answer, str) for answer in args.quest_answers):
        env['E2E515_QUEST_TRACE'] = '1'
    if args.scene_cycles or args.planet_cycles or args.trade_dialog or args.expect_checkpoint or args.interstellar or args.advance_turns or args.quest_answers:
        env['E2E515_HOST_FRAME_CAPTURE'] = '1'
    if args.interstellar or args.advance_turns:
        env.update(E2E515_FLIGHT_ROUTE='1', E2E515_GALAXY_SNAPSHOT=str((stage / 'galaxy.json').resolve()))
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
    with (stage / 'stdout.log').open('wb') as out, (stage / 'stderr.log').open('wb') as err:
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

        def checkpoints():
            try:
                text = (stage / 'stderr.log').read_text(errors='replace')
            except OSError as error:
                if error.errno != errno.ENODATA:
                    raise
                return []
            return [json.loads(line.split('|', 1)[1]) for line in text.splitlines()
                    if line.startswith('E2E515_CHECKPOINT|') and line.endswith('}')]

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
                return (stage / 'focus.txt').read_text()
            except OSError as error:
                if error.errno not in (errno.ENODATA, errno.ENOENT):
                    raise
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

        def raw(mask, duration=.17, touch=None):
            nonlocal sequence
            sequence += 1
            at = 0 if switch_effective else len(lines())
            temporary = stage / 'pad-input.tmp'
            temporary.write_text(f'{sequence} {mask}' + (f' {touch[0]} {touch[1]}' if touch else '') + '\n')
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
            action = {1: 'Confirm', 2: 'Cancel', 4: 'NavigateUp', 8: 'NavigateDown',
                      16: 'NavigateLeft', 32: 'NavigateRight',
                      64: 'OpenControllerSettings', 128: 'ToggleNavigationMode', 256: 'Inspect',
                      2048: 'PrevTab', 4096: 'NextTab'}.get(mask)
            if action:
                wait(lambda text: f'action={action} edge=pressed' in text[at:],
                     'game polls raw button ' + action)
            time.sleep(duration)

        def pulse(mask, duration=.17):
            raw(mask, duration)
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
            shutil.copyfile(stage / 'focus.txt', frames / f'frame-{sequence}.focus.txt')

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

            def matching_answers(prefix):
                matches = []
                for identity, encoded in re.findall(r'^quest answer id=(\d+) utf16=([0-9a-f]+)$',
                                                     read_focus(), re.MULTILINE):
                    label = bytes.fromhex(encoded).decode('utf-16be', errors='replace')
                    label = re.sub(r'<[^>]*>', '', label).lstrip(' -\r\n\t')
                    if label.casefold().startswith(prefix.casefold()):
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
                at = len(lines())
                pulse(1)
                wait(lambda text: 'controller native action=Confirm target=' + format(selected, 'x') in text[at:],
                     'confirm original quest answer')
                if index + 1 < len(args.quest_answers):
                    observed = wait(lambda text: 'screen dispatch id=39 ' in text[at:] or answers_visible(),
                                    'next page of original quest answers')
                    if 'screen dispatch id=39 ' in observed[at:]:
                        raise RuntimeError(f'Quest returned to the list after {index + 1} of {len(args.quest_answers)} answers')
                    capture(7, f'quest-after-answer-{index + 1}')
            try:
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
                if args.interstellar:
                    if report['restored_screen'] != 5:
                        raise RuntimeError('Flight route requires an inhabited-planet fixture')
                    report['status'] = 'RUNNING'
                    select('PP_Hangar'); parent = state()[0]; pulse(1)
                    wait(lambda text: state()[0] != parent and any(node[2] == 'ButTakeOff' for node in graph()[2]), 'flight hangar')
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
                                  32 <= star['x'] < 1248 and 32 <= star['y'] < 608]
                    if not candidates:
                        raise RuntimeError('Original fixture has no visible reachable star within touch-safe map bounds')
                    target = min(candidates, key=lambda star: (star['distance'], star['id']))
                    report.update(flight_origin=galaxy['star'], flight_target=target)
                    raw(1024, .17, (target['x'], target['y'])); raw(0)
                    wait(lambda text: json.loads(snapshot.read_text())['selected'] == target['id'], 'original touch selects requested star')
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
                    select('Exit'); parent = state()[0]; pulse(1)
                    accept_exit_confirmation(parent)
                    started = time.monotonic()
                    final_quit_confirmation()
                    report.update(normal_shutdown_verified=True,
                                  normal_shutdown_seconds=round(time.monotonic() - started, 3),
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
