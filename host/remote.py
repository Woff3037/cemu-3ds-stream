"""The PC's side of the page PC STATUS on the 3DS (src/system/pc_status.cpp there). Part of pc_status.py.

The 3DS asks once a second, and gets a few lines of text and the positions of the switches. Only a
paired 3DS gets them: it signs a random number from this PC with the key it was paired with, and
every order is signed as well, with a new number. So nobody else in the network can send this PC to
sleep. The answers are not encrypted, but they only say how the PC is doing.

3DS to PC:  3PCS                                         a question
            3PCS number[16] order[1] value[1] signature  an order. "?" only proves who it is.
PC to 3DS:  3PCS number[16]                              "sign this first"
            3PCS number[16] switches[4] text             see Desk.switches() and lines()
"""
import base64
import hashlib
import json
import os
import re
import socket
import subprocess
import threading
import time
from pathlib import Path

import games
import heat_guard

HERE = Path(__file__).resolve().parent
RUN = heat_guard.RUN
STATE = heat_guard.SAVED.parent
MAGIC, NUMBER = b"3PCS", 16
SIGNED = b"cemu-3ds-stream order "
TRUST_FOR = 10       # seconds after the last question
HOURS = b"13"        # how long the PC may wait for a closed 3DS
SHA256 = bytes.fromhex("3031300d060960864801650304020105000420")


# --- who may give orders ---------------------------------------------------

def der(data):
    """[(kind, content)] of the parts in a piece of DER, the format of certificates"""
    parts, at = [], 0
    while at < len(data):
        kind, size, at = data[at], data[at + 1], at + 2
        if size & 0x80:
            count = size & 0x7F
            size, at = int.from_bytes(data[at:at + count], "big"), at + count
        if at + size > len(data):
            raise ValueError("cut off")
        parts.append((kind, data[at:at + size]))
        at += size
    return parts


def public_key(certificate):
    """(modulus, exponent) of an RSA certificate in PEM format"""
    text = re.search(r"-----BEGIN CERTIFICATE-----(.+?)-----END CERTIFICATE-----", certificate, re.S)[1]
    inside = der(der(der(base64.b64decode(text))[0][1])[0][1])
    if inside[0][0] == 0xA0:   # the version is optional
        inside = inside[1:]
    key = der(inside[5][1])[1][1]            # after number, algorithm, issuer, dates and owner
    modulus, exponent = der(der(key[1:])[0][1])
    return int.from_bytes(modulus[1], "big"), int.from_bytes(exponent[1], "big")


def signature_fits(key, message, signature):
    """RSA with SHA-256 and the padding of PKCS #1 v1.5. Compares all of it, as parsing it is risky."""
    modulus, exponent = key
    size = (modulus.bit_length() + 7) // 8
    number = int.from_bytes(signature, "big")
    if size < 256 or len(signature) != size or number >= modulus:
        return False
    end = SHA256 + hashlib.sha256(message).digest()
    wanted = b"\0\1" + b"\xff" * (size - 3 - len(end)) + b"\0" + end
    return pow(number, exponent, modulus).to_bytes(size, "big") == wanted


def paired_keys():
    """Of the consoles that Sunshine knows"""
    keys = []
    try:
        for device in json.loads((STATE / "state.json").read_text())["root"]["named_devices"]:
            try:
                if str(device.get("enabled", True)).lower() == "true":
                    keys.append(public_key(device["cert"]))
            except (ValueError, IndexError, KeyError, TypeError):
                pass
    except (OSError, ValueError, KeyError, TypeError):
        pass
    return keys


