#!/usr/bin/env python3
"""Checks when host/wake.py lets the PC sleep, and for how long."""
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../host"))
import wake


def check(ok, what):
    print("PASS" if ok else "FAIL", "", what)
    if not ok:
        sys.exit(1)


class Pc:
    """Its clock starts when the game gets paused"""

    def __init__(self, **values):
        self.now, self.sleeper, self.slept = 0, wake.Sleeper(), []
        self.values = {"wait_for": 3600, "idle": None, "lid_closed": False, "joined": False, "percent": 90,
                       "charging": False, **values}
        self.touched_at = 0

    def run(self, until, idle=True, **values):
        """Lives until then, and notes (when, for how long) it sleeps"""
        self.values.update(values)
        while self.now < until:
            self.now += 5
            if idle:
                self.values["idle"] = self.now - self.touched_at
            seconds = self.sleeper.look(self.now, self.now, **self.values)
            if seconds is not None:
                self.slept.append((self.now, seconds))
                if seconds == 0:
                    return self
                self.now += seconds
                self.touched_at = self.now   # GNOME may count waking up as somebody being there
                self.sleeper.woke(self.now, True)
        return self


pc = Pc(lid_closed=True).run(3 * 3600, idle=False)
check(pc.slept[0][0] == 3600 and all(s == 300 for _, s in pc.slept), "break: awake for an hour, then sleeps in pieces")
gaps = {b[0] - a[0] - 300 for a, b in zip(pc.slept, pc.slept[1:])}
check(gaps == {45}, "break: looks for the 3DS for 45 seconds each time")
pc.run(12 * 3600, idle=False)
check(pc.slept[-1][1] == 0 and 9 * 3600 <= pc.slept[-1][0] < 9 * 3600 + 400, "break: after eight more hours it sleeps for good")
pc = Pc(lid_closed=True).run(2 * 3600, idle=False).run(3 * 3600, idle=False, percent=20)
check(pc.slept[-1][1] == 0 and pc.slept[-1][0] < 2 * 3600 + 400, "break: a low battery ends it")
check(Pc(lid_closed=True, percent=15, charging=True).run(3700, idle=False).slept[0][1] == 300, "break: but not while charging")
check(Pc(lid_closed=True, wait_for=3 * 3600).run(4 * 3600, idle=False).slept[0][0] == 3 * 3600, "break: waits as long as chosen")
check(Pc().run(2 * 3600).slept[0][0] == 3600 and len(Pc().run(2 * 3600).slept) > 5, "break: also with an open lid if nobody is there")
check(not Pc().run(9 * 3600, idle=False).slept, "break: other desktops decide for themselves")

pc = Pc()
pc.touched_at = 3500
pc.run(3 * 3600)
check(pc.slept[0][0] == 3500 + 600, "break: not while somebody uses the PC")
pc = Pc(lid_closed=True).run(3600, idle=False)
pc.values["joined"] = True
woken = pc.now
pc.run(woken + 170, idle=False)
check(len(pc.slept) == 1, "break: gives a 3DS on the direct link more time")
sleeper = wake.Sleeper()
sleeper.woke(5000, True)
values = {"wait_for": 3600, "lid_closed": False, "joined": False, "percent": 90, "charging": False}
check(sleeper.look(5050, 5050, idle=20, **values) is None and sleeper.look(5300, 5300, idle=270, **values) is None and
      sleeper.look(5700, 5700, idle=670, **values) == 300, "break: stays awake if somebody comes back to the PC")
sleeper = wake.Sleeper()
sleeper.woke(5000, False)
values["lid_closed"] = True
check(sleeper.look(5200, 5200, idle=None, **values) is None and sleeper.look(5300, 5300, idle=None, **values) == 300,
      "break: leaves the PC alone for five minutes after somebody woke it")
check(sleeper.look(5400, None, idle=None, **values) is None, "break: the 3DS is back")

