#!/usr/bin/python3
"""Looks after the heat while the lid is closed, perhaps in a bag. lid.sh starts it, and stops it when
the lid opens.

When the PC gets warm, it tries out whether the fans help. In a closed bag they only move warm air
around, so then they rest, which saves power. If it gets hot, the 3DS shows a warning. When it gets too
hot, the PC goes to sleep, and the game stays in memory. If sleeping does not work, it shuts down.

Only the fans of laptops with asusctl can be controlled. Everything else works without that.
"""
import os
import re
import signal
import subprocess
import sys
import time
from collections import deque
from pathlib import Path

HERE = Path(__file__).resolve().parent
RUN = Path(os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}") / "cemu-3ds-stream"
HWMON = Path(os.environ.get("CEMU3DS_HWMON") or "/sys/class/hwmon")
SAVED = Path(os.environ.get("CEMU3DS_STATE") or Path.home() / ".config/cemu-3ds-stream") / "fan-curves"
TITLE = "Cemu 3DS Stream"

EVERY = 2          # seconds between two looks
# °C for each part. "chip" is the processor and its graphics. Wi-Fi cards stand more: the driver of
# the tested one slows it down from 105 °C. With a closed lid it reached 73 °C, and strong fans only
# brought it to 66 °C, so with lower values they would never stop.
WARM = {"chip": 60, "wifi": 78, "ssd": 60}    # from here it tries the fans
COOL = {"chip": 50, "wifi": 72, "ssd": 50}    # and below, they are back to normal
WARN = {"chip": 70, "wifi": 83, "ssd": 65}    # from here the 3DS shows a warning
LIMIT = {"chip": 85, "wifi": 90, "ssd": 70}   # from here the PC goes to sleep
CHIP_LIMIT = {"yes": 90, "unknown": LIMIT["chip"], "no": 80}   # depends on whether the fans help
TOO_HOT_FOR = 60   # seconds
TRY_FOR = 90       # seconds
HELPS = 3          # °C that the fans have to bring in that time
TRY_AGAIN = 600    # seconds
WARN_FOR = 10      # seconds
WARN_AGAIN = 60    # seconds
NAMES = {"chip": "processor", "wifi": "Wi-Fi card", "ssd": "SSD"}
CHIPS = {"k10temp": "chip", "coretemp": "chip", "zenpower": "chip", "amdgpu": "chip", "xe": "chip", "i915": "chip",
         "nvme": "ssd", "ath12k_hwmon": "wifi", "ath11k_hwmon": "wifi", "iwlwifi_1": "wifi"}

STRONG = "0c:60%,30c:60%,40c:70%,50c:70%,60c:80%,70c:90%,80c:100%,90c:100%"
# The fans' own chip follows this, so it still protects the PC if this program is gone
RESTING = "0c:0%,40c:0%,50c:0%,60c:0%,74c:0%,76c:50%,80c:100%,90c:100%"


