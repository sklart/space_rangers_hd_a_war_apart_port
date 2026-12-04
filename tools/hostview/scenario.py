"""Editable JSON scenarios with validation before starting a game process."""
from dataclasses import dataclass
import json
import math
import re

from .input import BUTTONS
from .replay import BLOCK_SIZE, EVENT_LIMIT, MAX_DOCUMENT_BYTES, MAX_RECORDING_MS, RECORDING_VERSION


@dataclass(frozen=True)
class Step:
    op: str
    fields: dict


SCREENS = {"MainMenu": 1, "Hangar": 4, "Planet": 5, "TextQuest": 7, "Inventory": 10,
           "Government": 15, "StarSystem": 16, "Galaxy": 18, "ArcadeBattle": 21,
           "SaveManager": 23, "LoadManager": 23, "Loading": 24, "GameMenu": 25, "Settings": 26,
           "NewGame": 33, "Trade": 34, "Journal": 37, "BattleSelector": 38,
           "QuestSelector": 39, "ArcadeSelector": 40}
BATTLE_FIELDS = {"paused": bool, "statistics": bool, "victory": bool, "defeat": bool,
                 "mode": int, "selection": int, "selected_robots": int,
                 "robots": int, "robot_mobile": bool, "order": int, "ordered_robots": int,
                 "turrets_built": int, "weapon_fired": bool, "robots_destroyed": int,
                 "turrets_destroyed": int, "buildings_destroyed": int}
ARCADE_FIELDS = {"view": int, "autopilot": bool, "paused": bool}
BATTLE_TARGETS = ("aim", "turret_owner", "turret_menu", "turret_type", "turret_place", "hostile_base_focus",
                  "unselected_robot", "attack", "hostile", "turret_focus",
                  "base", "base_focus", "robot_menu", "quantity_up", "robot_build", "surrender", "exit")
FIELDS = {
    "press": ({"buttons"}, {"ms", "timeout_ms"}), "down": ({"buttons"}, {"timeout_ms"}),
    "up": ({"buttons"}, {"timeout_ms"}),
    "hold": ({"buttons", "ms"}, {"timeout_ms"}), "stick": ({"side", "x", "y"}, {"ms"}),
    "touch": ({"x", "y"}, {"ms"}), "swipe": ({"x", "y", "to_x", "to_y", "ms"}, set()),
    "wait": ({"ms"}, set()), "wait_screen": ({"screen"}, {"timeout_ms"}),
    "wait_focus": ({"name"}, {"timeout_ms"}), "assert_focus": ({"name"}, set()),
    "touch_control": ({"name"}, {"ms", "timeout_ms"}),
    "touch_quest_answer": (set(), {"prefix", "choices", "ms", "timeout_ms"}),
    "restore_checkpoint": (set(), set()),
    "assert_screen": ({"screen"}, set()), "shot": ({"name"}, {"timeout_ms", "screen"}),
    "assert_no_errors": (set(), set()),
    "sample": ({"buttons", "left", "right", "touch"}, {"at_ms", "timeout_ms"}),
    "text": ({"value"}, {"timeout_ms", "at_ms"}), "cancel_text": (set(), {"timeout_ms", "at_ms"}),
    "assert_checkpoint": ({"field", "equals"}, set()),
    "wait_checkpoint": ({"field", "equals"}, {"timeout_ms"}),
    "mark_checkpoint": (set(), set()),
    "assert_checkpoint_changed": ({"field"}, set()),
    "wait_checkpoint_delta": ({"field", "minimum_delta"}, {"timeout_ms"}),
    "touch_observed_target": ({"target"}, {"ms", "timeout_ms"}),
    "assert_save_exists": ({"description"}, set()),
    "wait_save": ({"description"}, {"timeout_ms"}),
    "wait_frames": ({"count"}, {"timeout_ms"}),
    "wait_event": ({"event"}, {"timeout_ms", "description", "slot"}),
    "wait_battle": ({"field", "equals"}, {"timeout_ms"}),
    "wait_arcade": ({"field", "equals"}, {"timeout_ms"}),
    "wait_government_battle": ({"completion"}, {"timeout_ms"}),
    "touch_battle_target": ({"target"}, {"ms", "timeout_ms", "stable_frames"}),
    "mark_events": (set(), set()),
}


