#!/usr/bin/python3
"""Tells the player on the 3DS how this PC is doing. cemu3ds.sh runs it.

- If wanted (cemu3ds.sh status-line on), a line below the GamePad picture shows the battery, the
  hottest part, the direct link and the time. That strip of the touch screen is black otherwise.
- The page PC STATUS on the 3DS gets the same and more, and its buttons work (see remote.py).
- During a long break, the PC sleeps and looks for the 3DS from time to time (see wake.py).
- When the battery runs low, a warning covers the top of the game for a while. When it is almost
  empty and a game is open, the PC goes to sleep, and the game stays in memory.

The line is drawn on the hidden desktop in plain Wayland protocol, like the mouse in touch_bridge.py.
A normal window would take the controls away from the game.
"""
import array
import mmap
import os
import re
import signal
import socket
import struct
import sys
import threading
import time
from pathlib import Path

import heat_guard
import remote
import wake

HERE = Path(__file__).resolve().parent
RUN = heat_guard.RUN
WANTED = heat_guard.SAVED.with_name("status-line")
POWER = Path(os.environ.get("CEMU3DS_POWER") or "/sys/class/power_supply")
HOTSPOT = "cemu3ds0"
EVERY = 5                 # seconds between two updates. Problems show up at once.
SIZE = 640, 60            # twice the size on the 3DS, as everything on the hidden desktop
GOOD, WARNING, BAD = range(3)
COLORS = (0.75, 0.75, 0.75), (1.0, 0.65, 0.1), (1.0, 0.35, 0.3)
LOW, VERY_LOW, EMPTY = 20, 10, 5   # % of the battery


class Battery:
    """percent, charging and the watts of the first battery, if there is one"""

    def __init__(self):
        self.folder = next((f for f in sorted(POWER.glob("BAT*")) if (f / "capacity").exists()), None)
        self.percent, self.charging, self.left, self.watts, self.looked = None, True, None, None, None

    def number(self, name):
        try:
            return int((self.folder / name).read_text())
        except (OSError, ValueError):
            return None

    def look(self, now):
        if not self.folder:
            return
        self.percent = self.number("capacity")
        try:
            self.charging = (self.folder / "status").read_text().strip() != "Discharging"
        except OSError:
            self.charging = True
        volts = (self.number("voltage_now") or 0) / 1e6
        watts = (self.number("power_now") or 0) / 1e6 or (self.number("current_now") or 0) / 1e6 * volts
        stored = (self.number("energy_now") or 0) / 1e6 or (self.number("charge_now") or 0) / 1e6 * volts
        if self.charging or not watts:
            self.watts = self.left = None
        else:
            # The power jumps around, so this follows it slowly
            part = 1 if self.watts is None else min((now - self.looked) / 180, 1)
            self.watts = watts if self.watts is None else self.watts + (watts - self.watts) * part
            self.left = stored / self.watts
        self.looked = now


def battery_text(percent, charging, hours):
    if percent is None:
        return None
    text = f"PC {percent}%"
    if charging:
        return text + " +", GOOD
    if hours is not None:
        text += f" {hours:.0f}h" if hours >= 1.5 else f" {max(hours * 60, 0) // 5 * 5:.0f}m"
    return text, BAD if percent <= VERY_LOW else WARNING if percent <= LOW else GOOD


def heat_text(heat):
    """The part that is closest to its limit"""
    if not heat:
        return None
    part = max(heat, key=lambda p: heat[p] - heat_guard.WARN[p])
    level = BAD if heat[part] >= heat_guard.LIMIT[part] else WARNING if heat[part] >= heat_guard.WARN[part] else GOOD
    return f"{ {'chip': 'CPU', 'wifi': 'Wi-Fi', 'ssd': 'SSD'}[part]} {heat[part]:.0f}°", level


def link_signal(dump):
    """From "iw dev ... station dump", so only for the direct link"""
    return max((int(s) for s in re.findall(r"^\s*signal:\s*(-\d+)", dump, re.M)), default=None)


def link_text(best):
    if best is None:
        return None
    return ("Link good", GOOD) if best >= -67 else ("Link fair", GOOD) if best >= -75 else ("Link weak", WARNING)