class Judge:
    """Decides what to do. It gets the time and the temperatures, and returns "fans strong",
    "fans rest", "fans normal", "sleep", or None."""

    def __init__(self, can_control):
        self.can_control = can_control
        self.fans = "normal"
        self.help = "unknown"    # whether the fans help the processor
        self.history = deque()   # (time, temperatures)
        self.part = None         # what the fans were changed for
        self.trial_ends = None
        self.expected = {}       # °C that a part would reach without the fans
        self.next_trial = {}
        self.hot_since = None

    def average(self, now, part, newest=20, oldest=None):
        """Short peaks are normal, so only averages count"""
        values = [t[part] for when, t in self.history
                  if part in t and (when > now - newest if oldest is None else now - oldest < when <= now - newest)]
        return sum(values) / len(values) if values else None

    def steady(self, now):
        found = {part: self.average(now, part) for part in WARM}
        return {part: t for part, t in found.items() if t is not None}

    def warning(self, now):
        """(part, temperature) of the part that is the furthest above its limit for a warning, or None"""
        over = [(t - WARN[part], part, t) for part, t in self.steady(now).items() if t >= WARN[part]]
        return max(over)[1:] if over else None

    def set_fans(self, how):
        if how == self.fans:
            return None
        self.fans = how
        return "fans " + how

    def no_use(self):
        if self.part == "chip":
            self.help = "no"
        # The processor may still need them, so they only rest if they do not help it either
        return self.set_fans("rest" if self.help == "no" else "normal")

    def look(self, now, temperatures):
        self.history.append((now, temperatures))
        while self.history[0][0] <= now - 60:
            self.history.popleft()
        steady = self.steady(now)

        limits = {**LIMIT, "chip": CHIP_LIMIT[self.help]}
        if not any(t >= limits[part] for part, t in steady.items()):
            self.hot_since = None
        elif self.hot_since is None:
            self.hot_since = now
        elif now - self.hot_since >= TOO_HOT_FOR:
            self.hot_since = None
            return "sleep"

        if not self.can_control:
            return None
        if self.trial_ends is not None:
            if now < self.trial_ends:
                return None
            self.trial_ends = None
            if steady.get(self.part, 0) > self.expected[self.part] - HELPS:
                return self.no_use()
            if self.part == "chip":
                self.help = "yes"
            return None

        warm = {part: t - WARM[part] for part, t in steady.items() if t >= WARM[part]}
        if self.fans != "normal" and not warm and steady.get(self.part, 0) < COOL[self.part]:
            self.help = "unknown"
            return self.set_fans("normal")
        due = [part for part in warm if now >= self.next_trial.get(part, 0)]
        if not due:
            return None
        part = max(due, key=warm.get)
        self.next_trial[part] = now + TRY_AGAIN
        if self.fans == "strong":
            # They already run, so stopping them would be the only way to compare. It is enough to see
            # that it did not get much hotter than expected without them.
            if part in self.expected and steady[part] > self.expected[part] + HELPS:
                self.part = part
                return self.no_use()
            self.expected.setdefault(part, steady[part])
            return None
        # If it is getting warmer anyway, the fans already help by slowing that down. Not for the
        # processor: it changes too fast, and its limit depends on this, so rather be strict.
        before = self.average(now, part, 40, 60) if part != "chip" else None
        rise = min(max(steady[part] - before, 0), 1.5) if before is not None else 0
        self.expected = {part: steady[part] + rise * TRY_FOR / 40}
        self.part, self.trial_ends = part, now + TRY_FOR
        return self.set_fans("strong")


class Warnings:
    """Decides what the 3DS shows. show(text, urgent) draws a bar over the game, hide() removes it."""

    def __init__(self, show, hide):
        self.show, self.hide = show, hide
        self.urgent = False
        self.until = None    # when the bar goes away
        self.next = 0

    def look(self, now, hot, too_hot):   # hot: (part, temperature) or None
        if too_hot:   # stays until it is cooler, or the PC sleeps
            if not self.urgent:
                self.urgent = self.show("Too hot! This PC goes to sleep in a minute.", True)
        elif self.urgent:
            self.hide()
            self.urgent, self.until, self.next = False, None, now + WARN_AGAIN
        elif self.until is not None and now >= self.until:
            self.hide()
            self.until = None
        elif hot and now >= self.next:
            # Nobody sees it while the game is paused, so then it is tried again at the next look
            if self.show(f"The PC's {NAMES[hot[0]]} is hot: {hot[1]:.0f} °C. Give it some air.", False):
                self.until, self.next = now + WARN_FOR, now + WARN_AGAIN


