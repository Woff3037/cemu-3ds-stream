#!/usr/bin/python3
"""Passes the 3DS's microphone on to Cemu, as the one in the Wii U GamePad.

The app on the 3DS asks twice a second whether a game listens. Only then does it switch its
microphone on and send sound, which this plays into the silent output "mic" of our own sound
server (see sound.sh), which Cemu records from. The PC's own sound and microphone stay out of it.

The sound is not encrypted, so this only works over the PC's own hotspot (see hotspot.sh).

Usage: mic_bridge.py [PORT]     (with PULSE_SERVER set to our own sound server)
"""
import array, fcntl, json, os, select, socket, struct, subprocess, sys, time

ADDRESS = "10.42.73.1"  # as in hotspot.sh
PORT = 48002  # as in src/audio/microphone.hpp and hotspot.sh
IP_FREEBIND = 15  # from <linux/in.h>
MAGIC, RATE = b"3MIC", 16364
PIPE = 4096  # bytes, an eighth of a second: old sound gets dropped instead of piling up


def log(*text):
    print(time.strftime("%T"), *text, flush=True)


def sound_server(what):
    out = subprocess.run(["pactl", "-f", "json", "list", what], capture_output=True, text=True).stdout
    return json.loads(out or "[]")


def game_listens(microphone):
    """Sunshine records too, but from the game's sound."""
    return any(o["source"] == microphone and not o["corked"] for o in sound_server("source-outputs"))


class Player:
    def __init__(self):
        self.program = None

    def start(self):
        self.program = subprocess.Popen(
            ["pacat", "--playback", "--device=mic", "--raw", f"--rate={RATE}", "--format=s16le", "--channels=1",
             "--latency-msec=60"], stdin=subprocess.PIPE)
        fcntl.fcntl(self.program.stdin, fcntl.F_SETPIPE_SZ, PIPE)
        os.set_blocking(self.program.stdin.fileno(), False)

    def stop(self):
        if self.program:
            self.program.kill()
            self.program.wait()
            self.program.stdin.close()
            self.program = None

    def play(self, sound):
        try:
            os.write(self.program.stdin.fileno(), sound)
        except BlockingIOError:
            pass
        except BrokenPipeError:
            self.stop()
            self.start()


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else PORT
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.IPPROTO_IP, IP_FREEBIND, 1)  # the hotspot may start later than this
    sock.bind((ADDRESS, port))
    events = subprocess.Popen(["pactl", "subscribe"], stdout=subprocess.PIPE, env={**os.environ, "LC_ALL": "C"})
    microphone = next(s["index"] for s in sound_server("sources") if s["name"] == "microphone")
    player, wanted, last, console = Player(), False, None, None
    loudest, report_at, greet_at = 0, 0.0, 0.0
    log(f"microphone ready on port {port}")
    while True:
        ready = select.select([sock, events.stdout], [], [])[0]
        if events.stdout in ready:
            news = os.read(events.stdout.fileno(), 65536)
            if not news:
                sys.exit("the sound server is gone")
            if b"source-output" in news and game_listens(microphone) != wanted:
                wanted = not wanted
                log("a game listens" if wanted else "no game listens")
                player.start() if wanted else player.stop()
                last = None
        if sock not in ready:
            continue
        data, sender = sock.recvfrom(2048)
        if data[:4] != MAGIC:
            continue
        if sender != console and time.monotonic() >= greet_at:
            console, greet_at = sender, time.monotonic() + 1
            log("a 3DS asks:", sender[0])
        if len(data) == 4:
            try:
                sock.sendto(MAGIC + bytes([wanted]), sender)
            except OSError:
                pass  # it left, or it is no real 3DS
        elif wanted and len(data) > 6 and len(data) % 2 == 0:
            number = struct.unpack_from("<H", data, 4)[0]
            if last is not None and (number - last) % 65536 > 32768:
                continue  # late
            last = number
            player.play(data[6:])
            loudest = max(loudest, max(map(abs, array.array("h", data[6:]))))
            if time.monotonic() >= report_at:
                log(f"loudest sound: {loudest * 100 // 32768} %")
                loudest, report_at = 0, time.monotonic() + 10


if __name__ == "__main__":
    main()
