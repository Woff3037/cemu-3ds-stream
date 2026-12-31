#!/usr/bin/env python3
"""Checks what host/pc_status.py decides and shows, without a battery or a desktop."""
import os
import sys
import tempfile
from pathlib import Path

power = tempfile.TemporaryDirectory()
os.environ["CEMU3DS_POWER"] = power.name
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../host"))
import pc_status as status


def check(ok, what):
    print("PASS" if ok else "FAIL", "", what)
    if not ok:
        sys.exit(1)


low = status.LowBattery()
said = []
for now in range(0, 3000, 1):
    percent = max(25 - now // 100, 4)
    decision = low.look(now, percent, False)
    if decision:
        said.append((percent, decision))
check(said == [(20, 20), (10, 10), (5, 5), (5, "sleep")], "battery: warns at 20 and 10 %, sleeps at 5 % after a minute")
check(low.look(3001, 4, False) is None, "battery: sleeps only once, so that the PC can still be used")
low.look(3002, 6, True)
check(low.look(3003, 6, False) == 10 and low.look(3004, 6, False) is None, "battery: warns again after charging")
low = status.LowBattery()
check(low.look(0, 3, False) == 5 and low.look(30, 3, True) is None and low.look(70, 3, False) == 5,
      "battery: the charger in time stops it")
check(status.LowBattery().look(0, None, True) is None, "battery: a PC without one is fine")

folder = Path(power.name) / "BAT0"
folder.mkdir()
def put(**values):
    for name, value in values.items():
        (folder / name).write_text(f"{value}\n")
put(capacity=50, status="Discharging", voltage_now=16000000, charge_now=2000000, current_now=1000000)
battery = status.Battery()
battery.look(0)
check(abs(battery.left - 2) < 0.01 and status.battery_text(50, False, battery.left) == ("PC 50% 2h", 0),
      "battery: works out the time that is left")
put(current_now=4000000)
battery.look(2)
check(battery.left > 1.8, "battery: a short peak hardly changes that")
put(status="Charging")
battery.look(4)
check(status.battery_text(battery.percent, battery.charging, battery.left) == ("PC 50% +", 0), "battery: charging")
check(status.battery_text(9, False, 0.4) == ("PC 9% 20m", 2), "battery: red when it is very low")

check(status.heat_text({"chip": 50, "wifi": 72, "ssd": 31}) == ("Wi-Fi 72°", 0) and
      status.heat_text({"chip": 72, "wifi": 72}) == ("CPU 72°", 1) and status.heat_text({}) is None,
      "heat: shows the part that is closest to its limit")
dump = "Station 00 (on cemu3ds0)\n\tsignal:  \t{} [-60, -62] dBm\n\tsignal avg:\t-50 dBm\n"
check([status.link_text(status.link_signal(dump.format(s)))[0] for s in (-55, -70, -80)] ==
      ["Link good", "Link fair", "Link weak"] and status.link_text(status.link_signal("")) is None,
      "link: good, fair or weak")