# The hotspot after sleeping, with fake scripts
with tempfile.TemporaryDirectory() as folder:
    folder, said, restarted = Path(folder), [], []
    wake.HERE, wake.HOTSPOT_RUNS, wake.TRUSTED = folder, folder / "leases", folder / "trusted"
    wake.time.sleep, sleep = lambda _: None, wake.time.sleep

    def hotspot(script):
        """What it was asked for"""
        (folder / "asked").write_text("")
        (folder / "hotspot.sh").write_text(f'#!/bin/bash\necho "$1" >> {folder}/asked\n{script}\n')
        (folder / "hotspot.sh").chmod(0o755)
        restarted.append(wake.bring_back_hotspot(said.append))
        return set((folder / "asked").read_text().split())

    check(not hotspot("echo The hotspot is off."), "hotspot: stays off if it was off")
    wake.HOTSPOT_RUNS.touch()
    check(hotspot("echo Network: x") == {"status"} and not said, "hotspot: nothing to do if it survived")
    check(hotspot("echo The hotspot is off.") == {"status"} and "needs the password" in said[-1],
          "hotspot: does not ask for the password on its own")
    wake.TRUSTED.symlink_to(folder / "hotspot.sh")
    check(hotspot("echo Password: secret") == {"status", "start"} and "back after" in said[-1] and
          "secret" not in "".join(said), "hotspot: comes back after sleeping")
    hotspot("echo no luck >&2; exit 1")
    check("did not come back: no luck" in said[-1], "hotspot: says what went wrong")
    check(restarted == [False, False, False, True, False], "hotspot: knows whether it had to start it")
    wake.time.sleep = sleep
wake.bring_back_hotspot = lambda log: calls.append(("hotspot",))

# The rest, with fake programs and a fake clock
said, calls, times = [], [], {"boot": 10000.0, "awake": 9000.0}
wake.clock = lambda: times["boot"]
wake.time.monotonic = lambda: times["awake"]
wake.time.time = lambda: times["boot"]
wake.is_lid_closed, wake.idle_time = lambda: True, lambda: None
wake.heat_guard.run = lambda *c: calls.append(c) or wake.subprocess.CompletedProcess(c, 0, "", "")
wake.subprocess.run = lambda c, **_: calls.append(tuple(c))
wake.subprocess.Popen = lambda c, **_: calls.append(tuple(c))


class Paused:
    @staticmethod
    def stat():
        return os.stat_result([0] * 8 + [6000, 0])


class Battery:
    percent, charging = 80, False


def later(awake, asleep=0):
    times["awake"] += awake
    times["boot"] += awake + asleep
    watch.look(Paused, 3600, False, Battery)


watch = wake.Watch(said.append)
later(1)
check([c for c in calls if c[0] == "systemd-run"][0][5] == "--on-active=300" and calls[-1] == ("systemctl", "suspend"),
      "break: sets the alarm, then sleeps")
later(1)
later(1, asleep=299)
check("the clock" in said[-1] and any(str(c[0]).endswith("desktop.sh") for c in calls[-2:]), "break: knows that the clock woke it")
watch.repair.join()
check(("hotspot",) in calls, "break: looks after the hotspot then")
later(30)
check(calls[-1] != ("systemctl", "suspend"), "break: waits for the 3DS")
later(20)
check(calls[-1] == ("systemctl", "suspend"), "break: sleeps again")
later(5, asleep=100)
check("somebody" in said[-1] and any("stop" in c for c in calls[-2:]), "break: knows that somebody else woke it, and drops the alarm")
later(400)
later(70)
check(said[-1] == "it did not fall asleep", "break: notices if sleeping does not work")

# The hotspot needs 26 seconds to come back
watch = wake.Watch(said.append)
later(400)
wake.bring_back_hotspot = lambda log: times.update(boot=times["boot"] + 26, awake=times["awake"] + 26) or True
later(1, asleep=299)
watch.repair.join()
calls.clear()
later(40)
check(("systemctl", "suspend") not in calls, "break: waits 45 seconds from when the hotspot is back")
later(10)
check(("systemctl", "suspend") in calls, "break: and not longer")