def bounded(value, low, high, *, integer=True):
    allowed = (int,) if integer else (int, float)
    if type(value) not in allowed or not low <= value <= high or (not integer and not math.isfinite(value)):
        raise ValueError(f"{value!r} is outside [{low}, {high}]")


def read_document(path):
    with path.open("rb") as stream:
        data = stream.read(MAX_DOCUMENT_BYTES + 1)
    if len(data) > MAX_DOCUMENT_BYTES:
        raise ValueError("scenario exceeds the document size limit")
    return json.loads(data)


def read(path, *, document=None, checkpoint_fields=None):
    data = read_document(path) if document is None else document
    if not isinstance(data, dict) or type(data.get("version")) is not int:
        raise ValueError("invalid scenario version")
    long_recording = data["version"] == RECORDING_VERSION and data.get("kind") == "timed-input"
    if long_recording:
        blocks = data.get("blocks")
        if (not isinstance(blocks, list) or not blocks or
                any(not isinstance(block, list) or not 1 <= len(block) <= BLOCK_SIZE for block in blocks) or
                sum(map(len, blocks)) > EVENT_LIMIT):
            raise ValueError("invalid recording blocks or event count")
        steps = (step for block in blocks for step in block)
    elif data["version"] == 1:
        steps = data.get("steps")
        if not isinstance(steps, list) or not 1 <= len(steps) <= 5000:
            raise ValueError("a version 1 scenario needs 1 to 5000 steps")
    else:
        raise ValueError("unsupported scenario version")
    result, shots, previous_timestamp = [], set(), -1
    for index, item in enumerate(steps, 1):
        try:
            if not isinstance(item, dict):
                raise ValueError("expected an operation object")
            fields = dict(item)
            op = fields.pop("op", None)
            if not isinstance(op, str) or op not in FIELDS:
                raise ValueError(f"unknown operation {op!r}")
            if long_recording and (op not in ("sample", "text", "cancel_text") or "at_ms" not in fields):
                raise ValueError("a version 2 recording contains timed input events only")
            required, optional = FIELDS[op]
            if not required <= fields.keys() <= required | optional:
                raise ValueError("missing or unexpected fields")
            if "buttons" in fields:
                buttons = fields["buttons"]
                if (not isinstance(buttons, list) or (not buttons and op != "sample") or
                        any(not isinstance(key, str) or key not in BUTTONS for key in buttons) or
                        len(set(buttons)) != len(buttons)):
                    raise ValueError("expected distinct logical Switch buttons")
            if op == "sample":
                for key in ("left", "right", "touch"):
                    value = fields[key]
                    if key == "touch" and value is None:
                        continue
                    if not isinstance(value, list) or len(value) != 2:
                        raise ValueError("expected an axis pair")
                    for axis, item in enumerate(value):
                        bounded(item, 0 if key == "touch" else -32767,
                                (1279, 719)[axis] if key == "touch" else 32767)
            if "ms" in fields:
                bounded(fields["ms"], 1, 120_000)
            if op == "wait_frames":
                bounded(fields["count"], 1, 10_000)
            if "timeout_ms" in fields:
                bounded(fields["timeout_ms"], 1, 300_000)
            if "at_ms" in fields:
                bounded(fields["at_ms"], max(0, previous_timestamp),
                        MAX_RECORDING_MS if long_recording else 3_600_000)
                previous_timestamp = fields["at_ms"]
            if op == "text":
                value = fields["value"]
                if (not isinstance(value, str) or any(ord(char) < 32 or ord(char) == 127 for char in value)
                        or len(value.encode("utf-16-le")) > 8192):
                    raise ValueError("invalid keyboard text")
            if op == "wait_event":
                slot_events = ("SaveStarted", "SaveRejected", "SaveRestored", "SaveCompleted",
                               "SaveRecoveredPrior")
                if fields["event"] not in (*slot_events, "LoadCompleted", "ArcadeStarted", "QuestCompleted",
                                          "BattleEntered", "BattleReturned"):
                    raise ValueError("unknown observed event")
                if fields["event"] == "SaveCompleted":
                    if "description" not in fields and "slot" not in fields:
                        raise ValueError("SaveCompleted needs a description or slot")
                elif "description" in fields:
                    raise ValueError("only SaveCompleted accepts a description")
                if "slot" in fields and (fields["event"] not in slot_events or
                                         not isinstance(fields["slot"], str) or
                                         not re.fullmatch(r"[^\\/:\x00-\x1f]+\.sav", fields["slot"])):
                    raise ValueError("invalid slot for a save transaction event")
            if "description" in fields:
                name = fields["description"]
                if not isinstance(name, str) or not name.strip() or any(ord(char) < 32 for char in name):
                    raise ValueError("invalid save description")
            if op in ("assert_checkpoint", "wait_checkpoint"):
                allowed = (checkpoint_fields if checkpoint_fields is not None else
                           {"turn": int, "money": int, "star": int, "planet": int,
                            "inventory_count": int, "inventory_hash": str})
                name = fields["field"]
                if not isinstance(name, str) or name not in allowed:
                    raise ValueError("unknown checkpoint field")
                if type(fields["equals"]) is not allowed[name]:
                    raise ValueError("checkpoint value must have the field's type")
            if op == "wait_battle":
                name = fields["field"]
                if not isinstance(name, str) or type(fields["equals"]) is not BATTLE_FIELDS.get(name):
                    raise ValueError("unknown battle field or incorrect value type")
            if op == "wait_arcade":
                name = fields["field"]
                if not isinstance(name, str) or type(fields["equals"]) is not ARCADE_FIELDS.get(name):
                    raise ValueError("unknown arcade field or incorrect value type")
            if op == "wait_government_battle":
                bounded(fields["completion"], 2, 4)
            if op == "touch_battle_target" and fields["target"] not in BATTLE_TARGETS:
                raise ValueError("unknown MatrixGame target")
            if "stable_frames" in fields:
                bounded(fields["stable_frames"], 1, 120)
            if op in ("mark_checkpoint", "assert_checkpoint_changed", "wait_checkpoint_delta",
                      "touch_observed_target") and checkpoint_fields is None:
                raise ValueError("this scenario does not support checkpoint comparisons")
            if op == "touch_observed_target" and fields["target"] not in (
                "aim", "turret_owner", "turret_menu", "turret_type", "turret_place",
                "unselected_robot", "attack", "hostile", "turret_focus",
                "base", "base_focus", "robot_menu", "quantity_up", "robot_build"
            ):
                raise ValueError("unknown observed target")
            if op in ("assert_checkpoint_changed", "wait_checkpoint_delta"):
                name = fields["field"]
                if not isinstance(name, str) or name not in checkpoint_fields:
                    raise ValueError("unknown checkpoint field")
                if op == "wait_checkpoint_delta":
                    if checkpoint_fields[name] is not int:
                        raise ValueError("checkpoint delta requires an integer field")
                    bounded(fields["minimum_delta"], -1_000_000, 1_000_000)
                    if fields["minimum_delta"] == 0:
                        raise ValueError("checkpoint delta must be nonzero")
            if op == "stick":
                if fields["side"] not in ("left", "right"):
                    raise ValueError("unknown stick")
                for axis in ("x", "y"):
                    bounded(fields[axis], -1, 1, integer=False)
            if op in ("touch", "swipe"):
                for key in ("x", "y", "to_x", "to_y"):
                    if key in fields:
                        bounded(fields[key], 0, 1279 if key.endswith("x") else 719)
            if "screen" in fields:
                value = fields["screen"]
                if isinstance(value, str) and value in SCREENS:
                    fields["screen"] = SCREENS[value]
                else:
                    bounded(value, 1, 255)
            if "name" in fields and (not isinstance(fields["name"], str) or
                                      not re.fullmatch(r"[a-zA-Z0-9_-]{1,60}", fields["name"])):
                raise ValueError("invalid name")
            if op == "touch_quest_answer":
                if ("prefix" in fields) == ("choices" in fields):
                    raise ValueError("quest answer requires prefix or choices")
                if "prefix" in fields:
                    labels = (fields["prefix"],)
                else:
                    choices = fields["choices"]
                    if not isinstance(choices, dict) or not 1 <= len(choices) <= 32:
                        raise ValueError("quest answer choices must map page fragments to label prefixes")
                    labels = (*choices, *choices.values())
                if any(not isinstance(label, str) or not 1 <= len(label.strip()) <= 128 for label in labels):
                    raise ValueError("quest answer contains an invalid page fragment or label prefix")
            if op == "shot":
                if fields["name"] == "failure" or fields["name"] in shots or len(shots) == 256:
                    raise ValueError("duplicate or excessive capture names")
                shots.add(fields["name"])
            result.append(Step(op, fields))
        except ValueError as error:
            raise ValueError(f"step {index}: {error}") from error
    return result
