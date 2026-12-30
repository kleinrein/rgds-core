"""Canonical DS controls and shared menu shortcuts, independent of emulator."""
import argparse
from pathlib import Path
import sys

from library import game_key, read_fields, write_fields
from profiles import device_root, player_root

LOGICAL = ("a", "b", "x", "y", "l", "r", "start", "select", "up", "down", "left", "right")
SOURCES = (*LOGICAL, "l2", "r2", "l3", "r3", "none")
JOYSTICK = {
    0: "a",
    1: "b",
    2: "y",
    3: "x",
    4: "l",
    5: "r",
    6: "select",
    7: "start",
    9: "l3",
    10: "l2",
    11: "r2",
    12: "r3"
}
# The analog sticks as buttons in systems without a stick (RG DS Play): each direction presses a logical button.
STICK = {
    "stick_left_up": "up",
    "stick_left_down": "down",
    "stick_left_left": "left",
    "stick_left_right": "right",
    "stick_right_up": "none",
    "stick_right_down": "none",
    "stick_right_left": "none",
    "stick_right_right": "none"
}
STICK_TARGETS = (*LOGICAL, "none")
# The buttons that drive the handheld instead of the game. Save and load checkpoint start unassigned; loading needs
# the button held (StateButtons), so a stray press cannot throw away progress.
ACTION_BUTTONS = ("fast_forward_button", "save_state_button", "load_state_button")
LOAD_HOLD = .5
# The handheld's triggers that a system's games use as their own buttons (the Dreamcast's, Saturn's and PlayStation's L2/R2,
# the Amiga mouse's buttons, the N64's L shoulder). An action button among them goes to the game, and
# acts with Menu held (Menu + R2 fast-forwards).
GAME_TRIGGERS = {
    "ps2": ("l2", "r2"),
    "dc": ("l2", "r2"),
    "saturn": ("l2", "r2"),
    "psx": ("l2", "r2"),
    "amiga": ("l2", "r2"),
    "n64": ("l2",)
}
MODES = ("anbernic", "start+menu", "startthenmenu")
ACTIONS = ("menu", "home")


def captured_source(button=None, hat=None):
    if button is not None: return JOYSTICK.get(button)
    return {1: "up", 2: "right", 4: "down", 8: "left"}.get(hat)


def evdev_source(kind, code, value=1, *, mainline=False):
    if mainline and kind == 1:
        return {
            305: "a",
            304: "b",
            307: "x",
            308: "y",
            310: "l",
            311: "r",
            315: "start",
            314: "select",
            544: "up",
            545: "down",
            546: "left",
            547: "right",
            312: "l2",
            313: "r2",
            317: "l3",
            318: "r3"
        }.get(code)
    if kind == 1: return JOYSTICK.get(code - 304)
    if kind == 3 and code == 16: return "left" if value < 0 else "right" if value > 0 else None
    if kind == 3 and code == 17: return "up" if value < 0 else "down" if value > 0 else None
    return None


def paths(data, rom=None):
    # The buttons belong to the handheld; a game's own to the player, called with either root.
    global_path = device_root(data) / "controls.ini"
    return global_path, player_root(data) / "library" / game_key(rom) / "controls.ini" if rom else None


def preset(name="default"):
    mapping = dict(zip(LOGICAL, LOGICAL))
    if name == "ab-swap": mapping.update(a="b", b="a")
    elif name == "left-handed":
        mapping.update(a="right", b="down", x="up", y="left", up="x", down="b", left="y", right="a", l="r", r="l")
    return dict(
        schema="1",
        preset=name,
        shortcut="start+menu",
        shortcut_action="home",
        fast_forward_button="r2",
        fast_forward_mode="hold",
        save_state_button="none",
        load_state_button="none",
        **{
            "bind_" + key: value
            for key, value in mapping.items()
        },
        **STICK
    )


def merge(profile, fields):
    if fields.get("schema", "1") != "1": return profile
    name = fields.get("preset")
    if name in ("default", "ab-swap", "left-handed"):
        profile.update({key: value for key, value in preset(name).items() if key.startswith("bind_")})
        profile["preset"] = name
    elif name == "custom":
        profile["preset"] = name
    for logical in LOGICAL:
        key = "bind_" + logical
        if fields.get(key) in SOURCES: profile[key] = fields[key]
    for key in STICK:
        if fields.get(key) in STICK_TARGETS: profile[key] = fields[key]
    if fields.get("shortcut") in MODES: profile["shortcut"] = fields["shortcut"]
    if fields.get("shortcut_action") in ACTIONS: profile["shortcut_action"] = fields["shortcut_action"]
    for action in ACTION_BUTTONS:
        if fields.get(action) in SOURCES: profile[action] = fields[action]
    if fields.get("fast_forward_mode") in ("hold", "toggle"): profile["fast_forward_mode"] = fields["fast_forward_mode"]
    if name in ("default", "ab-swap", "left-handed"):
        for action in ACTION_BUTTONS:
            if action not in fields and profile[action] in [profile["bind_" + key] for key in LOGICAL]:
                profile[action] = "none"
    return profile


