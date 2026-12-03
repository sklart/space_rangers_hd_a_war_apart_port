"""Opt-in developer window. The captured framebuffer contains only the game."""
from pathlib import Path
import json
import signal
import subprocess
import sys
import tkinter as tk
from tkinter import filedialog

from .input import BUTTONS, publish
from .replay import recording
from .scenario import SCREENS
from .session import ROOT


class Panel:
    def __init__(self, host, result, args):
        self.host, self.result = host, result
        self.args = args
        self.replay = None
        self.record_gate = host.stage / "record-input"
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
        tk.Button(controls, text="Открыть сценарий", command=self.start_replay).pack(side="left")
        tk.Button(controls, text="Стоп сценария", command=self.stop_replay).pack(side="left")
        self.message = ""

    def hide(self):
        if self.record_gate.is_file():
            self.toggle_recording()
        self.stop_replay()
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
            subprocess.Popen(["xdg-open", str(self.host.run)])
        except OSError as error:
            self.message = str(error)

    def toggle_recording(self):
        raw = self.host.stage / "input-recording.txt"
        keys = self.host.run / "logs/osk-recording.jsonl"
        if not self.record_gate.is_file():
            raw.unlink(missing_ok=True)
            keys.unlink(missing_ok=True)
            self.record_gate.touch()
            self.message = "Запись началась"
            return
        self.record_gate.unlink()
        try:
            data = recording(raw, keys)
            data["build"] = self.host.manifest
            destination = self.host.run / f"recording-{len(list(self.host.run.glob('recording-*.json'))) + 1}.json"
            publish(destination, json.dumps(data, ensure_ascii=False, indent=2) + "\n")
            self.message = f"Сохранено в {destination.name}"
        except (ValueError, OSError) as error:
            self.message = str(error)

    def start_replay(self):
        if self.replay and self.replay.poll() is None:
            return
        path = filedialog.askopenfilename(parent=self.root, filetypes=[("HostView JSON", "*.json")])
        if not path:
            return
        try:
            content = json.loads(Path(path).read_text(encoding="utf-8"))
            operation = "replay" if content.get("kind") == "timed-input" else "run"
            command = [sys.executable, str(ROOT / "tools/hostview.py"), operation, path,
                       "--game-root", str(self.args.game_root.resolve()),
                       "--host-build", str(self.args.host_build.resolve())]
            if operation == "run":
                if self.args.config_root is not None:
                    command.extend(("--config-root", str(self.args.config_root.resolve())))
                if self.args.save is not None:
                    command.extend(("--save", str(self.args.save.resolve())))
                if self.args.seed is not None:
                    command.extend(("--seed", str(self.args.seed)))
            if self.args.allow_different_build:
                command.append("--allow-different-build")
            self.replay = subprocess.Popen(command)
            self.message = "Сценарий выполняется в отдельном профиле"
        except (OSError, ValueError, AttributeError) as error:
            self.message = str(error)

    def stop_replay(self):
        if self.replay and self.replay.poll() is None:
            self.replay.send_signal(signal.SIGINT)
            self.message = "Остановка сценария"

    def update(self):
        if self.closed:
            return
        host = self.host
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
        self.status.set(f"Сборка {host.manifest['build_id'][:16]} · {profile}\n"
                        f"Экран {screen} · фокус {host.focus() or '—'} · ход {turn}\n"
                        f"{frame_info}Память {fields.get('VmRSS', '—')} · "
                        f"потоки {fields.get('Threads', '—')}\n{self.message}")
        try:
            self.root.update()
        except tk.TclError:
            if not self.closed:
                raise
