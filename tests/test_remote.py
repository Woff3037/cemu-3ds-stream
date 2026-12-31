#!/usr/bin/env python3
"""Checks host/remote.py: who may give orders, what they do, and what the page PC STATUS says."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

place = tempfile.TemporaryDirectory()
os.environ["CEMU3DS_STATE"] = os.environ["XDG_RUNTIME_DIR"] = place.name
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../host"))
import remote


def check(ok, what):
    print("PASS" if ok else "FAIL", "", what)
    if not ok:
        sys.exit(1)


folder = Path(place.name)
(folder / "cemu-3ds-stream").mkdir()
if shutil.which("openssl"):
    (folder / "openssl.cnf").write_text("[req]\ndistinguished_name = dn\n[dn]\n")
    os.environ["OPENSSL_CONF"] = str(folder / "openssl.cnf")

    def new_console(name):
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=test", "-days", "9",
                        "-keyout", folder / f"{name}.key", "-out", folder / f"{name}.pem"], check=True, capture_output=True)

    def order(name, number, what):
        signature = subprocess.run(["openssl", "dgst", "-sha256", "-sign", folder / f"{name}.key"], check=True,
                                   input=remote.SIGNED + number + what, capture_output=True).stdout
        return remote.MAGIC + number + what + signature

    for name in "mine", "other", "blocked":
        new_console(name)
    (folder / "state.json").write_text(json.dumps({"root": {"named_devices": [
        {"cert": "nonsense", "enabled": "true"}, {"cert": (folder / "blocked.pem").read_text(), "enabled": "false"},
        {"cert": (folder / "mine.pem").read_text(), "enabled": "true"}]}}))
    door, me, stranger = remote.Door(), ("10.0.0.2", 5), ("10.0.0.3", 5)
    answer, what, full = door.look(0, me, b"3PCS")
    check(len(answer) == 20 and what is None and not full, "page: says nothing before a 3DS has proved who it is")
    first = order("mine", answer[4:], b"?0")
    check(door.look(1, me, first)[1:] == (b"?0", True), "page: a paired 3DS gets in")
    check(door.look(2, me, first) == (None, None, False), "page: a repeated order does not count")
    answer, what, full = door.look(3, me, b"3PCS")
    check(full and door.look(3, stranger, b"3PCS")[2] is False, "page: further questions need no signature, but only its own")
    good = order("mine", answer[4:], b"Z1")
    for wrong in (good[:20] + b"L1" + good[22:], good[:-1] + bytes([good[-1] ^ 1]), good[:-1], good[:30], good[:21],
                  order("other", answer[4:], b"Z1"), order("blocked", answer[4:], b"Z1"),
                  order("mine", b"x" * 16, b"Z1"), good[:22] + b"\0" * 256, good[:22] + b"\xff" * 256):
        assert door.look(3, me, wrong) == (None, None, False)
    check(door.look(3, stranger, good) == (None, None, False), "page: changed, foreign and unsigned orders do nothing")
    check(door.look(3, me, good)[1] == b"Z1", "page: the real one counts")
    check(door.look(30, me, b"3PCS")[2] is False, "page: after a break it has to prove itself again")
    for i in range(100):
        door.look(31, ("10.0.0.4", i), b"3PCS")
    check(len(door.numbers) == 32, "page: many strangers do not fill the memory")
else:
    print("SKIP  page: signatures, as openssl is missing")

# The buttons, with a fake power mode
mode = ["balanced"]
def bus(verb, *rest):
    if verb == "set-property":
        mode[0] = rest[-1]
    return f's "{mode[0]}"\n' if mode[0] else ""
remote.bus = bus
desk = remote.Desk(lambda text: None)
check(desk.switches() == b"0010", "buttons: how they start")
for what in b"L1", b"P1", b"H3", b"X1", b"H9", b"L7":
    desk.take(0, what)
check(desk.switches() == b"1130" and mode == ["power-saver"], "buttons: line, power and waiting")
run = folder / "cemu-3ds-stream"
desk.power.restore()
check(mode == ["balanced"], "buttons: the power mode comes back at the end")
desk.take(0, b"P1")
mode[0] = "performance"
desk.power.restore()
check(mode == ["performance"], "buttons: but not if somebody chose another one on the PC")
mode[0] = "power-saver"
desk.take(0, b"P0")
check(mode == ["balanced"], "buttons: stops saving power, even if it did from the start")
mode[0] = None
check(desk.switches()[1:2] == b"-", "buttons: a PC without power modes")
desk.take(100, b"Z1")
check(desk.switches()[3:] == b"1" and not desk.is_time_to_sleep(103), "sleep: waits until the 3DS has left")
(run / "paused").touch()
check(desk.is_time_to_sleep(104) and not desk.is_time_to_sleep(105), "sleep: then once")
(run / "paused").unlink()
desk.take(200, b"Z1")
check(not desk.is_time_to_sleep(210) and desk.is_time_to_sleep(216), "sleep: without a game after 15 seconds")

text = remote.lines((18, False, 1.24, 21.4), {"chip": 46.2, "wifi": 84, "ssd": 40}, [2400, 0, 3100], -55,
                    ("/roms/Super Game (USA) (v1)/title.tmd", 2520), "22:14").decode("latin-1").split("\n")
check(text == ["1Battery\t18%, 70 min left, 21 W", "1Heat\tCPU 46°  Wi-Fi 84°  SSD 40°", "0Fans\t2400 / 0 / 3100 rpm",
               "0Link\tdirect, good (-55 dBm)", "0Game\t42 min, Super Game", "0Time\t22:14"], "page: the text")
text = remote.lines((None, True, None, None), {}, [], None, None, "7:00").decode("latin-1")
check(text == "0Battery\tnone\n0Link\tthrough a network\n0Time\t7:00", "page: a PC without battery and sensors")