def load_profile(data, rom=None):
    global_path, local = paths(data, rom)
    result = merge(preset(), read_fields(global_path))
    if local:
        fields = read_fields(local)
        if fields.get("inherit", "0") != "1": merge(result, fields)
    return result


def save_profile(data, fields, rom=None):
    profile = merge(load_profile(data, rom), {str(k): str(v) for k, v in fields.items()})
    if profile.get("preset") not in ("default", "ab-swap", "left-handed", "custom"):
        raise ValueError("Unknown control preset")
    for key, value in fields.items():
        if key == "preset" and value not in ("default", "ab-swap", "left-handed", "custom"):
            raise ValueError("Unknown control preset")
        if key.startswith("bind_") and (key[5:] not in LOGICAL or value not in SOURCES):
            raise ValueError("Unknown control binding")
        if key in STICK and value not in STICK_TARGETS: raise ValueError("Unknown stick binding")
        if key == "shortcut" and value not in MODES: raise ValueError("Unknown menu shortcut")
        if key == "shortcut_action" and value not in ACTIONS: raise ValueError("Unknown shortcut action")
        if key == "fast_forward_button" and value not in SOURCES: raise ValueError("Unknown fast-forward button")
        if key in ACTION_BUTTONS and value not in SOURCES: raise ValueError("Unknown checkpoint button")
        if key == "fast_forward_mode" and value not in ("hold", "toggle"): raise ValueError("Unknown fast-forward mode")
    assigned = [profile["bind_" + logical] for logical in LOGICAL if profile["bind_" + logical] != "none"]
    assigned += [profile[action] for action in ACTION_BUTTONS if profile[action] != "none"]
    if len(assigned) != len(set(assigned)): raise ValueError("Assign each physical button only once")
    global_path, local = paths(data, rom)
    if local: profile["inherit"] = str(fields.get("inherit", "0"))
    write_fields(local or global_path, profile)
    return profile


def set_binding(data, logical, source, rom=None):
    if logical not in LOGICAL or source not in SOURCES: raise ValueError("Unknown control binding")
    profile = load_profile(data, rom)
    previous = profile["bind_" + logical]
    if source != "none":
        for action in ACTION_BUTTONS:
            if profile[action] == source: profile[action] = previous
        for other in LOGICAL:
            if other != logical and profile["bind_" + other] == source: profile["bind_" + other] = previous
    profile.update(preset="custom", **{"bind_" + logical: source})
    return save_profile(data, profile, rom)


def set_action(data, action, source, rom=None):
    """Gives an action button a physical button, handing its old one to whatever held that button."""
    if action not in ACTION_BUTTONS or source not in SOURCES: raise ValueError("Unknown button binding")
    profile = load_profile(data, rom)
    previous = profile[action]
    if source != 'none':
        for key in (*('bind_' + logical for logical in LOGICAL), *ACTION_BUTTONS):
            if key != action and profile[key] == source: profile[key] = previous
    profile.update({action: source, 'preset': 'custom'})
    return save_profile(data, profile, rom)


def set_fast_forward(data, source, rom=None):
    return set_action(data, 'fast_forward_button', source, rom)


def fast_forward_chorded(profile, system):
    """True when the fast-forward button is one of the system's game triggers: Menu + that button fast-forwards."""
    return profile.get("fast_forward_button", "none") in GAME_TRIGGERS.get(system, ())


class FastForwardButton:
    """One action per press; hold mode always releases on menu/profile changes."""
    def __init__(self):
        self.source = 'none'
        self.mode = 'hold'
        self.held = set()
        self.suppressed = False

    def configure(self, profile):
        source, mode = profile.get('fast_forward_button', 'none'), profile.get('fast_forward_mode', 'hold')
        changed = (source, mode) != (self.source, self.mode)
        stop = changed and self.source != 'none'
        if changed:
            self.held.clear()
            self.suppressed = True
        self.source, self.mode = source, mode
        return 'fast-forward-off' if stop else None

    def feed(self, source, down, device=0):
        if source != self.source or source == 'none': return None
        before = bool(self.held)
        if down: self.held.add(device)
        else: self.held.discard(device)
        after = bool(self.held)
        if self.suppressed:
            # An initial configuration should still accept the first fresh
            # press; menu suppression is applied only while actually held.
            if not before: self.suppressed = False
            elif not after:
                self.suppressed = False
                return None
            else:
                return None
        if before == after: return None
        if self.mode == 'toggle': return 'fast-forward-toggle' if after else None
        return 'fast-forward-on' if after else 'fast-forward-off'

    def pause(self):
        if self.mode == 'hold' and self.held:
            self.suppressed = True
            return 'fast-forward-off'
        return None


