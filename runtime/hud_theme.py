"""Colours for the in-game FPS, volume and fast-forward HUDs.

The bridge draws these itself, so it is handed the launcher's palette as
RGDS_HUD_THEME=panel,ink,muted,accent,line (RRGGBB): the user's light or dark
mode from themes/. Classic also applies the user's favourite colour.
"""
import re
from pathlib import Path

from fields import read_fields

# The sixteen DS favourite colours, in firmware order (src/launcher/accent.hpp).
DS_COLOURS = (
    "61829a", "ba4900", "fb0018", "fb8afb", "fb9200", "f3e300", "aafb00", "00fb00", "00a238", "49db8a", "30baf3",
    "0059f3", "000092", "8a00d3", "d300eb", "fb0092"
)
KEYS = ("panel", "ink", "muted", "accent", "line")


def _rgb(text):
    return tuple(int(text[i:i + 2], 16) for i in (0, 2, 4))


def _luminance(colour):
    def linear(value):
        x = value / 255
        return x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055)**2.4

    r, g, b = (linear(v) for v in colour)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def _contrast(a, b):
    x, y = _luminance(a) + 0.05, _luminance(b) + 0.05
    return max(x, y) / min(x, y)


def _mix(a, b, amount):
    return tuple(round(f + (t - f) * amount) for f, t in zip(a, b))


def hud_theme(app, data):
    """Return the RGDS_HUD_THEME value, or None to keep the built-in dark palette."""
    try:
        mode = "dark" if read_fields(Path(data) / "preferences.ini").get("mode") == "dark" else "light"
        theme = read_fields(Path(app) / "themes/default" / f"{mode}.ini")
        ui = read_fields(Path(data) / "ui.ini")
        custom = False
        world = ui.get("world", "")
        if re.fullmatch(r"[a-z0-9_-]{1,48}", world):
            folder = Path(app) / "themes/worlds" / world
            if (folder / "scene.bmp").is_file() and read_fields(folder / "world.ini").get("schema") == "1":
                # A world has one palette (palette.ini; light.ini in packs from before).
                palette = read_fields(folder / ("palette.ini" if (folder / "palette.ini").is_file() else "light.ini"))
                if palette.get("schema") == "1":
                    theme = palette
                    custom = True
        colours = {key: _rgb(theme[key]) for key in KEYS + ("background",)}
        index = -1 if custom else int(ui.get("accent", "-1"))
        if 0 <= index < len(DS_COLOURS):
            toward = (255, 255, 255) if mode == "dark" else (0, 0, 0)
            accent = _rgb(DS_COLOURS[index])
            for _ in range(40):
                if all(_contrast(accent, colours[surface]) >= 4.5 for surface in ("background", "panel")):
                    break
                accent = _mix(accent, toward, 0.05)
            colours["accent"] = accent
        return ",".join("%02x%02x%02x" % colours[key] for key in KEYS)
    except (KeyError, ValueError, OSError):
        return None


# locale key: the HUD's environment name (src/platform/hud_style.hpp word())
HUD_WORDS = {
    "Volume": "RGDS_HUD_VOLUME",
    "Muted": "RGDS_HUD_MUTED",
    "Fast": "RGDS_HUD_FAST",
    "Preparing graphics\u2026": "RGDS_HUD_PREPARING",
    # The bridge's RetroAchievements card (DSCore's unlocks on the lower screen)
    "Achievement unlocked": "RGDS_HUD_ACHIEVEMENT_UNLOCKED",
    "RetroAchievements": "RGDS_HUD_RETROACHIEVEMENTS",
    # The bridge's "Where you left off" and "Welcome back" cards (the play journal, on resume and on opening the lid)
    "Where you left off": "RGDS_HUD_LEFT_OFF",
    "Welcome back": "RGDS_HUD_WELCOME_BACK",
    "Away for {0}": "RGDS_HUD_AWAY",
    # The bridge's card while a game saves on its way home
    "Saving your progress\u2026": "RGDS_HUD_SAVING",
    "Returning home\u2026": "RGDS_HUD_RETURNING",
    "Please keep your handheld on": "RGDS_HUD_KEEP_ON",
    # The bridge's notes for the checkpoint buttons
    "Checkpoint saved": "RGDS_HUD_CHECKPOINT_SAVED",
    "Checkpoint loaded": "RGDS_HUD_CHECKPOINT_LOADED",
    "Could not save": "RGDS_HUD_SAVE_FAILED",
    "Could not load": "RGDS_HUD_LOAD_FAILED",
    "Made with other updates or mods": "RGDS_HUD_OTHER_CONTENT",
    "No checkpoint yet": "RGDS_HUD_NO_CHECKPOINT",
    "This game keeps no checkpoints": "RGDS_HUD_OWN_SAVES"
}
CJK_FAMILIES = {"ja": "ja", "zh": "zh", "ko": "ko"}


def hud_words(app, data):
    """{env name: value} for the in-game HUD's words in the launcher's language.

    RGDS_HUD_VOLUME / _MUTED / _FAST / _PREPARING carry the translations from assets/locales;
    RGDS_HUD_FAMILY names the CJK font family (ja, zh, ko) the language needs.
    A missing language or file leaves the English words built into the HUD.
    """
    env = {}
    try:
        language = read_fields(Path(data) / "preferences.ini").get("language", "en-US")
        if not re.fullmatch(r"[A-Za-z]{2,3}(-[A-Za-z0-9]{2,4})?", language):
            return env
        family = CJK_FAMILIES.get(language.split("-")[0].lower())
        if family:
            env["RGDS_HUD_FAMILY"] = family
        wanted = HUD_WORDS
        for line in (Path(app) / "assets/locales" / (language + ".tsv")).read_text(encoding="utf-8").splitlines():
            key, tab, value = line.partition("\t")
            if tab and key in wanted and value:
                env[wanted[key]] = value
    except (OSError, UnicodeDecodeError):
        pass
    return env
