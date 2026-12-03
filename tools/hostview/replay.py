"""Convert normalized SDL samples to the same validated scenario format."""
from .input import BUTTONS
import json


def recording(path, keyboard=None):
    events = []
    previous = -1
    with path.open(encoding="ascii") as stream:
        for line in stream:
            at, mask, lx, ly, rx, ry, tx, ty = map(int, line.split())
            if at < previous:
                raise ValueError("recording timestamps regressed")
            events.append((at, {"op": "sample", "buttons": [name for name, bit in BUTTONS.items() if mask & bit],
                                "left": [lx, ly], "right": [rx, ry], "touch": [tx, ty] if tx >= 0 else None}))
            previous = at
    if not events:
        raise ValueError("no input was recorded")
    if keyboard and keyboard.is_file():
        with keyboard.open(encoding="utf-8") as stream:
            for line in stream:
                data = json.loads(line)
                at, text = data["at"], data["value"]
                events.append((at, {"op": "cancel_text"} if text is None else {"op": "text", "value": text}))
    if len(events) > 5000:
        raise ValueError("recording exceeds the 5000-step scenario limit")
    events.sort(key=lambda event: event[0])
    start = events[0][0]
    steps = [dict(step, at_ms=at - start) for at, step in events]
    return {"version": 1, "kind": "timed-input", "steps": steps}