def action_chorded(profile, system, source):
    """True when `source` is one of the system's game triggers: it acts for the handheld only with Menu held."""
    return source in GAME_TRIGGERS.get(system, ())


class StateButtons:
    """The checkpoint buttons: save acts on the press, load once the button has been held for LOAD_HOLD seconds."""
    def __init__(self):
        self.save = self.load = 'none'
        self.held = set()
        self.loading = {}

    def configure(self, profile):
        save, load = profile.get('save_state_button', 'none'), profile.get('load_state_button', 'none')
        if (save, load) != (self.save, self.load): self.cancel()
        self.save, self.load = save, load

    def feed(self, source, down, now, device=0):
        if source in (None, 'none') or source not in (self.save, self.load): return None
        key = (source, device)
        if not down:
            self.held.discard(key)
            self.loading.pop(key, None)
            return None
        if key in self.held: return None
        self.held.add(key)
        if source == self.save: return 'save-state'
        self.loading[key] = now
        return None

    def poll(self, now):
        if not any(now - began >= LOAD_HOLD for began in self.loading.values()): return None
        self.loading.clear()
        return 'load-state'

    def release(self, device):
        for key in [key for key in self.held if key[1] == device]:
            self.held.discard(key)
            self.loading.pop(key, None)

    def cancel(self):
        """A menu or sleep came in between: a load still being held never fires."""
        self.held.clear()
        self.loading.clear()


class Shortcut:
    """Delay lone Menu briefly, recognizing either order of a physical chord."""
    def __init__(self, mode="start+menu", action="home"):
        self.mode, self.action = mode, action
        self.start = self.menu = self.latched = False
        self.pending = None
        self.started = -100
        self.last = -100

    def feed(self, source, down, now):
        if source not in ("start", "menu"): return None
        before = getattr(self, source)
        setattr(self, source, down)
        if not self.start and not self.menu: self.latched = False
        if before == down or not down: return None
        if source == "start": self.started = now
        if self.latched: return None
        if self.mode == "anbernic" and source == "menu": return self.fire(self.action, now)
        if self.mode == "start+menu" and self.start and self.menu:
            self.pending = None
            self.latched = True
            return self.fire(self.action, now)
        if self.mode == "startthenmenu" and source == "menu" and 0 <= now - self.started <= .65:
            self.pending = None
            self.latched = True
            return self.fire(self.action, now)
        if source == "menu": self.pending = now
        return None

    def fire(self, action, now):
        if now - self.last < .25: return None
        self.last = now
        return action

    def chord(self):
        """Menu + R took the press (a screenshot): the held Menu no longer opens the switcher."""
        self.pending = None
        self.latched = True

    def poll(self, now):
        # A Menu still held may be the start of Menu + R: wait for the release, at most .6 s.
        if self.pending is not None and now - self.pending >= .15 and (not self.menu or now - self.pending >= .6):
            self.pending = None
            return self.fire("menu", now)
        return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=("get", "preset", "bind", "shortcut", "inherit"))
    parser.add_argument("value", nargs="?")
    parser.add_argument("source", nargs="?")
    parser.add_argument("--data", type=Path, required=True)
    parser.add_argument("--rom", type=Path)
    args = parser.parse_args()
    if args.command == "get": result = load_profile(args.data, args.rom)
    elif args.command == "preset": result = save_profile(args.data, {"preset": args.value}, args.rom)
    elif args.command == "bind": result = set_binding(args.data, args.value, args.source, args.rom)
    elif args.command == "shortcut":
        result = save_profile(args.data, {"shortcut": args.value, "shortcut_action": args.source or "home"}, args.rom)
    else:
        if not args.rom: raise ValueError("Choose a game before setting inheritance")
        result = save_profile(args.data, {"inherit": "1"}, args.rom)
    print("".join(key + "=" + value + "\n" for key, value in result.items()), end="")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError) as error:
        print(str(error), file=sys.stderr)
        sys.exit(1)
