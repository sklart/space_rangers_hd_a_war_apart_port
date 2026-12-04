"""Convert normalized SDL samples to the same validated scenario format."""
from .input import BUTTONS
import json


RECORDING_VERSION = 2
EVENT_LIMIT = 120_000
BLOCK_SIZE = 1024
MAX_RECORDING_MS = 86_400_000
MAX_DOCUMENT_BYTES = 64 * 1024**2
DIAGNOSTIC_LABEL = "DIAGNOSTIC RECORDING — INITIAL STATE NOT REPRODUCIBLE"


def recording(path, keyboard=None, *, end_at_ms=None, observations=None):
    events = []
    previous = -1
    truncated = path.with_name(path.name + ".limit").exists()
    offset = 0
    with path.open("rb") as stream:
        for index, line in enumerate(stream):
            if index == EVENT_LIMIT:
                truncated = True
                break
            at, mask, lx, ly, rx, ry, tx, ty = map(int, line.split())
            offset += len(line)
            if at < previous:
                raise ValueError("recording timestamps regressed")
            events.append((at, offset * 2, {"op": "sample", "buttons": [name for name, bit in BUTTONS.items() if mask & bit],
                                "left": [lx, ly], "right": [rx, ry], "touch": [tx, ty] if tx >= 0 else None}))
            previous = at
    if not events:
        raise ValueError("no input was recorded")
    if keyboard and keyboard.is_file():
        with keyboard.open(encoding="utf-8") as stream:
            length = 0
            for line in stream:
                length += len(line.encode("utf-8"))
                if length > 8 * 1024**2 or len(events) >= EVENT_LIMIT * 2:
                    truncated = True
                    break
                data = json.loads(line)
                at, text = data["at"], data["value"]
                order = data.get("raw_offset", offset) * 2 + 1
                events.append((at, order, {"op": "cancel_text"} if text is None else {"op": "text", "value": text}))
    events.sort(key=lambda event: event[:2])
    start = events[0][0]
    blocks = []
    for index, (at, _, step) in enumerate(events):
        if index == EVENT_LIMIT or at - start > MAX_RECORDING_MS:
            truncated = True
            break
        if index % BLOCK_SIZE == 0:
            blocks.append([])
        blocks[-1].append(dict(step, at_ms=at - start))
    last = blocks[-1][-1]["at_ms"]
    duration = last if truncated or end_at_ms is None else min(MAX_RECORDING_MS, max(last, end_at_ms - start))
    result = {"version": RECORDING_VERSION, "kind": "timed-input", "blocks": blocks, "truncated": truncated,
              "duration_ms": duration}
    if observations is not None:
        result["observations"] = []
        for item in observations:
            at = item["observed_at"] - start
            if at <= duration:
                observation = dict(item)
                del observation["observed_at"]
                if at < 0:
                    observation["before_input"] = True
                result["observations"].append(dict(observation, at_ms=max(0, at)))
    return result
