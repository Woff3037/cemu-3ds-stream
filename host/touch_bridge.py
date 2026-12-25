#!/usr/bin/python3
"""Passes 3DS touches to Cemu.

The 3DS app sends the touch position as the left stick of a second gamepad (A = touching),
because gamepads, unlike touchpads, never move this PC's mouse pointer. This script reads
that gamepad and offers the touches to Cemu over the DSU protocol, on localhost only.

The pop-up keyboard that games open to ask for a name is drawn by Cemu itself, and that only
listens to a mouse. So every touch also starts with a short mouse click on the hidden desktop,
whose name (WAYLAND_DISPLAY) is the only argument. Without it, there is no mouse.
"""
import binascii, fcntl, glob, os, re, select, socket, struct, sys, time

PORT = int(os.environ.get("CEMU3DS_DSU_PORT", "26763"))
# Pad 0 is the normal controller. The touch pad is 1, or higher while an old session lingers.
TOUCH_PAD = re.compile(r"sunshine-gamepad-[1-9]\d*$")
EVENT = struct.Struct("llHHi")
EV_SYN, EV_KEY, EV_ABS, BTN_A = 0, 1, 3, 0x130
SEND_EVERY, CLIENT_TIMEOUT = 0.008, 5.0
# Two pictures of a 30 fps game, or Cemu's keyboard may miss the click. Cemu takes a click for a
# touch when there is no real one, so the touch has to last a little longer than the click.
CLICK, AFTER_CLICK = 0.07, 0.03
MAC = b"\x02CEMU3"
VERSION, INFO, DATA = 0x100000, 0x100001, 0x100002


def packet(kind, body):
    head = struct.pack("<4sHHII", b"DSUS", 1001, len(body) + 4, 0, 0x3D5) + struct.pack("<I", kind)
    raw = bytearray(head + body)
    raw[8:12] = struct.pack("<I", binascii.crc32(raw))
    return bytes(raw)


def pad_info(slot):
    if slot != 0:
        return struct.pack("<BBBB6sBB", slot, 0, 0, 0, bytes(6), 0, 0)
    return struct.pack("<BBBB6sBB", 0, 2, 2, 2, MAC, 5, 1)