class LowBattery:
    """Decides when to warn and to sleep. Returns None, a number to warn about, or "sleep"."""

    def __init__(self):
        self.warned = 100
        self.empty_since = None
        self.slept = False

    def look(self, now, percent, charging):
        if percent is None or charging:
            self.warned, self.empty_since, self.slept = 100, None, False
            return None
        if percent <= EMPTY and not self.slept:
            if self.empty_since is None:
                self.empty_since = now
                self.warned = EMPTY
                return EMPTY
            if now - self.empty_since >= 60:
                self.slept = True   # only once, or nobody could use the PC any more
                return "sleep"
            return None
        for limit in (VERY_LOW, LOW):
            if percent <= limit < self.warned:
                self.warned = limit
                return limit
        return None


class Strip:
    """A picture at the bottom of the hidden desktop, which never gets the keyboard or the mouse"""
    WIDTH, HEIGHT = SIZE
    BYTES = WIDTH * HEIGHT * 4

    def __init__(self, display):
        self.data, self.ready, self.next = b"", False, 0
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.settimeout(3)
        try:
            self.sock.connect(str(RUN.parent / display))
            self.offers = {}
            self.send(1, 1, struct.pack("<I", 2))
            self.send(1, 0, struct.pack("<I", 3))
            self.wait(lambda: self.ready)
            self.bind(b"wl_compositor", 4, 4)
            self.bind(b"wl_shm", 1, 5)
            self.bind(b"zwlr_layer_shell_v1", 1, 6)
            self.send(4, 0, struct.pack("<I", 7))      # a surface
            self.send(4, 1, struct.pack("<I", 8))      # an empty region: clicks go through
            self.send(7, 5, struct.pack("<I", 8))
            name = b"cemu3ds-status\0\0"
            self.send(6, 0, struct.pack("<IIIII", 9, 7, 0, 2, len(name) - 1) + name)
            self.send(9, 0, struct.pack("<II", *SIZE))
            self.send(9, 1, struct.pack("<I", 2))      # at the bottom, in the middle
            self.send(9, 2, struct.pack("<i", -1))     # does not push windows away
            self.send(7, 6)
            self.ready = False
            self.wait(lambda: self.ready)
            fd = os.memfd_create("cemu3ds-status")
            try:
                os.ftruncate(fd, self.BYTES * 2)
                self.memory = mmap.mmap(fd, self.BYTES * 2)
                body = struct.pack("<IIII", 5, (8 + 8) << 16, 10, self.BYTES * 2)
                self.sock.sendmsg([body], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", [fd]))])
            finally:
                os.close(fd)
            for i in range(2):
                self.send(10, 0, struct.pack("<IiiiiI", 11 + i, i * self.BYTES, self.WIDTH, self.HEIGHT,
                                             self.WIDTH * 4, 1))
            self.sock.setblocking(False)
        except BaseException:
            self.sock.close()
            raise

    def send(self, target, request, body=b""):
        self.sock.sendall(struct.pack("<II", target, (len(body) + 8) << 16 | request) + body)

    def bind(self, what, version, new):
        if what not in self.offers:
            raise LookupError(f"the desktop has no {what.decode()}")
        text = what + b"\0" * (4 - len(what) % 4)
        self.send(2, 0, struct.pack("<II", self.offers[what], len(what) + 1) + text + struct.pack("<II", version, new))

    def wait(self, done):
        while not done():
            self.read()

    def read(self):
        more = self.sock.recv(65536)
        if not more:
            raise OSError("the desktop is gone")
        self.data += more
        while len(self.data) >= 8 and len(self.data) >= (size := struct.unpack_from("<I", self.data, 4)[0] >> 16):
            target, event = struct.unpack_from("<IH", self.data)
            body, self.data = self.data[8:size], self.data[size:]
            if target == 1 and event == 0:
                raise OSError(f"the desktop refused: {body[12:].rstrip(bytes(1)).decode(errors='replace')}")
            if target == 2 and event == 0:
                name, length = struct.unpack_from("<II", body)
                self.offers[body[8:8 + length - 1]] = name
            elif target == 3:
                self.ready = True
            elif target == 9 and event == 0:
                self.send(9, 6, body[:4])
                self.ready = True
            elif target == 9:
                raise OSError("the desktop closed the line")

    def check(self):
        try:
            while True:
                self.read()
        except BlockingIOError:
            pass

    def show(self, picture):
        self.check()
        start = self.next * self.BYTES
        self.memory[start:start + self.BYTES] = picture
        self.send(7, 1, struct.pack("<Iii", 11 + self.next, 0, 0))
        self.send(7, 2, struct.pack("<iiii", 0, 0, *SIZE))
        self.send(7, 6)
        self.next = 1 - self.next

    def close(self):
        self.sock.close()


def draw(cells):
    """cells: [(text, level)], spread over the whole width"""
    import cairo   # only needed for the line
    surface = cairo.ImageSurface(cairo.FORMAT_RGB24, *SIZE)
    context = cairo.Context(surface)
    context.select_font_face("Sans", cairo.FONT_SLANT_NORMAL, cairo.FONT_WEIGHT_BOLD)
    margin, size = 14, 26
    while True:
        context.set_font_size(size)
        widths = [context.text_extents(text).x_advance for text, _ in cells]
        free = SIZE[0] - 2 * margin - sum(widths)
        if free >= 18 * (len(cells) - 1) or size <= 16:
            break
        size -= 1
    x = margin
    for (text, level), width in zip(cells, widths):
        context.set_source_rgb(*COLORS[level])
        context.move_to(x, SIZE[1] / 2 + size * 0.36)
        context.show_text(text)
        x += width + free / max(len(cells) - 1, 1)
    surface.flush()
    return bytes(surface.get_data())


class Readings(threading.Thread):
    """A Wi-Fi card can take many seconds to answer, so this must not hold up the rest"""

    def __init__(self):
        super().__init__(daemon=True)
        self.heat, self.signal, self.wanted = {}, None, threading.Event()

    def run(self):
        while True:
            self.wanted.wait()
            self.heat = heat_guard.temperatures()
            if Path(f"/sys/class/net/{HOTSPOT}").exists():
                self.signal = link_signal(heat_guard.run("iw", "dev", HOTSPOT, "station", "dump").stdout)
            else:
                self.signal = None
            time.sleep(2)


def is_wanted():
    try:
        return WANTED.read_text().strip() == "on"
    except OSError:
        return False


def log(text):
    print(time.strftime("%T"), text, flush=True)


def main():
    display, port = sys.argv[1], int(sys.argv[2])

    def stop(*_):
        signal.signal(signal.SIGTERM, signal.SIG_IGN)   # a second one would only cause an error message
        sys.exit()

    signal.signal(signal.SIGTERM, stop)
    os.environ["PATH"] += ":/usr/sbin:/sbin"
    battery, low, bar, readings = Battery(), LowBattery(), heat_guard.Bar(), Readings()
    readings.start()
    page = remote.Page(port, readings, battery, log)
    page.start()
    breaks = wake.Watch(log)
    strip, shown, drawn_at, bar_ends, retry = None, None, 0, None, 0
    try:
        while True:
            now = time.monotonic()
            battery.look(now)
            paused = (RUN / "paused").exists()

            # The battery
            todo = low.look(now, battery.percent, battery.charging)
            if todo == "sleep":
                bar.hide()
                bar_ends = None
                if heat_guard.run(HERE / "cemu3ds.sh", "status").stdout == "playing\n":
                    log(f"battery at {battery.percent}%, going to sleep")
                    heat_guard.run("systemctl", "suspend")
            elif todo:
                log(f"battery at {battery.percent}%")
                text = (f"The PC's battery is at {battery.percent}%." if todo != EMPTY else
                        f"Battery at {battery.percent}%! This PC goes to sleep in a minute.")
                if bar.show(text, todo != LOW):
                    bar_ends = now + (60 if todo == EMPTY else 15)
            elif bar_ends and (now >= bar_ends or battery.charging):
                bar.hide()
                bar_ends = None

            # A long break
            breaks.look(RUN / "paused", int(remote.waiting_hours()) * 3600, readings.signal is not None, battery)

            # The line
            wanted = is_wanted() and not paused   # nobody sees it while the game is paused
            (readings.wanted.set if wanted or paused or page.is_open() else readings.wanted.clear)()
            if not wanted and strip:
                strip.close()
                strip = None
            elif wanted and (strip or now >= retry):
                cells = [c for c in (battery_text(battery.percent, battery.charging, battery.left),
                                     heat_text(readings.heat), link_text(readings.signal), (time.strftime("%H:%M"), GOOD)) if c]
                levels = [level for _, level in cells]
                try:
                    if not strip:
                        strip, shown = Strip(display), None
                    if shown is None or now - drawn_at >= EVERY or levels != shown:
                        strip.show(draw(cells))
                        shown, drawn_at = levels, now
                except (OSError, LookupError, ImportError) as err:
                    log(f"no status line: {err}")
                    if strip:
                        strip.close()
                    strip, retry = None, now + 30
            time.sleep(1)
    finally:
        bar.hide()
        page.desk.power.restore()


if __name__ == "__main__":
    main()