class Bar:
    """Draws on the hidden desktop, which is what the 3DS shows. labnag is a part of labwc."""

    def __init__(self):
        self.process = None

    def show(self, text, urgent):
        self.hide()
        try:
            display = (RUN / "display").read_text().strip()
        except OSError:
            return False
        # Never on the real desktop, which would be used without a name
        if not display or not (RUN.parent / display).exists() or (RUN / "paused").exists():
            return False
        try:
            self.process = subprocess.Popen(
                ["labnag", "--message", text, "--edge", "top", "--layer", "overlay", "--keyboard-focus", "none",
                 "--font", "Sans Bold 22", "--background-color", "B91C1C" if urgent else "B45309",
                 "--text-color", "FFFFFF", "--border-bottom-size", "0", "--message-padding", "12"],
                env={**os.environ, "WAYLAND_DISPLAY": display}, stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except OSError:
            return False
        log(f"on the 3DS: {text}")
        return True

    def hide(self):
        if self.process:
            self.process.kill()
            self.process.wait()
            self.process = None


def temperatures():
    """The highest temperature of each kind, in °C"""
    found = {}
    for folder in HWMON.iterdir():
        try:
            kind = CHIPS.get((folder / "name").read_text().strip())
        except OSError:
            continue
        for sensor in folder.glob("temp*_input") if kind else ():
            try:
                value = int(sensor.read_text()) / 1000
            except (OSError, ValueError):
                continue
            if 0 < value < 130:
                found[kind] = max(value, found.get(kind, 0))
    return found


def run(*command):
    try:
        return subprocess.run(command, capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.TimeoutExpired):
        return subprocess.CompletedProcess(command, 1, "", "")


class Fans:
    """The fan curves in asusctl. The old ones are kept in a file, so that they come back even if this
    program or the PC is stopped the hard way."""

    def __init__(self):
        self.restore()
        self.available = bool(self.profile() and self.read(self.profile()))

    @staticmethod
    def profile():
        found = re.search(r"Active profile: (\w+)", run("asusctl", "profile", "get").stdout)
        return found and found[1]

    @staticmethod
    def read(profile):
        """[(fan, curve, whether it is in use)]"""
        text = run("asusctl", "fan-curve", "--mod-profile", profile).stdout
        curves = []
        for fan, pwm, temp, enabled in re.findall(
                r"fan: (\w+),\s*pwm: \(([\d, ]+)\),\s*temp: \(([\d, ]+)\),\s*enabled: (\w+)", text):
            points = zip(re.findall(r"\d+", temp), re.findall(r"\d+", pwm))
            curves.append((fan.lower(), ",".join(f"{t}c:{p}" for t, p in points), enabled))
        return curves

    @staticmethod
    def write(profile, curves):
        for fan, curve, enabled in curves:
            base = ("asusctl", "fan-curve", "--mod-profile", profile, "--fan", fan)
            if run(*base, "--data", curve).returncode or run(*base, "--enable-fan-curve", enabled).returncode:
                return False
        return True

    def change(self, curve):
        profile = self.profile()
        if not profile:
            return
        if not SAVED.exists():
            old = self.read(profile)
            if not old:
                return
            new = SAVED.with_suffix(".new")
            new.write_text("".join(f"{profile} {fan} {points} {enabled}\n" for fan, points, enabled in old))
            new.replace(SAVED)
        lines = [line.split() for line in SAVED.read_text().splitlines()]
        if lines[0][0] != profile:   # the charger was plugged in or out
            self.restore()
            self.change(curve)
            return
        self.write(profile, [(fan, curve, "true") for _, fan, _, _ in lines])

    def restore(self):
        if not SAVED.exists():
            return
        lines = [line.split() for line in SAVED.read_text().splitlines()]
        if all(self.write(profile, [(fan, points, enabled)]) for profile, fan, points, enabled in lines):
            SAVED.unlink()

    def set(self, how):
        if how == "normal":
            self.restore()
        else:
            self.change(STRONG if how == "strong" else RESTING)


def log(text):
    print(time.strftime("%T"), text, flush=True)


def tell(heading, text):
    run("notify-send", f"--app-name={TITLE}", f"--icon={HERE}/icon.svg", heading, text)


def main():
    if sys.argv[1:] == ["restore"]:   # after this program was stopped the hard way
        Fans()
        return
    if sys.argv[1:]:
        sys.exit(__doc__)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit())
    fans = Fans()
    judge = Judge(fans.available)
    bar = Bar()
    warnings = Warnings(bar.show, bar.hide)
    log("watching the heat, " + ("and the fans" if fans.available else "but the fans cannot be controlled"))
    tries, slept_at, profile, next_note = 0, 0, fans.profile() if fans.available else None, 0
    try:
        while True:
            now = time.monotonic()
            heat = temperatures()
            decision = judge.look(now, heat)
            warnings.look(now, judge.warning(now), judge.hot_since is not None)
            shown = ", ".join(f"{k} {v:.0f}" for k, v in sorted(heat.items()))
            if now >= next_note:
                next_note = now + 60
                log(f"{shown} °C, fans {judge.fans}, they help: {judge.help}")
                if judge.fans != "normal" and fans.profile() != profile:
                    profile = fans.profile()
                    fans.set("strong" if judge.fans == "strong" else "rest")
            if decision and decision.startswith("fans"):
                log(f"{shown} °C: {decision}")
                fans.set(decision.split()[1])
            elif decision == "sleep":
                tries = tries + 1 if now - slept_at < 600 else 1
                slept_at = now
                if tries > 2:
                    log(f"{shown} °C: sleeping does not help, shutting down")
                    fans.restore()
                    run("systemctl", "poweroff")
                    time.sleep(30)
                    continue
                log(f"{shown} °C: too hot, going to sleep")
                clock = time.time()
                run("systemctl", "suspend")
                time.sleep(10)
                if time.time() - clock > 60:   # it did sleep, and is awake again
                    tries = 0
                    tell("This PC was too hot, so it went to sleep",
                         "The game was paused meanwhile, and is still open.")
            time.sleep(EVERY)
    finally:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        bar.hide()
        fans.restore()
        log("stopped, the fans are back to normal")


if __name__ == "__main__":
    main()
