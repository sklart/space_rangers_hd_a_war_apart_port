"""Opt-in developer window. The captured framebuffer contains only the game."""
from pathlib import Path
import copy
import json
import os
import signal
import subprocess
import sys
import tkinter as tk
import time
from tkinter import filedialog

from .input import BUTTONS, publish
from .provenance import digest
from .replay import DIAGNOSTIC_LABEL, recording
from .scenario import SCREENS, read_document
from .session import ROOT


BATTLE_MODES = {0: "командование", 1: "ручное управление", 2: "интерфейс", 3: "диалог"}


def battle_panel(battle, manifest, stop):
    root = tk.Tk()
    root.title("Rangers HostView · MatrixGame")
    status = tk.StringVar()
    tk.Label(root, textvariable=status, justify="left", anchor="w", width=63,
             padx=10, pady=10).pack(fill="x")
    controls = tk.Frame(root)
    controls.pack(fill="x", padx=8, pady=(0, 8))
    tk.Button(controls, text="Снимок", command=lambda: (battle.stage / "frame-request").touch()).pack(side="left")
    tk.Button(controls, text="Завершить бой", command=stop.touch).pack(side="left")

    def close():
        stop.touch()
        root.destroy()

    def refresh():
        if battle.process.poll() is not None:
            root.destroy()
            return
        battle.inspect()
        header = f"{manifest['map']} · {manifest['backend']}\nСборка {manifest['build_id'][:12]}"
        row = battle.checkpoint
        if row:
            frame_ms = row["frame_ms"]
            robot = (f"Робот {row['robot_x']}, {row['robot_y']}"
                     if row["selected_robots"] or row["mode"] == 1 else "Робот —")
            status.set("\n".join((header, f"{BATTLE_MODES.get(row['mode'], row['mode'])}"
                                 f" · {'пауза' if row['paused'] else 'бой'} · выделено {row['selected_robots']}",
                                 robot,
                                 f"Камера {row['camera_x']}, {row['camera_y']} · "
                                 f"указатель {row['pointer_x']}, {row['pointer_y']}",
                                 f"Геймпад {'подключён' if row['controller'] else '—'} · "
                                 f"L {row['left_x']}, {row['left_y']} | R {row['right_x']}, {row['right_y']}",
                                 f"{round(1000 / frame_ms) if frame_ms else '—'} кадр/с · {frame_ms} мс · "
                                 f"{row['working_set_kib'] // 1024} МиБ")))
        else:
            status.set(header + "\nЗагрузка боя")
        root.after(200, refresh)

    root.protocol("WM_DELETE_WINDOW", close)
    root.after(0, refresh)
    root.mainloop()


