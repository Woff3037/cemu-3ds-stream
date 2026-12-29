#!/usr/bin/env python3
"""Checks host/heat_guard.py with simulated laptops, on a desk and in a bag."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../host"))
import heat_guard


def simulate(watts, fresh_air, hours=2, can_control=True, load=lambda t: 1.0):
    """Returns [(time, decision)] and the highest temperature. The case stays warm in a bag."""
    judge = heat_guard.Judge(can_control)
    chip = case = 35.0
    decisions, highest = [], 0
    for t in range(0, int(hours * 3600), heat_guard.EVERY):
        fans = {"strong": 1.0, "normal": 0.35, "rest": 0.0}[judge.fans]
        power = watts * load(t)
        # The fans take heat from the chip to the air around, and fresh air takes it from there
        chip += heat_guard.EVERY * (power - (chip - case) * (0.6 + (1.5 if fresh_air else 0.1) * fans)) / 25
        lost = (case - 25) * ((0.5 + 1.5 * fans) if fresh_air else 0.22)
        case += heat_guard.EVERY * ((chip - case) * 0.6 - lost) / 900
        highest = max(highest, chip)
        decision = judge.look(t, {"chip": chip, "ssd": 40})
        if decision:
            decisions.append((t, decision))
            if decision == "sleep":
                break
    return decisions, highest, judge


def check(ok, what):
    print("PASS" if ok else "FAIL", "", what)
    if not ok:
        sys.exit(1)


names = lambda decisions: [d for _, d in decisions]
quiet, top, _ = simulate(6, False)
check(not quiet and top < heat_guard.WARM["chip"], f"heat: leaves a cool PC alone ({top:.0f} °C)")

desk, top, judge = simulate(30, True)
check(names(desk)[0] == "fans strong" and "fans rest" not in names(desk) and "sleep" not in names(desk),
      f"heat: on a desk, the fans help and stay on ({top:.0f} °C)")

bag, top, _ = simulate(9, False)
trials = names(bag).count("fans strong")
check(names(bag)[:2] == ["fans strong", "fans rest"] and "sleep" not in names(bag) and 3 <= trials <= 12,
      f"heat: in a bag they do not help and rest, with another try now and then ({trials} in 2 hours, {top:.0f} °C)")

hot, top, _ = simulate(20, False)
check(names(hot)[-1] == "sleep" and top < 90, f"heat: too hot in a bag, so it goes to sleep ({top:.0f} °C)")

blind, top, _ = simulate(40, False, can_control=False)
check(names(blind) == ["sleep"], "heat: also without control over the fans")

judge = heat_guard.Judge(True)
peaks = [judge.look(t, {"chip": 97 if t % 60 < 10 else 50}) for t in range(0, 1200, 2)]
check("sleep" not in peaks, "heat: short peaks do not count")

def warnings(heat, too_hot=lambda t: False, seen=lambda t: True):
    """Returns [(time, what the 3DS shows from then on)]"""
    shown, clock = [], [0]
    def show(text, urgent):
        if seen(clock[0]):
            shown.append((clock[0], "urgent" if urgent else "hot"))
        return seen(clock[0])
    bar = heat_guard.Warnings(show, lambda: shown.append((clock[0], "nothing")))
    for clock[0] in range(0, 200, 2):
        bar.look(clock[0], heat(clock[0]), too_hot(clock[0]))
    return shown


hot = lambda t: ("chip", 72) if t else None


judge = heat_guard.Judge(True)
judge.look(0, {"chip": 69, "wifi": 82, "ssd": 40})
none = judge.warning(0)
judge.look(30, {"chip": 71, "wifi": 88, "ssd": 40})
check(none is None and judge.warning(30) == ("wifi", 88) and not warnings(lambda t: None),
      "warning: each part has its own limit, and the worst one is named")
check(warnings(lambda t: hot(20 <= t < 100)) ==
      [(20, "hot"), (30, "nothing"), (80, "hot"), (90, "nothing")], "warning: 10 seconds, once a minute")
check(warnings(lambda t: hot(t < 60), seen=lambda t: t >= 40) == [(40, "hot"), (50, "nothing")],
      "warning: waits until someone sees it")
check(warnings(lambda t: hot(t < 90), lambda t: 4 <= t < 90) ==
      [(0, "hot"), (4, "urgent"), (90, "nothing")], "warning: before going to sleep, it stays until it is cooler")

judge = heat_guard.Judge(True)
wifi = [judge.look(t, {"chip": 45, "wifi": 92}) for t in range(0, 70, 2)]
check(wifi[-1] is None and wifi.count("sleep") == 1, "heat: a hot Wi-Fi card counts after a minute, too")


def wifi_card(with_fans, hours=1):
    """The card gets 2 °C warmer a minute up to 81 °C, with_fans is the change when they run"""
    judge, wifi, decisions = heat_guard.Judge(True), 60.0, []
    for t in range(0, int(hours * 3600), 2):
        wifi = min(max(wifi + (with_fans if judge.fans == "strong" else 2) / 30, 66), 81)
        decision = judge.look(t, {"chip": 46, "wifi": round(wifi), "ssd": 31})
        if decision:
            decisions.append(decision)
    return decisions, judge


helped, _ = wifi_card(-2)
check(helped[:3] == ["fans strong", "fans normal", "fans strong"], "heat: the fans also cool a warm Wi-Fi card")
useless, judge = wifi_card(2)
check(set(useless) == {"fans strong", "fans normal"} and 4 <= useless.count("fans strong") <= 7 and
      judge.help == "unknown", "heat: if they do not help it, they are left to the processor")