def pad_data(counter, touch):
    x, y, down = touch
    # Cemu divides by 1920 and 942, whatever the real touchpad size is.
    point = struct.pack("<BBhh", int(down), 0, round(x * 1919), round(y * 941))
    return (pad_info(0) + struct.pack("<I4B4B12x", counter, 0, 0, 0, 0, 128, 128, 128, 128)
            + point + bytes(6) + struct.pack("<Q6f", time.monotonic_ns() // 1000, *([0.0] * 6)))


def valid_request(raw):
    if len(raw) < 20 or raw[:4] != b"DSUC":
        return None
    check = bytearray(raw)
    check[8:12] = bytes(4)
    if binascii.crc32(check) != struct.unpack_from("<I", raw, 8)[0]:
        return None
    return struct.unpack_from("<I", raw, 16)[0]


class TouchPad:
    def __init__(self):
        self.fd, self.number, self.touch, self.next_scan = None, None, (0.0, 0.0, False), 0.0

    def find(self):
        if time.monotonic() < self.next_scan:
            return
        self.next_scan = time.monotonic() + 0.5
        pads = []
        for path in glob.glob("/sys/class/input/event*/device"):
            try:
                if TOUCH_PAD.search(open(path + "/uniq").read().strip()):
                    # ".../input123": unlike event numbers, these only ever go up.
                    age = int(os.path.basename(os.path.realpath(path))[5:])
                    pads.append((age, "/dev/input/" + path.split("/")[4]))
            except OSError:
                pass  # unplugged just now
        newest, device = max(pads, default=(None, None))
        if newest is None or newest == self.number:
            return
        self.close()
        try:
            self.fd = os.open(device, os.O_RDONLY | os.O_NONBLOCK)
            self.ranges = [self.axis(code) for code in (0, 1)]
            self.raw = {0: 0, 1: 0, "down": False}
            self.number = newest
            print("touch pad connected", flush=True)
        except OSError as err:
            print(f"cannot use {device}: {err}", file=sys.stderr, flush=True)
            self.close()

    def axis(self, code):
        buf = bytearray(24)
        fcntl.ioctl(self.fd, 0x80184540 + code, buf)
        return struct.unpack_from("ii", buf, 4)

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
        self.fd, self.number, self.touch = None, None, (0.0, 0.0, False)

    def read(self):
        try:
            data = os.read(self.fd, EVENT.size * 64)
        except BlockingIOError:
            return
        except OSError:
            print("touch pad disconnected", flush=True)
            return self.close()
        for _, _, kind, code, value in EVENT.iter_unpack(data):
            if kind == EV_ABS and code in (0, 1):
                self.raw[code] = value
            elif kind == EV_KEY and code == BTN_A:
                self.raw["down"] = bool(value)
            elif kind == EV_SYN:
                pos = [min(1.0, max(0.0, (self.raw[i] - lo) / (hi - lo))) for i, (lo, hi) in enumerate(self.ranges)]
                self.touch = (*pos, self.raw["down"])


class Mouse:
    """Clicks on the hidden desktop's GamePad window, in plain Wayland protocol."""
    DESKTOP, WINDOW = (800, 960), (80, 540, 640, 360)  # as in labwc/rc.xml
    LEFT_BUTTON = 0x110

    def __init__(self, display):
        self.down, self.sock = False, None
        if not display:
            return
        self.path = os.path.join(os.environ["XDG_RUNTIME_DIR"], display)
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.settimeout(3)
        try:
            self.sock.connect(self.path)
            self.send(1, 1, struct.pack("<I", 2))   # list what the desktop offers
            self.send(1, 0, struct.pack("<I", 3))   # and say when that list ends
            name = self.find(b"zwlr_virtual_pointer_manager_v1")
            text = b"zwlr_virtual_pointer_manager_v1\0"
            self.send(2, 0, struct.pack("<II", name, len(text)) + text + struct.pack("<II", 1, 4))
            self.send(4, 0, struct.pack("<II", 0, 5))
            self.sock.setblocking(False)
            print("mouse ready", flush=True)
        except (OSError, LookupError) as err:
            self.fail(err)

    def fail(self, err):
        print(f"no mouse, so no pop-up keyboard: {err}", file=sys.stderr, flush=True)
        self.sock.close()
        self.sock, self.down = None, False

    def send(self, target, request, body=b""):
        self.sock.sendall(struct.pack("<II", target, (len(body) + 8) << 16 | request) + body)

    def find(self, wanted):
        data = b""
        while True:
            while len(data) >= 8 and len(data) >= (size := struct.unpack_from("<I", data, 4)[0] >> 16):
                target, event = struct.unpack_from("<IH", data)
                if target == 2 and event == 0:
                    name, length = struct.unpack_from("<II", data, 8)
                    if data[16:16 + length - 1] == wanted:
                        return name
                elif target == 3:
                    raise LookupError("the desktop does not support it")
                data = data[size:]
            more = self.sock.recv(4096)
            if not more:
                raise LookupError("the desktop closed the connection")
            data += more

    def button(self, down):
        self.send(5, 2, struct.pack("<III", self.now(), self.LEFT_BUTTON, int(down)))
        self.send(5, 4)
        self.down = down

    def press(self, x, y):
        try:
            left, top, width, height = self.WINDOW
            self.move(left + x * (width - 1), top + y * (height - 1))
            self.button(True)
        except OSError as err:
            self.fail(err)

    def release(self):
        try:
            self.button(False)
            self.move(*self.DESKTOP)  # out of the picture
        except OSError as err:
            self.fail(err)

    def read(self):
        """Nothing in here matters, except that the desktop is gone."""
        try:
            if self.sock.recv(4096):
                return
        except BlockingIOError:
            return
        except OSError:
            pass
        time.sleep(1)
        try:
            socket.socket(socket.AF_UNIX).connect(self.path)
        except OSError:
            sys.exit()
        self.fail("the desktop closed the connection")

    def now(self):
        return time.monotonic_ns() // 1_000_000 & 0xFFFFFFFF

    def move(self, x, y):
        self.send(5, 1, struct.pack("<5I", self.now(), round(x * 10), round(y * 10), *(10 * n for n in self.DESKTOP)))
        self.send(5, 4)


def main():
    mouse = Mouse(sys.argv[1] if len(sys.argv) > 1 else None)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", PORT))
    pad, clients, counter, next_send = TouchPad(), {}, 0, 0.0
    touch, clicked = pad.touch, 0.0
    while True:
        pad.find()
        fds = [sock] + ([pad.fd] if pad.fd is not None else []) + ([mouse.sock] if mouse.sock else [])
        wait = max(0.0, next_send - time.monotonic()) if clients else 0.01 if mouse.down else 0.25
        ready = select.select(fds, [], [], wait)[0]
        if pad.fd is not None and pad.fd in ready:
            pad.read()
        if mouse.sock in ready:
            mouse.read()
        if sock in ready:
            try:
                raw, addr = sock.recvfrom(256)
            except ConnectionError:      # a client went away
                continue
            kind = valid_request(raw)
            if kind == VERSION:
                sock.sendto(packet(VERSION, struct.pack("<HH", 1001, 0)), addr)
            elif kind == INFO and len(raw) >= 24:
                count = min(4, struct.unpack_from("<I", raw, 20)[0])
                for slot in raw[24:24 + count]:
                    sock.sendto(packet(INFO, pad_info(slot)), addr)
            elif kind == DATA:
                clients[addr] = time.monotonic()
        now, before = time.monotonic(), touch
        if pad.touch[2] and not before[2] and mouse.sock:
            mouse.press(*pad.touch[:2])
            clicked = now
        if mouse.down and now - clicked >= CLICK:
            mouse.release()
        if pad.touch[2] or now - clicked >= CLICK + AFTER_CLICK:
            touch = pad.touch
        # Send steadily, and at once when a touch starts or ends.
        if clients and (now >= next_send or touch[2] != before[2]):
            next_send = now + SEND_EVERY
            counter += 1
            clients = {a: t for a, t in clients.items() if now - t < CLIENT_TIMEOUT}
            for addr in clients:
                sock.sendto(packet(DATA, pad_data(counter, touch)), addr)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