class Panel:
    def __init__(self, host, result, args):
        self.host, self.result = host, result
        self.args = args
        self.replay = None
        self.record_gate = host.stage / "record-input"
        self.record_generation = 0
        self.record_start = None
        self.root = tk.Tk()
        self.root.title("Rangers HostView")
        self.root.protocol("WM_DELETE_WINDOW", self.hide)
        self.closed = False
        self.status = tk.StringVar()
        tk.Label(self.root, textvariable=self.status, justify="left", anchor="w",
                 width=59, padx=10, pady=10).pack(fill="x")
        line = tk.Frame(self.root)
        line.pack(fill="x", padx=8, pady=(0, 8))
        tk.Button(line, text="Снимок", command=self.capture).pack(side="left")
        tk.Button(line, text="Сбросить ввод", command=self.reset).pack(side="left")
        tk.Button(line, text="Результаты", command=self.open_results).pack(side="left")
        controls = tk.Frame(self.root)
        controls.pack(fill="x", padx=8, pady=(0, 8))
        if args.command != "record":
            tk.Button(controls, text="Запись / стоп", command=self.toggle_recording).pack(side="left")
        self.checkpoint_button = tk.Button(controls, text="Копия сохранения", command=self.export_checkpoint)
        self.checkpoint_button.pack(side="left")
        tk.Button(controls, text="Открыть сценарий", command=self.start_replay).pack(side="left")
        tk.Button(controls, text="Стоп сценария", command=self.stop_replay).pack(side="left")
        self.message = ""

    def hide(self):
        if self.args.command != "record" and self.record_gate.is_file():
            self.toggle_recording()
        self.stop_replay(wait=True)
        self.closed = True
        self.root.destroy()

    def capture(self):
        name = f"manual-{len(self.result['frames']) + 1}"
        try:
            self.host.capture(name)
            self.result["frames"].append(name)
            self.message = f"Снимок {name} сохранён"
        except (OSError, RuntimeError, ValueError) as error:
            self.message = str(error)

    def reset(self):
        (self.host.stage / "reset-input").touch()
        self.message = "Ввод сброшен до отпускания кнопок"

    def open_results(self):
        try:
            if sys.platform == "win32":
                os.startfile(self.host.run)
            else:
                subprocess.Popen(["xdg-open", str(self.host.run)])
        except OSError as error:
            self.message = str(error)

    def export_checkpoint(self):
        try:
            path = self.host.export_checkpoint()
            self.message = f"Для записи после загрузки используйте {path.relative_to(self.host.run)}"
        except (OSError, RuntimeError, ValueError) as error:
            self.message = str(error)

    def toggle_recording(self):
        keys = self.host.run / "logs/osk-recording.jsonl"
        if not self.record_gate.is_file():
            keys.unlink(missing_ok=True)
            self.record_generation += 1
            self.record_start = {"screen": self.host.screen, "focus": self.host.focus(),
                                 "configuration": {path.name: digest(path) for path in
                                     (self.host.stage / "user/config").glob("*") if path.is_file()},
                                 "build": copy.deepcopy(self.host.manifest)}
            publish(self.record_gate, str(self.record_generation) + "\n")
            self.message = "Диагностическая запись · контрольная точка недоступна"
            return
        stopped_at = time.monotonic_ns() // 1_000_000
        self.record_gate.unlink()
        try:
            raw = self.host.stage / f"input-recording.txt.{self.record_generation}"
            closed = raw.with_name(raw.name + ".closed")
            until = time.monotonic() + 1
            while not closed.exists() and self.host.process.poll() is None and time.monotonic() < until:
                time.sleep(0.01)
            data = recording(raw, keys, end_at_ms=stopped_at)
            data.update(recording_type="diagnostic", recording_warning=DIAGNOSTIC_LABEL,
                        generation=self.record_generation, initial_configuration=self.record_start["configuration"],
                        initial_screen=self.record_start["screen"], initial_focus=self.record_start["focus"],
                        initial_checkpoint=None, build=self.record_start["build"])
            destination = self.host.run / f"recording-{self.record_generation}.json"
            publish(destination, json.dumps(data, ensure_ascii=False, indent=2) + "\n")
            suffix = " · достигнут предел записи" if data["truncated"] else ""
            self.message = f"Диагностическая запись сохранена в {destination.name}{suffix}"
        except (ValueError, OSError) as error:
            self.message = str(error)

    def start_replay(self):
        if self.replay and self.replay.poll() is None:
            return
        path = filedialog.askopenfilename(parent=self.root, filetypes=[("HostView JSON", "*.json")])
        if not path:
            return
        try:
            content = read_document(Path(path))
            if content.get("recording_type") == "diagnostic":
                self.message = DIAGNOSTIC_LABEL
                return
            operation = "replay" if content.get("kind") == "timed-input" else "run"
            command = [sys.executable, str(ROOT / "tools/hostview.py"), operation, path,
                       "--game-root", str(self.args.game_root.resolve()),
                       "--host-build", str(self.args.host_build.resolve())]
            if self.args.backend == "windows":
                command.extend(("--backend", "windows", "--windowed"))
            if operation == "run":
                if self.args.config_root is not None:
                    command.extend(("--config-root", str(self.args.config_root.resolve())))
                if self.args.save is not None:
                    command.extend(("--save", str(self.args.save.resolve())))
                if self.args.seed is not None:
                    command.extend(("--seed", str(self.args.seed)))
            if self.args.allow_different_build:
                command.append("--allow-different-build")
            flags = subprocess.CREATE_NEW_PROCESS_GROUP if sys.platform == "win32" else 0
            self.replay = subprocess.Popen(command, creationflags=flags)
            self.message = "Сценарий выполняется в отдельном профиле"
        except (OSError, ValueError, AttributeError) as error:
            self.message = str(error)

    def stop_replay(self, *, wait=False):
        if self.replay and self.replay.poll() is None:
            try:
                self.replay.send_signal(signal.CTRL_BREAK_EVENT if sys.platform == "win32" else signal.SIGINT)
                if wait:
                    self.replay.wait(timeout=15)
            except ProcessLookupError:
                pass
            except subprocess.TimeoutExpired:
                self.message = "Отмена отправлена · процесс завершает очистку"
                return
            except OSError as error:
                self.message = str(error)
                return
            self.message = "Остановка сценария"

    def update(self):
        if self.closed:
            return
        host = self.host
        raw_limit = host.stage / f"input-recording.txt.{self.record_generation}.limit"
        if self.args.command != "record" and self.record_gate.is_file() and raw_limit.exists():
            self.toggle_recording()
        checkpoint = host.latest_manual_checkpoint()
        self.checkpoint_button.configure(state="normal" if checkpoint else "disabled")
        checkpoint_info = f"Слот для записи после загрузки · {checkpoint['slot']}" if checkpoint else "Штатного сохранения для записи пока нет"
        if self.replay and self.replay.poll() is not None:
            self.message = f"Сценарий завершился с кодом {self.replay.returncode}"
            self.replay = None
        frame_info = ""
        path = host.stage / "host-status.txt"
        if path.is_file():
            mask, lx, ly, rx, ry, tx, ty, count, interval = map(int, path.read_text().split())
            keys = " ".join(name for name, bit in BUTTONS.items() if mask & bit) or "—"
            frame_info = (f"Кадр {count} · {1_000_000 / interval:.1f} FPS · {interval / 1000:.1f} мс\n"
                          if interval else f"Кадр {count}\n")
            frame_info += f"{keys} · левый {lx}, {ly} · правый {rx}, {ry}\n"
            frame_info += f"Касание {tx}, {ty}\n" if tx >= 0 else "Касание —\n"
        stats = Path(f"/proc/{host.process.pid}/status")
        fields = {}
        try:
            process_status = stats.read_text().splitlines()
        except FileNotFoundError:
            process_status = ()
        for line in process_status:
            key, _, value = line.partition(":")
            if key in {"Threads", "VmRSS"}:
                fields[key] = value.strip()
        profile_path = host.stage / "user/config/controller.ini"
        try:
            profile = "Cursor" if profile_path.read_text(encoding="ascii").split()[1:2] == ["1"] else "Hybrid"
        except FileNotFoundError:
            profile = "Hybrid"
        screen = next((name for name, value in SCREENS.items() if value == host.screen), host.screen or "—")
        turn = (host.checkpoint or {}).get("turn", "—")
        if host.battle_active:
            row = host.battle_state
            details = "MatrixGame · загрузка"
            if row:
                details = (f"MatrixGame · {BATTLE_MODES.get(row['mode'], row['mode'])}"
                           f" · {'пауза' if row['paused'] else 'бой'}\n"
                           f"Камера {row['camera_x']}, {row['camera_y']} · выделено {row['selected_robots']}\n"
                           f"Кадр {row['frames']} · {row['frame_ms']} мс · роботы {row['robots']}"
                           f" · ресурсы {row['resources']}")
        else:
            ship = (host.checkpoint or {}).get("ship", "—")
            details = (f"Экран {screen} · фокус {host.focus() or '—'} · ход {turn} · корабль {ship}\n"
                       f"{frame_info}Память {fields.get('VmRSS', '—')} · "
                       f"потоки {fields.get('Threads', '—')}\n{checkpoint_info}")
        self.status.set(f"Сборка {host.manifest['build_id'][:16]} · {profile}\n{details}\n{self.message}")
        try:
            self.root.update()
        except tk.TclError:
            if not self.closed:
                raise
