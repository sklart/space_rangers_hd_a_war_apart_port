"""Ordered input over the native host's acknowledged raw-pad mailbox."""
import errno
from pathlib import Path
import sys
import time


BUTTONS = {
    name: 1 << bit for name, bit in (
        ("A", 0), ("B", 1), ("UP", 2), ("DOWN", 3), ("LEFT", 4), ("RIGHT", 5),
        ("R3", 6), ("L3", 7), ("X", 8), ("PLUS", 9), ("L", 11), ("R", 12),
        ("Y", 13), ("MINUS", 14), ("ZR", 16), ("ZL", 17),
    )
}


def publish(path: Path, data: str) -> None:
    temporary = path.with_suffix(".tmp")
    temporary.write_text(data, encoding="utf-8")
    deadline = time.monotonic() + 0.1
    while True:
        try:
            temporary.replace(path)
            return
        except PermissionError as error:
            # Windows readers may briefly open the destination without delete sharing.
            if getattr(error, "winerror", None) not in (5, 32) or time.monotonic() >= deadline:
                raise
            time.sleep(0.005)


def send(directory, sequence, mask, touch=None, stick=None, right_stick=None):
    axes = "".join(f" {x} {y}" for x, y in (pair for pair in (touch, stick, right_stick) if pair is not None))
    publish(directory / "pad-input.txt", f"{sequence} {mask}{axes}\n")


def wait_ack(directory, process, sequence, mask, timeout):
    expected = f"{sequence} {mask}"
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        # A regular file is published atomically by the game/UI input bridge.
        try:
            if (directory / "pad-ack.txt").read_text(encoding="ascii").strip() == expected:
                return
        except OSError as error:
            # The Windows CRT can report EACCES while MoveFileEx replaces the acknowledgement.
            transient_sharing = sys.platform == "win32" and error.errno == errno.EACCES
            if not transient_sharing and error.errno not in (errno.ENOENT, errno.ENODATA):
                raise
        if process.poll() is not None:
            break
        time.sleep(0.005)
    raise TimeoutError(f"raw input not consumed: sequence={sequence} mask={mask} exit={process.poll()}")


class Pad:
    def __init__(self, directory, process):
        self.directory = directory
        self.process = process
        self.sequence = 0
        self.buttons = set()
        self.touch = None
        self.left = None
        self.right = None
        self.sent = None
        self.consumed = None
        self.submitted_at = None

    def submit(self, timeout=5):
        mask = sum(BUTTONS[key] for key in self.buttons)
        mask |= (1024 if self.touch is not None else 0)
        mask |= (32768 if self.left is not None else 0)
        mask |= (1 << 18 if self.right is not None else 0)
        self.sequence += 1
        self.sent = {"sequence": self.sequence, "buttons": sorted(self.buttons),
                     "touch": self.touch, "left": self.left, "right": self.right}
        send(self.directory, self.sequence, mask, self.touch, self.left, self.right)
        self.submitted_at = time.monotonic()
        wait_ack(self.directory, self.process, self.sequence, mask, timeout)
        self.consumed = self.sequence

    def reset(self):
        self.buttons.clear()
        self.touch = self.left = self.right = None
        if self.process.poll() is None:
            self.submit(timeout=2)