class Door:
    """Lets a paired 3DS in. look() returns (answer or None, order or None), and the answer still
    needs the page behind it if "full" is set."""

    def __init__(self, keys=paired_keys):
        self.keys = keys
        self.numbers = {}    # sender -> its open numbers
        self.trusted = {}    # sender -> until when

    def new_number(self, sender):
        number = os.urandom(NUMBER)
        if sender not in self.numbers and len(self.numbers) >= 32:
            self.numbers.pop(next(iter(self.numbers)))
        # The last ones also count, as an order can cross an answer on the way
        self.numbers[sender] = self.numbers.get(sender, [])[-3:] + [number]
        return MAGIC + number

    def look(self, now, sender, data):
        if not data.startswith(MAGIC):
            return None, None, False
        order = None
        if len(data) > len(MAGIC):
            rest = data[len(MAGIC):]
            number, order, signature = rest[:NUMBER], rest[NUMBER:NUMBER + 2], rest[NUMBER + 2:]
            if len(order) != 2 or number not in self.numbers.get(sender, []):
                return None, None, False
            if not any(signature_fits(key, SIGNED + number + order, signature) for key in self.keys()):
                return None, None, False
            self.numbers[sender].remove(number)   # each one counts once
            self.trusted[sender] = 0
        for one in [s for s, until in self.trusted.items() if until and until < now]:
            del self.trusted[one]
        full = sender in self.trusted
        if full:
            self.trusted[sender] = now + TRUST_FOR
        return self.new_number(sender), order, full


# --- what the page shows ---------------------------------------------------

