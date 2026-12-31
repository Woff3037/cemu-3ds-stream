"""Lets the PC sleep during a long break, and look for the 3DS from time to time. Part of pc_status.py.

A closed 3DS cannot wake the PC. So after the first hour, or the time chosen on the 3DS, the PC only
sleeps for a few minutes at once: its clock wakes it up, it waits a moment for the 3DS, and sleeps
again. That goes on for some hours, or until the battery gets low. Then it sleeps for good.
"""
import filecmp
import re
import subprocess
import threading
import time
from pathlib import Path

import heat_guard

HERE = Path(__file__).resolve().parent
UNIT = "cemu-3ds-stream-wake"
HOTSPOT_RUNS = Path("/run/cemu3ds/leases")                                 # both from hotspot.sh
TRUSTED = Path("/usr/local/libexec/cemu-3ds-stream/hotspot.sh")
EVERY = 300            # seconds of sleep at once. The app on the 3DS waits a bit longer than that.
LOOK_FOR = 45          # seconds to wait for the 3DS each time
JOINED_FOR = 180       # seconds, if it is already on the direct link
GO_ON_FOR = 8 * 3600   # seconds
LOW = 20               # % of the battery
IDLE = 600             # seconds without mouse and keyboard, until nobody seems to be at the PC
LEAVE_ALONE = 300      # seconds after somebody woke it up


class Sleeper:
    """Decides when to sleep. look() returns None, or the seconds to sleep, where 0 is for good.
    All times are seconds of a clock that also runs during sleep."""

    def __init__(self):
        self.woke_at = None        # by the clock
        self.not_before = 0

    def woke(self, now, by_clock):
        self.woke_at = now if by_clock else None
        self.not_before = now + (0 if by_clock else LEAVE_ALONE)

    def is_alone(self, now, idle, lid_closed):
        if lid_closed:
            return True
        if idle is None:
            return False
        if self.woke_at is not None:   # waking up may count as somebody being there
            return idle >= now - self.woke_at - 5
        return idle >= IDLE

    def look(self, now, break_for, wait_for, idle, lid_closed, joined, percent, charging):
        """break_for: how long the game has been paused, or None. wait_for: how long to stay awake."""
        if break_for is None or break_for < wait_for:
            self.woke_at = None
            return None
        if self.woke_at is not None and now < self.woke_at + (JOINED_FOR if joined else LOOK_FOR):
            return None
        if now < self.not_before or not self.is_alone(now, idle, lid_closed):
            self.woke_at = None
            return None
        if break_for >= wait_for + GO_ON_FOR or percent is not None and percent <= LOW and not charging:
            return 0
        return EVERY


def clock():
    return time.clock_gettime(time.CLOCK_BOOTTIME)


def idle_time():
    """Seconds without mouse and keyboard, if the desktop is GNOME"""
    out = heat_guard.run("busctl", "--user", "call", "org.gnome.Mutter.IdleMonitor",
                         "/org/gnome/Mutter/IdleMonitor/Core", "org.gnome.Mutter.IdleMonitor", "GetIdletime").stdout
    found = re.fullmatch(r"t (\d+)\s*", out)
    return int(found[1]) / 1000 if found else None


def is_lid_closed():
    """With the lid mode, as the PC would sleep anyway otherwise"""
    closed = heat_guard.run("busctl", "get-property", "org.freedesktop.login1", "/org/freedesktop/login1",
                            "org.freedesktop.login1.Manager", "LidClosed").stdout.strip() == "b true"
    return closed and heat_guard.run(HERE / "lid.sh", "status").stdout.strip() == "on"


def bring_back_hotspot(log):
    """Some Wi-Fi cards forget the access point when the PC sleeps. This takes some seconds.
    Returns whether it had to start it again."""
    if not HOTSPOT_RUNS.exists():
        return False   # it was off
    for _ in range(3):
        if heat_guard.run(HERE / "hotspot.sh", "status").stdout.startswith("Network"):
            return False
        time.sleep(0.3)
    if not (TRUSTED.exists() and filecmp.cmp(HERE / "hotspot.sh", TRUSTED, shallow=False)):
        log("the hotspot is gone after sleeping, and starting it needs the password")
        return False
    start = time.monotonic()
    try:   # not its output, as that has the hotspot's password
        done = subprocess.run([HERE / "hotspot.sh", "start", heat_guard.RUN / "lock"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE, text=True, timeout=60, check=False)
        problem = done.stderr.strip() if done.returncode else None
    except subprocess.TimeoutExpired:
        problem = "no answer"
    log(f"the hotspot did not come back: {problem}" if problem else
        f"the hotspot was gone after sleeping, back after {time.monotonic() - start:.0f} seconds")
    return not problem


class Watch:
    """Does what the Sleeper decides. Call look() about once a second."""

    def __init__(self, log):
        self.log, self.sleeper = log, Sleeper()
        self.asleep_before = self.total_sleep()
        self.asked_at = self.seconds = None
        self.next_look = 0
        self.repair = None

    def look_after_hotspot(self):
        if bring_back_hotspot(self.log) and self.sleeper.woke_at is not None:
            self.sleeper.woke_at = clock()   # the 3DS could not find this PC before

    @staticmethod
    def total_sleep():
        return clock() - time.monotonic()

    def go(self, seconds):
        self.asked_at, self.seconds = clock(), seconds
        if seconds:
            # The user's systemd may do that without a password, unlike rtcwake
            done = heat_guard.run("systemd-run", "--user", "--quiet", "--collect", f"--unit={UNIT}",
                                  f"--on-active={seconds}", "--timer-property=WakeSystem=true",
                                  "--timer-property=AccuracySec=1", "true")
            if done.returncode:
                self.log(f"cannot set an alarm: {done.stderr.strip()}")
                self.seconds = 0
        self.log(f"long break: going to sleep {f'for {seconds} seconds' if self.seconds else 'until somebody wakes this PC'}")
        subprocess.run(["systemctl", "suspend"], check=False)

    def look(self, paused, wait_for, joined, battery):
        now, slept = clock(), self.total_sleep() - self.asleep_before
        if slept > 1:
            self.asleep_before += slept
            by_clock = bool(self.asked_at is not None and self.seconds and now >= self.asked_at + self.seconds - 3)
            self.log(f"slept for {slept:.0f} seconds, {'the clock' if by_clock else 'somebody'} woke this PC")
            if self.seconds:
                heat_guard.run("systemctl", "--user", "stop", f"{UNIT}.timer")
            self.asked_at = self.seconds = None
            self.sleeper.woke(now, by_clock)
            self.repair = threading.Thread(target=self.look_after_hotspot, daemon=True)
            self.repair.start()
            if by_clock:   # the screen may stay off
                subprocess.Popen([HERE / "desktop.sh", "blank"], stdin=subprocess.DEVNULL)
        if self.asked_at is not None:
            if now < self.asked_at + 60:
                return
            self.log("it did not fall asleep")
            if self.seconds:
                heat_guard.run("systemctl", "--user", "stop", f"{UNIT}.timer")
            self.asked_at = self.seconds = None
            self.sleeper.woke(now, False)
        if now < self.next_look or self.repair and self.repair.is_alive():
            return
        self.next_look = now + 5
        try:
            break_for = time.time() - paused.stat().st_mtime
        except OSError:
            break_for = None
        long = break_for is not None and break_for >= wait_for   # or it needs no other questions
        seconds = self.sleeper.look(now, break_for, wait_for, idle_time() if long else None,
                                    long and is_lid_closed(), joined, battery.percent, battery.charging)
        if seconds is not None:
            self.go(seconds)