def duration(seconds):
    minutes = int(seconds // 60)
    return f"{minutes} min" if minutes < 100 else f"{minutes // 60} h {minutes % 60} min"


def fan_speeds():
    found = []
    for file in sorted(heat_guard.HWMON.glob("hwmon*/fan*_input")):
        try:
            found.append(int(file.read_text()))
        except (OSError, ValueError):
            pass
    return found


def game_name(path):
    path = Path(path)
    if path.name == "title.tmd":
        return games.clean(path.parent.name)
    if path.parent.name == "code":
        return games.clean(path.parent.parent.name)
    return games.clean(path.stem)


def lines(battery, heat, fans, signal, game, clock):
    """One line of the page each: how bad it is (0 to 2), the title, a tab and the text.
    battery: (percent, charging, hours, watts), heat: as in heat_guard, game: (path, seconds) or None"""
    percent, charging, hours, watts = battery
    page = []

    def add(title, text, level=0):
        page.append(f"{level}{title}\t{text}")

    if percent is None:
        add("Battery", "none")
    elif charging:
        add("Battery", f"{percent}%, plugged in")
    else:
        text = f"{percent}%"
        if hours is not None:
            text += f", {duration(hours * 3600 // 300 * 300)} left"
        if watts:
            text += f", {watts:.0f} W"
        add("Battery", text, 2 if percent <= 10 else 1 if percent <= 20 else 0)
    if heat:
        names = {"chip": "CPU", "wifi": "Wi-Fi", "ssd": "SSD"}
        level = max(2 if t >= heat_guard.LIMIT[p] else 1 if t >= heat_guard.WARN[p] else 0 for p, t in heat.items())
        add("Heat", "  ".join(f"{names[p]} {heat[p]:.0f}°" for p in names if p in heat), level)
    if fans:
        add("Fans", " / ".join(map(str, fans[:3])) + " rpm" if any(fans) else "off")
    if signal is None:
        add("Link", "through a network")
    else:
        add("Link", f"direct, {'good' if signal >= -67 else 'fair' if signal >= -75 else 'weak'} ({signal} dBm)",
            0 if signal >= -75 else 1)
    if game:
        add("Game", f"{duration(game[1])}, {game_name(game[0])}")
    add("Time", clock)
    return "\n".join(page).encode("latin-1", "replace")


# --- what the buttons do ---------------------------------------------------

def bus(*arguments):
    return heat_guard.run("busctl", *arguments).stdout


class Power:
    """The power mode, as in the desktop's menu"""
    PLACE = "net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", "net.hadess.PowerProfiles"

    def __init__(self):
        self.before = self.ours = None

    def mode(self):
        found = re.fullmatch(r's "([a-z-]+)"\s*', bus("get-property", *self.PLACE, "ActiveProfile"))
        return found[1] if found else None

    def set(self, mode):
        bus("set-property", *self.PLACE, "ActiveProfile", "s", mode)

    def save(self, on):
        now = self.mode()
        if now is None or (now == "power-saver") == on:
            return
        if self.before is None:
            self.before = now
        self.ours = "power-saver" if on else self.before if self.before != "power-saver" else "balanced"
        self.set(self.ours)

    def restore(self):
        """Not if somebody has changed it on the PC since then"""
        if self.before and self.ours != self.before and self.mode() == self.ours:
            self.set(self.before)
        self.before = None


def is_line_on():
    try:
        return (STATE / "status-line").read_text().strip() == "on"
    except OSError:
        return False


def waiting_hours():
    try:
        text = (RUN / "wait-hours").read_text().strip().encode()
    except OSError:
        return HOURS[:1]
    return text if text in (HOURS[:1], HOURS[1:]) else HOURS[:1]


class Desk:
    """Takes the orders"""

    def __init__(self, log=print):
        self.log, self.power = log, Power()
        self.sleep_from = self.sleep_until = None

    def switches(self):
        """The line, saving power, the hours to wait for a closed 3DS, and whether it goes to sleep.
        "-" is for something that this PC does not have."""
        mode = self.power.mode()
        return (b"1" if is_line_on() else b"0") + (b"-" if mode is None else b"1" if mode == "power-saver" else b"0") \
            + waiting_hours() + (b"1" if self.sleep_until else b"0")

    def take(self, now, order):
        what, value = order[:1], order[1:]
        if what == b"?":
            return
        self.log(f"the 3DS asks for {order.decode('latin-1')!r}")
        if what == b"L" and value in b"01":
            heat_guard.run(HERE / "cemu3ds.sh", "status-line", "on" if value == b"1" else "off")
        elif what == b"P" and value in b"01":
            self.power.save(value == b"1")
        elif what == b"H" and value in HOURS:
            (RUN / "wait-hours.new").write_bytes(value)
            (RUN / "wait-hours.new").replace(RUN / "wait-hours")
        elif what == b"Z" and not self.sleep_until:
            # First the 3DS leaves the stream, and the game pauses
            self.sleep_from, self.sleep_until = now + 2, now + 15

    def is_time_to_sleep(self, now):
        if not self.sleep_until or now < self.sleep_from:
            return False
        if now < self.sleep_until and not (RUN / "paused").exists():
            return False
        self.sleep_until = None
        return True


class Page(threading.Thread):
    """Answers the 3DS. readings and battery are those of pc_status.py."""

    def __init__(self, port, readings, battery, log):
        super().__init__(daemon=True)
        self.readings, self.battery, self.log = readings, battery, log
        self.door, self.desk = Door(), Desk(log)
        self.seen_at = None
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.IPPROTO_IP, 8, 1)   # IP_PKTINFO: to answer from the address it asked
        self.sock.bind(("", port))
        self.sock.settimeout(1)

    def is_open(self):
        return self.seen_at is not None and time.monotonic() < self.seen_at + 5

    def text(self):
        battery, game = self.battery, None
        try:
            file = RUN / "game"
            game = file.read_text().strip(), max(time.time() - file.stat().st_mtime, 0)
        except OSError:
            pass
        return lines((battery.percent, battery.charging, battery.left, battery.watts), self.readings.heat,
                     fan_speeds(), self.readings.signal, game if game and game[0] else None, time.strftime("%H:%M"))

    def step(self):
        try:
            data, info, _, sender = self.sock.recvmsg(1024, 256)
        except TimeoutError:
            data = None
        now = time.monotonic()
        if data is not None:
            answer, order, full = self.door.look(now, sender, data)
            if order:
                self.desk.take(now, order)
            if full:
                self.seen_at = now
                answer += self.desk.switches() + self.text()
            if answer:
                self.sock.sendmsg([answer], info, 0, sender)
        if self.desk.is_time_to_sleep(now):
            self.log("going to sleep, as the 3DS asked for it")
            subprocess.run(["systemctl", "suspend"], check=False)

    def run(self):
        while True:
            try:
                self.step()
            except (OSError, subprocess.SubprocessError) as err:   # it left, for example
                self.log(f"page: {err}")
                time.sleep(0.2)
